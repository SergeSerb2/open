#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <array>
#include <utility>

#include "base/files/file_descriptor_watcher_posix.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/posix/eintr_wrapper.h"
#include "base/process/process_handle.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "content/public/browser/browser_thread.h"
#include "net/socket/unix_domain_server_socket_posix.h"
#include "open/agents/link.h"

namespace open_desktop::agents {
namespace {

using Watcher = base::FileDescriptorWatcher;

// A request holds one tool call, never a file.
constexpr size_t kMaxInput = 1 << 20;

base::ProcessId PeerProcess(int fd) {
#if BUILDFLAG(IS_MAC)
  pid_t pid = 0;
  socklen_t size = sizeof(pid);
  return getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &size) == 0 ? pid : 0;
#else
  net::UnixDomainServerSocket::Credentials peer;
  return net::UnixDomainServerSocket::GetPeerCredentials(fd, &peer)
             ? peer.process_id
             : 0;
#endif
}

class PosixLink : public Link {
 public:
  explicit PosixLink(base::ScopedFD fd) : fd_(std::move(fd)) {
    const base::ProcessId peer = PeerProcess(fd_.get());
    program_ = base::GetProcessExecutablePath(peer);
    parent_ =
        base::GetProcessExecutablePath(base::GetParentProcessId(peer));
  }

  void Start(base::RepeatingCallback<void(std::string)> line,
             base::OnceClosure closed) override {
    line_ = std::move(line);
    closed_ = std::move(closed);
    read_ = Watcher::WatchReadable(
        fd_.get(),
        base::BindRepeating(&PosixLink::Read, base::Unretained(this)));
  }

  void Send(std::string line) override {
    output_ += std::move(line);
    if (!write_) {
      Write();
    }
  }

  base::FilePath program() const override { return program_; }
  base::FilePath parent_program() const override { return parent_; }

 private:
  void Read() {
    std::array<char, 16384> buffer;
    const ssize_t n =
        HANDLE_EINTR(recv(fd_.get(), buffer.data(), buffer.size(), 0));
    if (n < 0 && errno == EAGAIN) {
      return;
    }
    if (n > 0) {
      input_.append(buffer.data(), n);
    }
    if (n <= 0 || input_.size() > kMaxInput) {
      return Close();
    }
    auto self = weak_.GetWeakPtr();
    for (size_t end; self && (end = input_.find('\n')) != std::string::npos;) {
      std::string line = input_.substr(0, end);
      input_.erase(0, end + 1);
      line_.Run(std::move(line));
    }
  }

  void Write() {
    while (!output_.empty()) {
      const ssize_t n = HANDLE_EINTR(
          send(fd_.get(), output_.data(), output_.size(), MSG_NOSIGNAL));
      if (n < 0 && errno == EAGAIN) {
        if (!write_) {
          write_ = Watcher::WatchWritable(
              fd_.get(),
              base::BindRepeating(&PosixLink::Write, base::Unretained(this)));
        }
        return;
      }
      if (n <= 0) {
        // The caller can still hold this object, so report it later.
        write_.reset();
        content::GetUIThreadTaskRunner({})->PostTask(
            FROM_HERE, base::BindOnce(&PosixLink::Close, weak_.GetWeakPtr()));
        return;
      }
      output_.erase(0, n);
    }
    write_.reset();
  }

  void Close() {
    read_.reset();
    write_.reset();
    if (closed_) {
      std::move(closed_).Run();
    }
  }

  base::ScopedFD fd_;
  std::unique_ptr<Watcher::Controller> read_, write_;
  base::RepeatingCallback<void(std::string)> line_;
  base::OnceClosure closed_;
  std::string input_, output_;
  base::FilePath program_, parent_;
  base::WeakPtrFactory<PosixLink> weak_{this};
};

class PosixListener : public Listener {
 public:
  PosixListener(base::ScopedFD lock,
                base::ScopedFD fd,
                base::FilePath path,
                Accepted accepted)
      : lock_(std::move(lock)),
        fd_(std::move(fd)),
        path_(std::move(path)),
        accepted_(std::move(accepted)),
        watch_(Watcher::WatchReadable(
            fd_.get(),
            base::BindRepeating(&PosixListener::Accept,
                                base::Unretained(this)))) {}
  ~PosixListener() override { unlink(path_.value().c_str()); }

 private:
  void Accept() {
    base::ScopedFD fd(HANDLE_EINTR(accept(fd_.get(), nullptr, nullptr)));
    net::UnixDomainServerSocket::Credentials peer;
    if (!fd.is_valid() ||
        !net::UnixDomainServerSocket::GetPeerCredentials(fd.get(), &peer) ||
        peer.user_id != geteuid() || !base::SetNonBlocking(fd.get()) ||
        !base::SetCloseOnExec(fd.get())) {
      return;
    }
    accepted_.Run(std::make_unique<PosixLink>(std::move(fd)));
  }

  const base::ScopedFD lock_;
  base::ScopedFD fd_;
  const base::FilePath path_;
  const Accepted accepted_;
  std::unique_ptr<Watcher::Controller> watch_;
};

}  // namespace

std::unique_ptr<Listener> Listener::Create(const base::FilePath& folder,
                                           Accepted accepted) {
  const base::FilePath path = folder.Append("socket");
  sockaddr_un address = {};
  address.sun_family = AF_UNIX;
  if (base::strlcpy(address.sun_path, path.value()) >=
      sizeof(address.sun_path)) {
    LOG(ERROR) << "Agents are off. The socket path is too long: " << path;
    return nullptr;
  }
  // Another user must not own the folder or swap the socket in it. All checks
  // use the open folder, so a link cannot take its place between two of them.
  struct stat info;
  mkdir(folder.value().c_str(), 0700);
  const base::ScopedFD directory(
      HANDLE_EINTR(open(folder.value().c_str(),
                        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)));
  if (!directory.is_valid() || fstat(directory.get(), &info) != 0 ||
      info.st_uid != geteuid() || fchmod(directory.get(), 0700) != 0) {
    LOG(ERROR) << "Agents are off. This folder is not private: " << folder;
    return nullptr;
  }
  // Only the browser that holds the lock touches the socket. The system drops
  // the lock when that browser ends, also after a crash.
  base::ScopedFD lock(HANDLE_EINTR(openat(directory.get(), "lock",
                                          O_RDWR | O_CREAT | O_NOFOLLOW |
                                              O_CLOEXEC,
                                          0600)));
  if (!lock.is_valid() ||
      HANDLE_EINTR(flock(lock.get(), LOCK_EX | LOCK_NB)) != 0) {
    PLOG(WARNING) << "Another browser serves agents at " << path;
    return nullptr;
  }
  auto* raw = reinterpret_cast<sockaddr*>(&address);
  unlink(path.value().c_str());  // A crash can leave it behind.
  base::ScopedFD fd(socket(AF_UNIX, SOCK_STREAM, 0));
  if (!fd.is_valid() || !base::SetNonBlocking(fd.get()) ||
      !base::SetCloseOnExec(fd.get()) ||
      bind(fd.get(), raw, sizeof(address)) != 0 ||
      chmod(path.value().c_str(), 0600) != 0 || listen(fd.get(), 8) != 0) {
    PLOG(ERROR) << "Agents are off. No socket at " << path;
    return nullptr;
  }
  return std::make_unique<PosixListener>(std::move(lock), std::move(fd), path,
                                         std::move(accepted));
}

}  // namespace open_desktop::agents
