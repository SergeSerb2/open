// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Space Lock behavior adapted from Zen src/zen/spaces/ZenSpaceLock.sys.mjs
// and ZenSpaceManager.mjs, a9b6d24f890de22ec0ea6b547d278431a2c02ed1.
#include "open/space_lock.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/power_monitor/power_monitor.h"
#include "base/task/bind_post_task.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "open/live_folders.h"
#include "open/tab_actions.h"
#include "ui/base/idle/idle.h"

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/device_reauth/win/authenticator_win.h"
#endif

namespace open_desktop {
namespace {

using Window = BrowserWindowInterface;
constexpr char kProtected[] = "open.spaces.lock.protected";
constexpr char kIdleMinutes[] = "open.spaces.lock.idle_minutes";
constexpr char kSettleDelay[] = "open.spaces.lock.settle_delay_ms";

tabs::TabInterface* Blank(TabStripModel* strip) {
  for (auto* tab : *strip) {
    if (OpenTabData::From(tab).lock_tab())
      return tab;
  }
  return nullptr;
}

void Conceal(Window* window, bool entering = false) {
  auto& spaces = WindowSpaces::From(window);
  auto* active = window->GetTabStripModel()->GetActiveTab();
  if (active && OpenTabData::From(active).parent())
    active = OpenTabData::From(active).parent();
  if (!spaces.placeholder_tab().empty()) {
    // A peer owns the live page. Drop the captured frame too, including any
    // outstanding CopyFromSurface callback, before showing the blank.
    if (!entering)
      spaces.Find(spaces.active())->last_tab = spaces.placeholder_tab();
    spaces.ClearPlaceholder(window);
  } else if (!entering && active &&
             OpenTabData::From(active).kind() == TabKind::kEssential) {
    spaces.EnsureBlank(window, false);
    return;
  } else if (active && !OpenTabData::From(active).lock_tab() &&
             OpenTabData::From(active).space() == spaces.active()) {
    spaces.Find(spaces.active())->last_tab = OpenTabData::Id(active);
  }
  spaces.calendar_anchor.clear();
  spaces.EnsureBlank(window, true);
}

}  // namespace

// Locked Spaces also need a safe successor if the last ordinary tab closes.
void WindowSpaces::EnsureBlank(Window* window, bool select) {
  auto* strip = window->GetTabStripModel();
  if (auto* blank = Blank(strip)) {
    if (select && !blank->IsActivated())
      strip->ActivateTab(blank->GetHandle());
  } else {
    strip->InsertWebContentsAt(strip->count(),
                               OpenTabData::CreateLockTab(window->GetProfile()),
                               select ? ADD_ACTIVE : ADD_NONE);
  }
}

void WindowSpaces::DiscardUnusedBlank(Window* window) {
  if (closing_ || restoring_ || HasLockedSpace())
    return;
  auto* strip = window->GetTabStripModel();
  if (auto* blank = Blank(strip); blank && !blank->IsActivated())
    strip->CloseTab(blank->GetHandle(), CLOSE_NONE);
}

#if BUILDFLAG(IS_WIN)
void AuthenticateSpaces(base::OnceCallback<void(SpaceAuthResult)> done) {
  AuthenticatorWin::VerifyWithWindowsHello(
      u"Confirm it’s you to unlock your Spaces.",
      base::BindOnce(
          [](base::OnceCallback<void(SpaceAuthResult)> callback,
             AuthenticationResultStatusWin result) {
            std::move(callback).Run(
                result == AuthenticationResultStatusWin::kVerified
                    ? SpaceAuthResult::kVerified
                : result == AuthenticationResultStatusWin::kCanceled
                    ? SpaceAuthResult::kCanceled
                    : SpaceAuthResult::kError);
          },
          std::move(done)));
}
#endif

base::WeakPtr<SpaceLock> SpaceLock::Attach(Window* window) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  auto* profile = window->GetProfile();
  if (window->GetType() == Window::TYPE_NORMAL && !profile->IsOffTheRecord() &&
      !WindowSpaces::From(window).little() &&
      profile->GetPrefs()->GetBoolean("open.spaces.lock.enabled")) {
    if (!profile->GetUserData(kProtected))
      profile->SetUserData(kProtected,
                           std::unique_ptr<SpaceLock>(new SpaceLock(profile)));
    return static_cast<SpaceLock*>(profile->GetUserData(kProtected))
        ->weak_.GetWeakPtr();
  }
#endif
  return {};
}

