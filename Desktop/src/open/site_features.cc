// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// In-place Space Routing navigation throttle adapted from Zen Browser:
//   src/zen/space-routing/ZenSpaceRoutingNavigation.sys.mjs (commit a9b6d24f)

#include "open/site_features.h"

#include <map>
#include <memory>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/boosts.h"
#include "open/live_folders.h"
#include "open/media_controls.h"
#include "open/site_control.h"
#include "open/space_routing.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace open_desktop {
namespace {

class BoostsTabObserver : public content::WebContentsObserver {
 public:
  explicit BoostsTabObserver(tabs::TabInterface* tab)
      : content::WebContentsObserver(tab->GetContents()),
        discarded_(tab->RegisterWillDiscardContents(
            base::BindRepeating(&BoostsTabObserver::OnWillDiscard,
                                base::Unretained(this)))),
        detaching_(tab->RegisterWillDetach(
            base::BindRepeating(&BoostsTabObserver::OnWillDetach,
                                base::Unretained(this)))) {}
  ~BoostsTabObserver() override = default;

 private:
  void OnWillDiscard(tabs::TabInterface*,
                     content::WebContents*,
                     content::WebContents* replacement) {
    Observe(replacement);
  }

  void OnWillDetach(tabs::TabInterface* tab,
                    tabs::TabInterface::DetachReason reason) {
    if (reason != tabs::TabInterface::DetachReason::kDelete) {
      return;
    }
    auto* window = tab->GetBrowserWindowInterface();
    auto* profile = window ? window->GetProfile() : nullptr;
    if (!profile || live_folders::IsPruning(profile)) {
      return;
    }
    const auto& live_item = OpenTabData::From(tab).live_folder_item_id();
    if (live_item.has_value()) {
      live_folders::RecordDismissal(profile, *live_item);
    }
  }

  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!handle->IsInPrimaryMainFrame() || !handle->HasCommitted() ||
        handle->IsSameDocument()) {
      return;
    }
    boosts::ApplyToWebContents(web_contents());
  }

  void DOMContentLoaded(content::RenderFrameHost* rfh) override {
    if (rfh == web_contents()->GetPrimaryMainFrame()) {
      boosts::ApplyToWebContents(web_contents());
    }
  }

  base::CallbackListSubscription discarded_;
  base::CallbackListSubscription detaching_;
};

class WindowSiteFeatures : public TabStripModelObserver {
 public:
  DECLARE_USER_DATA(WindowSiteFeatures);

  explicit WindowSiteFeatures(BrowserWindowInterface* window)
      : window_(window),
        media_controls_(window),
        site_control_(window),
        registration_(window->GetUnownedUserDataHost(), *this) {
    auto* prefs = window->GetProfile()->GetPrefs();
    pref_registrar_.Init(prefs);
    pref_registrar_.Add(
        kSeparateEssentialsPref,
        base::BindRepeating(&WindowSiteFeatures::OnSeparateEssentialsChanged,
                            base::Unretained(this)));
    pref_registrar_.Add(
        boosts::kBoostsEnabledPref,
        base::BindRepeating(&WindowSiteFeatures::OnBoostsEnabledChanged,
                            base::Unretained(this)));

    auto* strip = window->GetTabStripModel();
    strip->AddObserver(this);
    for (auto* tab : *strip) {
      AttachBoostObserver(tab);
    }
  }

  ~WindowSiteFeatures() override {
    window_->GetTabStripModel()->RemoveObserver(this);
  }

 private:
  void OnSeparateEssentialsChanged() {
    WindowSpaces::From(window_).SetSeparateEssentials(
        window_->GetProfile()->GetPrefs()->GetBoolean(kSeparateEssentialsPref));
  }

  void OnBoostsEnabledChanged() {
    boosts::ApplyToProfileTabs(window_->GetProfile());
  }

  void AttachBoostObserver(tabs::TabInterface* tab) {
    if (!tab || boost_observers_.contains(tab)) {
      return;
    }
    boost_observers_.emplace(tab, std::make_unique<BoostsTabObserver>(tab));
  }

  void OnTabStripModelChanged(
      TabStripModel*,
      const TabStripModelChange& change,
      const TabStripSelectionChange&) override {
    if (change.type() == TabStripModelChange::kInserted) {
      for (const auto& item : change.GetInsert()->contents) {
        AttachBoostObserver(item.tab);
      }
    } else if (change.type() == TabStripModelChange::kRemoved) {
      for (const auto& item : change.GetRemove()->contents) {
        boost_observers_.erase(item.tab);
      }
    }
  }

  raw_ptr<BrowserWindowInterface> window_;
  media_controls::MediaControlsController media_controls_;
  site_control::SiteControlController site_control_;
  PrefChangeRegistrar pref_registrar_;
  std::map<tabs::TabInterface*, std::unique_ptr<BoostsTabObserver>>
      boost_observers_;
  ui::ScopedUnownedUserData<WindowSiteFeatures> registration_;
};

