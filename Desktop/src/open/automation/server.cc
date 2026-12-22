#include "open/automation/server.h"

#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#include "open/automation/pipe_win.h"
#else
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "base/files/file_descriptor_watcher_posix.h"
#include "base/posix/eintr_wrapper.h"
#include "net/socket/unix_domain_server_socket_posix.h"
#endif

#include <array>
#include <memory>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "chrome/browser/chrome_browser_main.h"
#include "chrome/browser/chrome_browser_main_extra_parts.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/sessions/session_restore.h"
#include "components/performance_manager/public/graph/graph.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"
#include "open/automation/commands.h"
#include "open/automation/extensions.h"
#include "open/tab_data.h"

namespace open_desktop::automation {

#if BUILDFLAG(IS_WIN)
PipeOperation::PipeOperation() = default;

PipeOperation::~PipeOperation() {
  Cancel();
}

void PipeOperation::OnObjectSignaled(HANDLE) {
  DWORD bytes = 0;
  if (!::GetOverlappedResult(pipe_, &operation_, &bytes, FALSE)) {
    bytes = 0;
  }
  std::move(done_).Run(bytes);
}
#endif

namespace {

#if BUILDFLAG(IS_WIN)
using Endpoint = base::win::ScopedHandle;
#else
using Endpoint = base::ScopedFD;
using Watcher = base::FileDescriptorWatcher;
#endif
using performance_manager::PageNode;
using performance_manager::PerformanceManager;
constexpr size_t kMaxLine = 16 * 1024 * 1024;
constexpr char kSwitch[] = "automation-socket";

std::string Encode(base::DictValue message) {
  return base::WriteJson(message).value() + "\n";
}

// Commands run on the UI sequence. Suspend reads while the renderer owes
// us a reply or the peer has not drained its previous response.
class Connection {
 public:
  Connection(Endpoint fd, bool ready)
      : fd_(std::move(fd)), ready_(ready) {
    ReadNext();
  }

  bool connected() const { return fd_.is_valid(); }

  void Ready() {
    ready_ = true;
    if (wants_ready_) {
      Event("app.ready", base::DictValue().Set("windows", Windows()));
    }
  }

  void Loaded(const std::string& id, const GURL& url) {
    if (wants_load_) {
      Event("tab.load_finished",
            base::DictValue().Set("tab", id).Set("url", url.spec()));
    }
  }

 private:
  void Close() {
    prompts_ = {};
    weak_.InvalidateWeakPtrs();
#if BUILDFLAG(IS_WIN)
    read_.Cancel();
    write_.Cancel();
    fd_.Close();
#else
    read_.reset();
    write_.reset();
    fd_.reset();
#endif
  }

  void ReadNext() {
    if (input_.find('\n') != std::string::npos) {
      content::GetUIThreadTaskRunner()->PostTask(
          FROM_HERE, base::BindOnce(&Connection::Process, weak_.GetWeakPtr()));
      return;
    }
#if BUILDFLAG(IS_WIN)
    auto* op = read_.Begin(fd_.get(), base::BindOnce(
        &Connection::Read, base::Unretained(this)));
    if (!::ReadFile(fd_.get(), buffer_.data(), buffer_.size(), nullptr, op) &&
        ::GetLastError() != ERROR_IO_PENDING) {
      return Close();
    }
    read_.Watch();
  }

  void Read(DWORD n) {
    if (!n)
      return Close();
    Received(buffer_.data(), n);
  }
#else
    read_ = Watcher::WatchReadable(
        fd_.get(),
        base::BindRepeating(&Connection::Read, base::Unretained(this)));
  }

  void Read() {
    std::array<char, 16384> buffer;
    ssize_t n = HANDLE_EINTR(recv(fd_.get(), buffer.data(), buffer.size(), 0));
    if (n < 0 && errno == EAGAIN) {
      return;
    }
    if (n <= 0) {
      return Close();
    }
    Received(buffer.data(), n);
  }
#endif

  void Received(const char* data, size_t n) {
    input_.append(data, n);
    if (input_.find('\n') == std::string::npos && input_.size() <= kMaxLine) {
#if BUILDFLAG(IS_WIN)
      ReadNext();
#endif
      return;
    }
#if !BUILDFLAG(IS_WIN)
    read_.reset();
#endif
    Process();
  }

