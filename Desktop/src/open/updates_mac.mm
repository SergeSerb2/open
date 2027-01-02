#include "open/updates.h"

#import <Foundation/Foundation.h>

#include "base/apple/foundation_util.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/lifetime/termination_notification.h"
#include "chrome/browser/mac/relauncher.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/common/content_paths.h"
#import "open/updater_sparkle.h"

namespace open_desktop::updates {
namespace {

constexpr base::TimeDelta kStartDelay = base::Seconds(120);
constexpr base::TimeDelta kPatience = base::Days(7);

struct State {
  bool started = false;
  base::RepeatingClosureList observers;
  base::CallbackListSubscription terminating;
  base::WallClockTimer overdue;
  base::FilePath moved_to;
};

State& GetState() {
  static base::NoDestructor<State> state;
  return *state;
}

bool OlderThanPatience(NSDate* date) {
  return date && base::Time::Now() - base::Time::FromNSDate(date) >= kPatience;
}

void OnChanged() {
  auto& state = GetState();
  OpenUpdater* updater = OpenUpdater.shared;
  state.overdue.Stop();
  if (updater.phase == OpenUpdatePhaseReady && updater.security &&
      !OlderThanPatience(updater.readySince)) {
    state.overdue.Start(
        FROM_HERE, base::Time::FromNSDate(updater.readySince) + kPatience,
        base::BindOnce(&OnChanged));
  }
  state.observers.Notify();
}

// Nothing can cancel the exit from here on. Chromium starts the app again when
// kRestartLastSessionOnShutdown is set. That would race the swap of the app, so
// clear it when somebody else does the start. kWasRestarted stays, and with it
// the next start restores the session.
void OnTerminating() {
  auto& state = GetState();
  auto* prefs = g_browser_process->local_state();
  const bool relaunch = prefs->GetBoolean(prefs::kRestartLastSessionOnShutdown);
  bool taken = false;
  if (relaunch && !state.moved_to.empty()) {
    base::FilePath helper;
    taken = base::PathService::Get(content::CHILD_PROCESS_EXE, &helper) &&
            mac_relauncher::RelaunchAppAtPathWithHelper(
                helper, state.moved_to, {},
                base::CommandLine::ForCurrentProcess()->argv());
  } else {
    taken = [OpenUpdater.shared prepareForExitWithRelaunch:relaunch];
  }
  if (taken) {
    prefs->ClearPref(prefs::kRestartLastSessionOnShutdown);
  }
}

}  // namespace

void Start() {
  auto& state = GetState();
  // A browser under test must not replace itself.
  if (state.started ||
      base::CommandLine::ForCurrentProcess()->HasSwitch("test-type")) {
    return;
  }
  state.started = true;
  state.terminating =
      browser_shutdown::AddAppTerminatingCallback(base::BindOnce(&OnTerminating));
  OpenUpdater.shared.changed = ^{
    OnChanged();
  };
  [OpenUpdater.shared start];
}

void StartInBackground() {
  if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
          "disable-background-networking")) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, base::BindOnce(&Start), kStartDelay);
  }
}

Status GetStatus() {
  OpenUpdater* updater = OpenUpdater.shared;
  Status status;
  status.supported = GetState().started && updater.phase != OpenUpdatePhaseOff;
  if (!status.supported) {
    return status;
  }
  status.automatic = updater.automatic;
  status.ready = updater.phase == OpenUpdatePhaseReady;
  status.overdue = status.ready && updater.security &&
                   OlderThanPatience(updater.readySince);
  status.notes_url = base::SysNSStringToUTF8(updater.releaseNotes.absoluteString);
  if (updater.phase == OpenUpdatePhaseNeedsMove) {
    status.problem = "Move Open Desktop to Applications to get updates.";
  } else if (updater.phase == OpenUpdatePhaseDamaged) {
    status.problem = "This copy of Open Desktop is damaged. Download it again.";
  } else if ((updater.phase == OpenUpdatePhaseOffline ||
              updater.phase == OpenUpdatePhaseFailed) &&
             OlderThanPatience(updater.lastSuccess)) {
    status.problem = "No update check has worked for 7 days.";
  }
  return status;
}

base::CallbackListSubscription Observe(base::RepeatingClosure changed) {
  return GetState().observers.Add(std::move(changed));
}

void SetAutomatic(bool automatic) {
  OpenUpdater.shared.automatic = automatic;
  OnChanged();
}

void Download() {
  [OpenUpdater.shared download];
}

void MoveToApplications(base::OnceClosure failed) {
  __block base::OnceClosure on_failed = std::move(failed);
  [OpenUpdater.shared moveToApplications:^(NSURL* app) {
    if (!app) {
      std::move(on_failed).Run();
      return;
    }
    GetState().moved_to = base::apple::NSURLToFilePath(app);
    chrome::AttemptRestart();
  }];
}

}  // namespace open_desktop::updates
