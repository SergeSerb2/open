#include <windows.h>

#include <array>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/process/process_handle.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/win/scoped_handle.h"
#include "content/public/browser/browser_thread.h"
#include "crypto/hash.h"
#include "open/agents/link.h"
#include "open/automation/pipe_win.h"

namespace open_desktop::agents {
namespace {

using automation::PipeOperation;

constexpr size_t kMaxInput = 1 << 20;

base::FilePath ProgramOf(HANDLE process) {
  std::array<wchar_t, MAX_PATH * 4> path;
  DWORD size = path.size();
  return ::QueryFullProcessImageNameW(process, 0, path.data(), &size)
             ? base::FilePath(std::wstring_view(path.data(), size))
             : base::FilePath();
}

base::win::ScopedHandle OpenPeer(DWORD pid) {
  return base::win::ScopedHandle(
      ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
}

class WinLink : public Link {
 public:
  explicit WinLink(base::win::ScopedHandle pipe) : pipe_(std::move(pipe)) {
    ULONG pid = 0;
    ::GetNamedPipeClientProcessId(pipe_.get(), &pid);
    auto peer = OpenPeer(pid);
    program_ = ProgramOf(peer.get());
    parent_ = ProgramOf(OpenPeer(base::GetParentProcessId(peer.get())).get());
  }
  ~WinLink() override {
    read_.Cancel();
    write_.Cancel();
  }

  void Start(base::RepeatingCallback<void(std::string)> line,
             base::OnceClosure closed) override {
    line_ = std::move(line);
    closed_ = std::move(closed);
    ReadNext();
  }

  void Send(std::string line) override {
    output_ += std::move(line);
    if (!write_.pending()) {
      Write();
    }
  }

  base::FilePath program() const override { return program_; }
  base::FilePath parent_program() const override { return parent_; }

 private:
  void ReadNext() {
    auto* op = read_.Begin(
        pipe_.get(), base::BindOnce(&WinLink::Read, base::Unretained(this)));
    if (!::ReadFile(pipe_.get(), buffer_.data(), buffer_.size(), nullptr, op) &&
        ::GetLastError() != ERROR_IO_PENDING) {
      return CloseLater();
    }
    read_.Watch();
  }

  void Read(DWORD n) {
    input_.append(buffer_.data(), n);
    if (!n || input_.size() > kMaxInput) {
      return CloseLater();
    }
    auto self = weak_.GetWeakPtr();
    for (size_t end; self && (end = input_.find('\n')) != std::string::npos;) {
      std::string line = input_.substr(0, end);
      input_.erase(0, end + 1);
      line_.Run(std::move(line));
    }
    if (self) {
      ReadNext();
    }
  }

  void Write() {
    if (output_.empty()) {
      return;
    }
    sending_.swap(output_);
    auto* op = write_.Begin(pipe_.get(), base::BindOnce(&WinLink::Written,
                                                       base::Unretained(this)));
    if (!::WriteFile(pipe_.get(), sending_.data(), sending_.size(), nullptr,
                     op) &&
        ::GetLastError() != ERROR_IO_PENDING) {
      return CloseLater();
    }
    write_.Watch();
  }

  void Written(DWORD n) {
    if (n != sending_.size()) {
      return CloseLater();
    }
    sending_.clear();
    Write();
  }

  // The caller can still hold this object, so report it later.
  void CloseLater() {
    if (closed_) {
      content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                                   std::move(closed_));
    }
  }

  base::win::ScopedHandle pipe_;
  std::array<char, 16384> buffer_;
  std::string input_, output_, sending_;
  base::RepeatingCallback<void(std::string)> line_;
  base::OnceClosure closed_;
  base::FilePath program_, parent_;
  PipeOperation read_, write_;
  base::WeakPtrFactory<WinLink> weak_{this};
};

class WinListener : public Listener {
 public:
  WinListener(std::wstring path,
              base::win::ScopedHandle first,
              Accepted accepted)
      : path_(std::move(path)), accepted_(std::move(accepted)) {
    Wait(std::move(first));
  }
  ~WinListener() override { accept_.Cancel(); }

 private:
  void Wait(base::win::ScopedHandle pipe) {
    if (!pipe.is_valid()) {
      return;  // Windows has no more. Connected agents continue.
    }
    pipe_ = std::move(pipe);
    auto* op = accept_.Begin(
        pipe_.get(),
        base::BindOnce(&WinListener::Accept, base::Unretained(this)));
    if (!::ConnectNamedPipe(pipe_.get(), op) &&
        ::GetLastError() != ERROR_IO_PENDING) {
      // A program is there, or was there and left. Accept() finds out.
      ::SetEvent(op->hEvent);
    }
    accept_.Watch();
  }

  void Accept(DWORD) {
    auto pipe = std::move(pipe_);
    // agents.cc limits the connections.
    Wait(automation::CreateAutomationPipe(path_, /*first=*/false,
                                          PIPE_UNLIMITED_INSTANCES));
    if (automation::IsCurrentUser(pipe.get())) {
      accepted_.Run(std::make_unique<WinLink>(std::move(pipe)));
    }
  }

  const std::wstring path_;
  const Accepted accepted_;
  base::win::ScopedHandle pipe_;
  PipeOperation accept_;
};

}  // namespace

std::unique_ptr<Listener> Listener::Create(const base::FilePath& folder,
                                           Accepted accepted) {
  // open-agent keeps its keys in this folder. socket.go makes the same name.
  ::CreateDirectoryW(folder.value().c_str(), nullptr);
  const auto hash = crypto::hash::Sha256(folder.AsUTF8Unsafe());
  const std::wstring path = base::StrCat(
      {LR"(\\.\pipe\open-agent-)",
       base::ASCIIToWide(base::ToLowerASCII(
           base::HexEncode(base::span(hash).first<16>())))});
  // Fails if another Open listens already.
  auto pipe = automation::CreateAutomationPipe(path, /*first=*/true,
                                               PIPE_UNLIMITED_INSTANCES);
  if (!pipe.is_valid()) {
    return nullptr;
  }
  return std::make_unique<WinListener>(path, std::move(pipe),
                                       std::move(accepted));
}

}  // namespace open_desktop::agents