  void Process() {
    const size_t end = input_.find('\n');
    if (end > kMaxLine) {
      closing_ = true;
      return Respond(0, Error("bad_request", "Line exceeds 16 MiB"));
    }
    auto request = base::JSONReader::ReadDict(
        std::string_view(input_).substr(0, end), base::JSON_PARSE_RFC);
    input_.erase(0, end + 1);
    auto id = request ? request->FindInt("id") : std::nullopt;
    const auto* cmd = request ? request->FindString("cmd") : nullptr;
    if (!id || !cmd) {
      return Respond(
          id.value_or(0),
          Error("bad_request", "Expected integer id and string cmd"));
    }
    const auto* args = request->FindDict("args");
    if (!args) {
      return Respond(*id, Error("invalid_args", "Expected args object"));
    }
    if (*cmd == "events.subscribe") {
      const auto* names = args->FindList("names");
      if (!names || args->size() != 1) {
        return Respond(*id, Error("invalid_args", "Expected names array"));
      }
      for (const auto& name : *names) {
        if (name != "app.ready" && name != "tab.load_finished" &&
            name != "dialog.opened") {
          return Respond(*id, Error("invalid_args", "Unknown event"));
        }
      }
      prompts_ = {};
      if (names->contains("dialog.opened")) {
        prompts_ = InstallPrompts().Add(base::BindRepeating(
            &Connection::PromptOpened, base::Unretained(this)));
      }
      wants_ready_ = names->contains("app.ready");
      wants_load_ = names->contains("tab.load_finished");
      Respond(*id, Success());
      if (connected() && ready_) {
        Ready();
      }
      return;
    }
    if (*cmd == "app.quit" && args->empty()) {
      quit_ = true;
      return Respond(*id, Success());
    }
    Dispatch(*cmd, *args,
             base::BindOnce(&Connection::Respond, weak_.GetWeakPtr(), *id));
  }

  void PromptOpened(const std::string& dialog, int window) {
    Event("dialog.opened", base::DictValue()
                               .Set("dialog", dialog)
                               .Set("kind", "extension-install")
                               .Set("window", window));
  }

  void Respond(int id, base::DictValue response) {
    response.Set("id", id);
    resume_ = true;
    Send(std::move(response));
  }

  void Event(std::string_view name, base::DictValue data) {
    Send(base::DictValue()
             .Set("event", name)
             .Set("seq", ++seq_)
             .Set("data", std::move(data)));
  }

  void Send(base::DictValue message) {
    output_ += Encode(std::move(message));
#if BUILDFLAG(IS_WIN)
    if (!write_.pending())
#else
    if (!write_)
#endif
      Write();
  }

  void Write() {
#if BUILDFLAG(IS_WIN)
    if (!output_.empty()) {
      // Events may append to output_ while this write is outstanding.
      sending_.swap(output_);
      auto* op = write_.Begin(fd_.get(), base::BindOnce(
          &Connection::Written, base::Unretained(this)));
      if (!::WriteFile(fd_.get(), sending_.data(), sending_.size(), nullptr, op) &&
          ::GetLastError() != ERROR_IO_PENDING) {
        return Close();
      }
      write_.Watch();
      return;
    }
#else
    while (!output_.empty()) {
      ssize_t n = HANDLE_EINTR(
          send(fd_.get(), output_.data(), output_.size(), MSG_NOSIGNAL));
      if (n < 0 && errno == EAGAIN) {
        if (!write_) {
          write_ = Watcher::WatchWritable(
              fd_.get(),
              base::BindRepeating(&Connection::Write, base::Unretained(this)));
        }
        return;
      }
      if (n <= 0) {
        return Close();
      }
      output_.erase(0, n);
    }
    write_.reset();
#endif
    if (quit_) {
      content::GetUIThreadTaskRunner()->PostTask(
          FROM_HERE, base::BindOnce(&chrome::AttemptExit));
    } else if (closing_) {
      Close();
    } else if (std::exchange(resume_, false)) {
      ReadNext();
    }
  }

#if BUILDFLAG(IS_WIN)
  void Written(DWORD n) {
    if (!n || n != sending_.size())
      return Close();
    sending_.clear();
    Write();
  }