DEFINE_USER_DATA(WindowSiteFeatures);

void OpenRoutedInPlaceTab(base::WeakPtr<BrowserWindowInterface> window,
                          GURL url,
                          std::string target_space_id) {
  if (!window) {
    return;
  }
  auto& spaces = WindowSpaces::From(window.get());
  const auto* target_space = spaces.Find(target_space_id);
  if (!target_space) {
    return;
  }
  NavigateParams params(window.get(), url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.open_container = target_space->container;
  params.open_skip_space_routing = true;
  auto insertion = spaces.SetInsertionSpace(target_space->id);
  Navigate(&params);
}

void MoveInitialRoutedTab(base::WeakPtr<BrowserWindowInterface> window,
                          base::WeakPtr<tabs::TabInterface> tab,
                          std::string target_space_id,
                          bool was_selected) {
  if (!window || !tab) {
    return;
  }
  auto& spaces = WindowSpaces::From(window.get());
  const auto* target_space = spaces.Find(target_space_id);
  if (!target_space) {
    return;
  }
  MoveTab(tab.get(), *target_space);
  if (was_selected) {
    ActivateTab(tab.get());
  }
}

class SpaceRoutingThrottle : public content::NavigationThrottle {
 public:
  explicit SpaceRoutingThrottle(content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}
  ~SpaceRoutingThrottle() override = default;

  ThrottleCheckResult WillStartRequest() override { return CheckRoute(); }
  ThrottleCheckResult WillRedirectRequest() override { return CheckRoute(); }
  const char* GetNameForLogging() override { return "OpenSpaceRoutingThrottle"; }

 private:
  ThrottleCheckResult CheckRoute() {
    auto* handle = navigation_handle();
    if (!handle->IsInPrimaryMainFrame() || handle->IsSameDocument() ||
        handle->GetRestoreType() != content::RestoreType::kNotRestored ||
        handle->GetReloadType() != content::ReloadType::NONE) {
      return PROCEED;
    }
    const GURL& url = handle->GetURL();
    if (!url.SchemeIsHTTPOrHTTPS()) {
      return PROCEED;
    }
    auto* contents = handle->GetWebContents();
    auto* tab = tabs::TabInterface::MaybeGetFromContents(contents);
    auto* window = tab ? tab->GetBrowserWindowInterface() : nullptr;
    if (!tab || !window ||
        window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
        window->GetProfile()->IsOffTheRecord()) {
      return PROCEED;
    }
    const auto& data = OpenTabData::From(tab);
    if (tab->IsPinned() || data.parent() != nullptr) {
      return PROCEED;
    }
    const GURL& current_url = contents->GetLastCommittedURL();
    if (current_url == url) {
      return PROCEED;
    }
    auto* spaces = WindowSpaces::MaybeFrom(window);
    if (!spaces) {
      return PROCEED;
    }
    const std::string target = space_routing::MatchRoute(
        window->GetProfile(), url.spec(), /*from_external=*/false);
    if (!spaces->Find(target) || target == data.space()) {
      return PROCEED;
    }

    const bool is_initial_document =
        !contents->GetController().CanGoBack() &&
        (current_url.is_empty() || current_url.IsAboutBlank());
    if (is_initial_document) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&MoveInitialRoutedTab, window->GetWeakPtr(),
                         tab->GetWeakPtr(), target, tab->IsActivated()));
      return PROCEED;
    }

    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&OpenRoutedInPlaceTab, window->GetWeakPtr(),
                                  url, target));
    return CANCEL_AND_IGNORE;
  }
};

}  // namespace

void InitializeSiteFeatures(BrowserWindowInterface* window) {
  if (!window || window->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }
  if (!WindowSiteFeatures::Get(window->GetUnownedUserDataHost())) {
    static auto* registry = new std::map<BrowserWindowInterface*,
                                         std::unique_ptr<WindowSiteFeatures>>();
    static auto* close_subs =
        new std::map<BrowserWindowInterface*, base::CallbackListSubscription>();
    registry->emplace(window, std::make_unique<WindowSiteFeatures>(window));
    close_subs->emplace(
        window,
        window->RegisterBrowserDidClose(base::BindRepeating(
            [](BrowserWindowInterface* closing) {
              registry->erase(closing);
              close_subs->erase(closing);
            })));
  }
}

void MaybeAddSpaceRoutingThrottle(
    content::NavigationThrottleRegistry& registry) {
  auto& handle = registry.GetNavigationHandle();
  if (!handle.IsInPrimaryMainFrame() || handle.IsSameDocument()) {
    return;
  }
  registry.AddThrottle(std::make_unique<SpaceRoutingThrottle>(registry));
}

}  // namespace open_desktop