SpaceLock::SpaceLock(Profile* profile) : profile_(profile->GetWeakPtr()) {
  suspended_ = base::PowerMonitor::GetInstance()
                   ->AddPowerSuspendObserverAndReturnSuspendedState(this);
  screen_subscription_ = ui::AddScreenLockCallback(
      base::BindRepeating(&SpaceLock::OnScreenLock, weak_.GetWeakPtr()));
  for (const auto [id, value] : profile->GetPrefs()->GetDict(kProtected))
    protected_.insert(id);
  if (!protected_.empty())
    poll_.Start(FROM_HERE, base::Seconds(1), this, &SpaceLock::Poll);
}

SpaceLock::~SpaceLock() {
  base::PowerMonitor::GetInstance()->RemovePowerSuspendObserver(this);
}

bool SpaceLock::Enabled(const std::string& id) const {
  return protected_.contains(id);
}

bool SpaceLock::Locked(const std::string& id) const {
  return Enabled(id) && !unlocked_.contains(id);
}

void SpaceLock::SetEnabled(const std::string& id, bool enabled) {
  auto* prefs = profile_->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, kProtected);
    if (enabled) {
      protected_.insert(id);
      unlocked_.insert(id);
      update->Set(id, true);
    } else {
      protected_.erase(id);
      unlocked_.erase(id);
      update->Remove(id);
    }
  }
  prefs->CommitPendingWrite();
  if (protected_.empty()) {
    poll_.Stop();
    idle_ = false;
    ask_on_return_ = false;
  } else if (!poll_.IsRunning()) {
    poll_.Start(FROM_HERE, base::Seconds(1), this, &SpaceLock::Poll);
  }
}

void SpaceLock::Toggle(Window* window, const std::string& id) {
  auto& spaces = WindowSpaces::From(window);
  if (!spaces.Find(id) || pending_)
    return;
  if (Locked(id)) {
    Ask(window, id, true);
    return;
  }
  SetEnabled(id, !Enabled(id));
  Refresh();
}

void SpaceLock::Forget(const std::string& id) {
  if (unlocked_.contains(id))
    SetEnabled(id, false);
}

void SpaceLock::OnSuspend() {
  suspended_ = true;
  LockAll(true);
}

void SpaceLock::OnResume() {
  suspended_ = false;
  Poll();
}

void SpaceLock::OnScreenLock(bool locked) {
  screen_locked_ = locked;
  if (locked)
    LockAll(true);
}

void SpaceLock::Poll() {
  if (!profile_ || suspended_ || !poll_.IsRunning())
    return;
  // CheckIdleStateIsLocked also observes the screensaver on both platforms.
  const bool locked = ui::CheckIdleStateIsLocked();
  const int minutes = profile_->GetPrefs()->GetInteger(kIdleMinutes);
  const bool idle = minutes > 0 && base::Seconds(ui::CalculateIdleTime()) >=
                                       base::Minutes(minutes);
  const bool away = locked || idle;
  const bool entering = (locked && !screen_locked_) || (idle && !idle_);
  screen_locked_ = locked;
  idle_ = idle;
  if (entering)
    LockAll(true);
  if (away || pending_ || !ask_on_return_)
    return;
  // Only the front window may prompt on return. Switching focus after a
  // cancellation must not start another prompt in a second window.
  auto* window = GlobalBrowserCollection::GetInstance()->GetActiveBrowser();
  if (!window)
    return;
  ask_on_return_ = false;
  auto* spaces = WindowSpaces::MaybeFrom(window);
  if (spaces && spaces->lock() == this && !spaces->closing() &&
      Locked(spaces->active()))
    Ask(window, spaces->active(), false);
}

void SpaceLock::LockNow() {
  LockAll(false);
}

void SpaceLock::LockAll(bool ask_on_return) {
  // Even a second lock with no open Spaces invalidates an outstanding prompt.
  if (unlocked_.empty() && !auth_error_ && !pending_)
    return;
  ++generation_;
  unlocked_.clear();
  auth_error_ = false;
  ask_on_return_ = ask_on_return;
  Refresh(/*relocking=*/true);
}

void SpaceLock::Refresh(bool relocking) {
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation([&](Window* window) {
    auto* spaces = WindowSpaces::MaybeFrom(window);
    if (!spaces || spaces->lock() != this || spaces->closing() ||
        spaces->restoring())
      return true;
    auto& state = spaces->lock_state;
    auto* strip = window->GetTabStripModel();
    if (Locked(spaces->active())) {
      if (relocking) {
        state.settle.Stop();
        state.waiting_for.clear();
        state.fallback.clear();
      }
      Conceal(window);
    } else {
      state.settle.Stop();
      state.waiting_for.clear();
      state.fallback.clear();
      if (auto* active = strip->GetActiveTab();
          active && OpenTabData::From(active).lock_tab() &&
          spaces->placeholder_tab().empty() && !spaces->empty_selection()) {
        auto* space = spaces->Find(spaces->active());
        auto* last = OpenTabData::Find(window->GetProfile(), space->last_tab);
        if (last && OpenTabData::From(last).space() == space->id &&
            last->GetBrowserWindowInterface() != window &&
            std::ranges::contains(SidebarTabs(window), last)) {
          spaces->SetPlaceholder(window, space->last_tab);
        } else {
          ActivateSpace(window, *space);
        }
      }
      if (spaces->HasLockedSpace()) {
        auto* active = strip->GetActiveTab();
        spaces->EnsureBlank(
            window, active && OpenTabData::From(active).Locked(*spaces));
      } else {
        spaces->DiscardUnusedBlank(window);
      }
    }
    spaces->Save(window);
    return true;
  });
}

