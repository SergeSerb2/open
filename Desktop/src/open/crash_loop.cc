#include "open/crash_loop.h"

#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"

namespace open_desktop {
namespace {

constexpr char kKey[] = "open.crash_loop";
constexpr char kCrashWindowSwitch[] = "open-crash-window-ms";
constexpr base::TimeDelta kQuickCrashWindow = base::Seconds(60);

base::TimeDelta CrashWindow() {
  const auto* command = base::CommandLine::ForCurrentProcess();
  if ((command->HasSwitch("automation-socket") ||
       command->HasSwitch("test-type")) &&
      command->HasSwitch(kCrashWindowSwitch)) {
    int ms = 0;
    if (base::StringToInt(command->GetSwitchValueASCII(kCrashWindowSwitch),
                          &ms) &&
        ms > 0) {
      return base::Milliseconds(ms);
    }
  }
  return kQuickCrashWindow;
}

int ReadQuickCrashes(const base::FilePath& path) {
  std::string raw;
  if (!base::ReadFileToString(path, &raw)) {
    return 0;
  }
  std::string trimmed;
  base::TrimWhitespaceASCII(raw, base::TRIM_ALL, &trimmed);
  int count = 0;
  if (!base::StringToInt(trimmed, &count) || count < 0) {
    return 0;
  }
  return count;
}

}  // namespace

// static
void CrashLoop::Attach(base::SupportsUserData* profile,
                       const base::FilePath& directory) {
  if (!profile) {
    return;
  }
  const base::FilePath path = directory.AppendASCII(kFileName);
  const int quick_crashes = ReadQuickCrashes(path);
  base::ImportantFileWriter::WriteFileAtomically(
      path, base::NumberToString(quick_crashes + 1));
  profile->SetUserData(kKey,
                       base::WrapUnique(new CrashLoop(path, quick_crashes)));
}

// static
CrashLoop* CrashLoop::Get(base::SupportsUserData* profile) {
  return profile ? static_cast<CrashLoop*>(profile->GetUserData(kKey))
                 : nullptr;
}

// static
bool CrashLoop::HoldLoads(base::SupportsUserData* profile) {
  auto* guard = Get(profile);
  return guard && guard->hold_loads_;
}

// static
void CrashLoop::ConsumeHold(base::SupportsUserData* profile) {
  if (auto* guard = Get(profile)) {
    guard->hold_loads_ = false;
  }
}

// static
void CrashLoop::MarkClean(base::SupportsUserData* profile) {
  if (auto* guard = Get(profile)) {
    guard->ResetCount();
  }
}

// static
void CrashLoop::OnTabActivated(base::SupportsUserData* profile) {
  if (auto* guard = Get(profile)) {
    guard->tab_activated_.Notify();
  }
}

CrashLoop::CrashLoop(base::FilePath path, int quick_crashes)
    : path_(std::move(path)),
      quick_crashes_(quick_crashes),
      hold_loads_(quick_crashes >= 2),
      runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {
  healthy_timer_.Start(FROM_HERE, CrashWindow(), this, &CrashLoop::ResetCount);
}

CrashLoop::~CrashLoop() {
  ResetCount();
}

base::CallbackListSubscription CrashLoop::ObserveTabActivated(
    base::RepeatingClosure callback) {
  return tab_activated_.Add(std::move(callback));
}

void CrashLoop::ResetCount() {
  healthy_timer_.Stop();
  if (std::exchange(cleared_, true)) {
    return;
  }
  runner_->PostTask(
      FROM_HERE,
      base::BindOnce([](base::FilePath path) { base::DeleteFile(path); },
                     path_));
}

}  // namespace open_desktop
