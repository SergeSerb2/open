#ifndef OPEN_AUTOMATION_PIPE_WIN_H_
#define OPEN_AUTOMATION_PIPE_WIN_H_

#include <windows.h>
#include <sddl.h>

#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/win/access_token.h"
#include "base/win/object_watcher.h"
#include "base/win/scoped_handle.h"
#include "base/win/scoped_localalloc.h"

namespace open_desktop::automation {

// One operation per direction. Keep the event, OVERLAPPED and caller's
// buffer alive until completion, including during browser shutdown.
class PipeOperation : public base::win::ObjectWatcher::Delegate {
 public:
  ~PipeOperation() override { Cancel(); }

  OVERLAPPED* Begin(HANDLE pipe, base::OnceCallback<void(DWORD)> done) {
    CHECK(!done_);
    CHECK(event_.is_valid());
    CHECK(::ResetEvent(event_.get()));
    operation_ = {};
    operation_.hEvent = event_.get();
    pipe_ = pipe;
    done_ = std::move(done);
    return &operation_;
  }

  void Watch() {
    CHECK(watcher_.StartWatchingOnce(event_.get(), this));
  }

  void Cancel() {
    if (!done_)
      return;
    watcher_.StopWatching();
    ::CancelIoEx(pipe_, &operation_);
    DWORD ignored;
    ::GetOverlappedResult(pipe_, &operation_, &ignored, TRUE);
    done_.Reset();
  }

  bool pending() const { return !!done_; }

 private:
  void OnObjectSignaled(HANDLE) override {
    DWORD bytes = 0;
    if (!::GetOverlappedResult(pipe_, &operation_, &bytes, FALSE))
      bytes = 0;
    std::move(done_).Run(bytes);
  }

  base::win::ScopedHandle event_{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
  base::win::ObjectWatcher watcher_;
  OVERLAPPED operation_{};
  HANDLE pipe_ = nullptr;
  base::OnceCallback<void(DWORD)> done_;
};

inline base::win::ScopedHandle CreateAutomationPipe(const std::wstring& path,
                                                   bool first) {
  CHECK(path.starts_with(LR"(\\.\pipe\)"));
  auto token = base::win::AccessToken::FromCurrentProcess();
  CHECK(token);
  auto sid = token->User().ToSddlString();
  CHECK(sid);
  const auto acl = L"D:P(A;;GA;;;" + *sid + L")";
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(
      acl.c_str(), SDDL_REVISION_1, &descriptor, nullptr));
  base::win::ScopedLocalAlloc security(descriptor);
  SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
  base::win::ScopedHandle pipe(::CreateNamedPipeW(
      path.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
                        (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
      PIPE_TYPE_BYTE | PIPE_REJECT_REMOTE_CLIENTS, 3, 65536, 65536, 0,
      &attributes));
  PCHECK(pipe.is_valid());
  return pipe;
}

inline bool IsCurrentUser(HANDLE pipe) {
  ULONG pid = 0;
  if (!::GetNamedPipeClientProcessId(pipe, &pid))
    return false;
  base::win::ScopedHandle process(
      ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
  if (!process.is_valid())
    return false;
  auto peer = base::win::AccessToken::FromProcess(process.get());
  auto self = base::win::AccessToken::FromCurrentProcess();
  return peer && self && peer->User() == self->User();
}

}  // namespace open_desktop::automation

#endif  // OPEN_AUTOMATION_PIPE_WIN_H_