  Endpoint fd_;
  std::array<char, 16384> buffer_;
  std::string sending_;
  PipeOperation read_, write_;
#else
  base::ScopedFD fd_;
  std::unique_ptr<Watcher::Controller> read_, write_;
#endif
  std::string input_, output_;
  base::CallbackListSubscription prompts_;
  bool ready_;
  bool wants_ready_ = false;
  bool wants_load_ = false;
  bool resume_ = false;
  bool closing_ = false;
  bool quit_ = false;
  int seq_ = 0;
  base::WeakPtrFactory<Connection> weak_{this};
};

class Server : public ChromeBrowserMainExtraParts,
               public performance_manager::PageNodeObserver {
 public:
  explicit Server(base::FilePath path) : path_(std::move(path)) {}

 private:
  void PreBrowserStart() override {
#if BUILDFLAG(IS_WIN)
    Listen(true);
#else
    struct stat dir;
    PCHECK(stat(path_.DirName().value().c_str(), &dir) == 0);
    CHECK_EQ(dir.st_uid, geteuid());
    sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    CHECK_LT(base::strlcpy(address.sun_path, path_.value()),
             sizeof(address.sun_path));
    listener_.reset(socket(AF_UNIX, SOCK_STREAM, 0));
    PCHECK(listener_.is_valid());
    PCHECK(base::SetNonBlocking(listener_.get()));
    PCHECK(base::SetCloseOnExec(listener_.get()));
    PCHECK(bind(listener_.get(), reinterpret_cast<sockaddr*>(&address),
                sizeof(address)) == 0);
    PCHECK(chmod(path_.value().c_str(), 0600) == 0);
    PCHECK(listen(listener_.get(), 3) == 0);
    accept_ = Watcher::WatchReadable(
        listener_.get(),
        base::BindRepeating(&Server::Accept, base::Unretained(this)));
#endif
    PerformanceManager::GetGraph()->AddPageNodeObserver(this);
  }

  void PostBrowserStart() override {
    restored_ = SessionRestore::RegisterOnSessionRestoredCallback(
        base::BindRepeating(&Server::Restored, base::Unretained(this)));
    CheckReady();
  }

  void Restored(Profile*, int) {
    content::GetUIThreadTaskRunner()->PostTask(
        FROM_HERE, base::BindOnce(&Server::CheckReady, weak_.GetWeakPtr()));
  }

  void CheckReady() {
    if (ready_ || SessionRestore::IsAnySessionCurrentlyRestoring()) {
      return;
    }
    ready_ = true;
    for (auto& client : clients_) {
      if (client && client->connected()) {
        client->Ready();
      }
    }
  }

  void OnLoadingStateChanged(const PageNode* page,
                             PageNode::LoadingState previous) override {
    if (page->GetLoadingState() != PageNode::LoadingState::kLoadedBusy) {
      return;
    }
    auto contents = page->GetWebContents();
    if (contents && tabs::TabInterface::MaybeGetFromContents(contents.get())) {
      for (auto& client : clients_) {
        if (client && client->connected()) {
          client->Loaded(OpenTabData::Id(contents.get()),
                         contents->GetLastCommittedURL());
        }
      }
    }
  }

#if BUILDFLAG(IS_WIN)
  void Listen(bool first) {
    listener_ = CreateAutomationPipe(path_.value(), first);
    PCHECK(listener_.is_valid());
    auto* op = accept_.Begin(listener_.get(), base::BindOnce(
        &Server::Accept, base::Unretained(this)));
    if (!::ConnectNamedPipe(listener_.get(), op)) {
      const DWORD error = ::GetLastError();
      if (error == ERROR_PIPE_CONNECTED) {
        CHECK(::SetEvent(op->hEvent));
      } else {
        CHECK_EQ(error, static_cast<DWORD>(ERROR_IO_PENDING));
      }
    }
    accept_.Watch();
  }

  void Accept(DWORD) {
    auto fd = std::move(listener_);
    if (!IsCurrentUser(fd.get())) {
      fd.Close();
      return Listen(false);
    }
#else
  void Accept() {
    base::ScopedFD fd(HANDLE_EINTR(accept(listener_.get(), nullptr, nullptr)));
    net::UnixDomainServerSocket::Credentials peer;
    if (!fd.is_valid() ||
        !net::UnixDomainServerSocket::GetPeerCredentials(fd.get(), &peer) ||
        peer.user_id != geteuid()) {
      return;
    }
    PCHECK(base::SetNonBlocking(fd.get()));
    PCHECK(base::SetCloseOnExec(fd.get()));
#endif
    for (auto& client : clients_) {
      if (!client || !client->connected()) {
        client = std::make_unique<Connection>(std::move(fd), ready_);
#if BUILDFLAG(IS_WIN)
        Listen(false);
#endif
        return;
      }
    }
    auto busy =
        Encode(Error("busy", "Two connections already open").Set("id", 0));
#if BUILDFLAG(IS_WIN)
    // The busy response fits in an empty pipe's outbound buffer.
    OVERLAPPED op{};
    DWORD written;
    if (!::WriteFile(fd.get(), busy.data(), busy.size(), &written, &op) &&
        ::GetLastError() == ERROR_IO_PENDING) {
      ::GetOverlappedResult(fd.get(), &op, &written, TRUE);
    }
    fd.Close();
    Listen(false);
#else
    HANDLE_EINTR(send(fd.get(), busy.data(), busy.size(), MSG_NOSIGNAL));
#endif
  }

  void PostMainMessageLoopRun() override {
    PerformanceManager::GetGraph()->RemovePageNodeObserver(this);
    restored_ = {};
    clients_ = {};
#if BUILDFLAG(IS_WIN)
    accept_.Cancel();
    listener_.Close();
#else
    accept_.reset();
    listener_.reset();
    unlink(path_.value().c_str());
#endif
  }

  const base::FilePath path_;
  bool ready_ = false;
  base::CallbackListSubscription restored_;
#if BUILDFLAG(IS_WIN)
  Endpoint listener_;
  PipeOperation accept_;
#else
  base::ScopedFD listener_;
  std::unique_ptr<Watcher::Controller> accept_;
#endif
  std::array<std::unique_ptr<Connection>, 2> clients_;
  base::WeakPtrFactory<Server> weak_{this};
};

bool g_automation_enabled = false;

}  // namespace

void Register(ChromeBrowserMainParts& parts) {
  const auto* command = base::CommandLine::ForCurrentProcess();
  if (command->HasSwitch(kSwitch)) {
    g_automation_enabled = true;
    parts.AddParts(
        std::make_unique<Server>(command->GetSwitchValuePath(kSwitch)));
  }
}

bool IsEnabled() {
  return g_automation_enabled;
}

}  // namespace open_desktop::automation