void SpaceLock::Enter(Window* window, const std::string& id, bool cycling) {
  auto& spaces = WindowSpaces::From(window);
  auto& state = spaces.lock_state;
  state.settle.Stop();
  state.waiting_for.clear();
  ask_on_return_ = false;
  if (!Locked(spaces.active()))
    state.fallback = spaces.active();
  spaces.SelectEmpty(*spaces.Find(id));
  Conceal(window, /*entering=*/true);
  spaces.Save(window);
  if (cycling) {
    Settle(window->GetWeakPtr(), id);
  } else {
    Ask(window, id, false);
  }
}

void SpaceLock::Settle(base::WeakPtr<Window> window, std::string id) {
  auto& state = WindowSpaces::From(window.get()).lock_state;
  const auto delay =
      base::Milliseconds(profile_->GetPrefs()->GetInteger(kSettleDelay));
  state.settle.Start(
      FROM_HERE, delay,
      base::BindOnce(
          [](base::WeakPtr<SpaceLock> self, base::WeakPtr<Window> win,
             std::string target) {
            if (!self || !win)
              return;
            auto& spaces = WindowSpaces::From(win.get());
            if (spaces.closing() || spaces.active() != target ||
                !self->Locked(target))
              return;
            self->Ask(win.get(), target, false);
          },
          weak_.GetWeakPtr(), window, std::move(id)));
}

void SpaceLock::Retry(Window* window) {
  Ask(window, WindowSpaces::From(window).active(), false);
}

void SpaceLock::Ask(Window* window, std::string id, bool disable) {
  auto& spaces = WindowSpaces::From(window);
  auto& state = spaces.lock_state;
  state.settle.Stop();
  if (!Locked(id) || spaces.closing() || pending_)
    return;
  if (suspended_ || ui::CheckIdleStateIsLocked() || idle_) {
    ask_on_return_ = true;
    return;
  }
  ask_on_return_ = false;
  state.waiting_for = id;
  pending_ = true;
  auth_error_ = false;
  ++requests_;
  spaces.NotifyChanged();
  spaces.NotifyPeers(window);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  AuthenticateSpaces(base::BindPostTaskToCurrentDefault(base::BindOnce(
      &SpaceLock::Complete, weak_.GetWeakPtr(), window->GetWeakPtr(),
      std::move(id), disable, generation_)));
#else
  NOTREACHED();
#endif
}

void SpaceLock::Complete(base::WeakPtr<Window> window,
                         std::string id,
                         bool disable,
                         int generation,
                         SpaceAuthResult result) {
  pending_ = false;
  if (!profile_)
    return;
  if (generation != generation_ || !window || !Locked(id) || idle_ ||
      ui::CheckIdleStateIsLocked() || suspended_) {
    Refresh();
    return;
  }
  auto& spaces = WindowSpaces::From(window.get());
  auto& state = spaces.lock_state;
  const bool current = !spaces.closing() && state.waiting_for == id;
  state.waiting_for.clear();
  if (result == SpaceAuthResult::kVerified && current) {
    // Nobody could use these tabs until now, so they are not old.
    for (auto* other : GetAllBrowserWindowInterfaces()) {
      const auto* locked = WindowSpaces::MaybeFrom(other);
      if (!locked || other->GetProfile() != profile_)
        continue;
      for (auto* tab : *other->GetTabStripModel()) {
        if (auto& data = OpenTabData::From(tab); data.Locked(*locked))
          data.Use(tab);
      }
    }
    for (const auto [key, value] : profile_->GetPrefs()->GetDict(kProtected))
      unlocked_.insert(key);
    if (disable)
      SetEnabled(id, false);
  } else if (result == SpaceAuthResult::kError) {
    auth_error_ = true;
  } else if (result == SpaceAuthResult::kCanceled && current && !disable &&
             spaces.active() == id && !Locked(state.fallback)) {
    if (auto* fallback = spaces.Find(state.fallback))
      ActivateSpace(window.get(), *fallback);
  }
  Refresh();
  if (result == SpaceAuthResult::kVerified && current && profile_)
    live_folders::OnSpacesUnlocked(profile_.get());
}

}  // namespace open_desktop
