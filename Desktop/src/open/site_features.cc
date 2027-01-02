// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// In-place Space Routing navigation throttle adapted from Zen Browser:
//   src/zen/space-routing/ZenSpaceRoutingNavigation.sys.mjs (commit a9b6d24f)

#include "open/agents/agents.h"
#include "open/site_features.h"

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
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
#include "open/translate/controller.h"
#include "open/translate/engine_host.h"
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
                                base::Unretained(this)))),
        window_(tab->GetBrowserWindowInterface()) {}
  ~BoostsTabObserver() override = default;

  const std::optional<std::string>& closing_item() const {
    return closing_item_;
  }

 private:
  void OnWillDiscard(tabs::TabInterface*,
                     content::WebContents*,
                     content::WebContents* replacement) {
    Observe(replacement);
    if (replacement) {
      open_desktop::translate::TranslateController::CreateForWebContents(
          replacement);
    }
  }

  void OnWillDetach(tabs::TabInterface* tab,
                    tabs::TabInterface::DetachReason reason) {
    // TabFeatures destroys OpenTabData before the strip's removal event.
    if (reason == tabs::TabInterface::DetachReason::kDelete)
      closing_item_ = OpenTabData::From(tab).live_folder_item_id();
  }

  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!handle->HasCommitted())
      return;
    if (!handle->IsInPrimaryMainFrame()) {
      if (!handle->IsSameDocument() &&
          handle->GetRenderFrameHost()->GetMainFrame() ==
              web_contents()->GetPrimaryMainFrame()) {
        boosts::ApplyToSubframe(handle->GetRenderFrameHost());
      }
      return;
    }
    if (handle->IsSameDocument())
      return;
    CloseActivePanel();
    boosts::ApplyToWebContents(web_contents());
  }

  void PrimaryMainFrameRenderProcessGone(base::TerminationStatus) override {
    CloseActivePanel();
  }

  void CloseActivePanel() {
    if (window_->GetTabStripModel()->GetActiveWebContents() == web_contents()) {
      if (auto* site = site_control::SiteControlController::From(window_))
        site->Close();
    }
  }

  std::optional<std::string> closing_item_;
  base::CallbackListSubscription discarded_;
  base::CallbackListSubscription detaching_;
  raw_ptr<BrowserWindowInterface> window_;
};

class WindowSiteFeatures : public TabStripModelObserver,
                           public base::SupportsUserData::Data {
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
    live_folders::Initialize(window->GetProfile());
    theme_changed_ = WindowSpaces::From(window).Observe(base::BindRepeating(
        &WindowSiteFeatures::OnSpaceChanged, base::Unretained(this)));
    OnSpaceChanged();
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
  void OnBoostsEnabledChanged() {
    for (auto* tab : *window_->GetTabStripModel())
      boosts::ApplyToWebContents(tab->GetContents());
  }

  void OnSpaceChanged() {
    auto& spaces = WindowSpaces::From(window_);
    const auto* active = spaces.Find(spaces.active());
    if (!active || active_theme_ == active->theme_json)
      return;
    active_theme_ = active->theme_json;
    for (auto* tab : *window_->GetTabStripModel())
      boosts::ApplyAutoTheme(tab->GetContents());
  }

  void OnSeparateEssentialsChanged() {
    const bool separate =
        window_->GetProfile()->GetPrefs()->GetBoolean(kSeparateEssentialsPref);
    if (separate) {
      // Each container gets its own Essentials. A split cannot be in two.
      auto* strip = window_->GetTabStripModel();
      std::set<split_tabs::SplitTabId> mixed;
      for (auto* tab : *strip) {
        const auto& data = OpenTabData::From(tab);
        if (data.kind() == TabKind::kEssential && tab->IsSplit() &&
            data.container() !=
                OpenTabData::From(SplitPanes(tab).front()).container()) {
          mixed.insert(*tab->GetSplit());
        }
      }
      for (const auto& split : mixed)
        Unsplit(strip, split);
    }
    WindowSpaces::From(window_).SetSeparateEssentials(separate);
  }

  void AttachBoostObserver(tabs::TabInterface* tab) {
    if (!tab || boost_observers_.contains(tab)) {
      return;
    }
    if (auto* contents = tab->GetContents()) {
      open_desktop::translate::TranslateController::CreateForWebContents(
          contents);
    }
    boost_observers_.emplace(tab, std::make_unique<BoostsTabObserver>(tab));
  }

  void OnTabStripModelChanged(
      TabStripModel* strip,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (selection.active_tab_changed() ||
        change.type() == TabStripModelChange::kReplaced)
      site_control_.Close();
    if (change.type() == TabStripModelChange::kInserted) {
      for (const auto& item : change.GetInsert()->contents) {
        AttachBoostObserver(item.tab);
      }
    } else if (change.type() == TabStripModelChange::kReplaced) {
      auto* tab = change.GetReplace()->tab.get();
      boost_observers_.erase(tab);
      AttachBoostObserver(tab);
      boosts::ApplyToWebContents(tab->GetContents());
    } else if (change.type() == TabStripModelChange::kRemoved) {
      for (const auto& item : change.GetRemove()->contents) {
        // WillDetach can run before Chromium sets ClosedByUserGesture.
        auto observer = boost_observers_.extract(item.tab);
        if (observer.empty())
          continue;
        const auto& id = observer.mapped()->closing_item();
        if (id &&
            item.tab_detach_reason ==
                tabs::TabInterface::DetachReason::kDelete &&
            item.contents->GetClosedByUserGesture() && !strip->closing_all() &&
            !WindowSpaces::From(window_).closing() &&
            !browser_shutdown::IsTryingToQuit()) {
          live_folders::RecordDismissal(window_->GetProfile(), *id);
        }
      }
    }
  }

  raw_ptr<BrowserWindowInterface> window_;
  media_controls::MediaControlsController media_controls_;
  site_control::SiteControlController site_control_;
  std::string active_theme_;
  base::CallbackListSubscription theme_changed_;
  PrefChangeRegistrar pref_registrar_;
  std::map<tabs::TabInterface*, std::unique_ptr<BoostsTabObserver>>
      boost_observers_;
  ui::ScopedUnownedUserData<WindowSiteFeatures> registration_;
};

DEFINE_USER_DATA(WindowSiteFeatures);

void OpenRoutedTab(base::WeakPtr<BrowserWindowInterface> window,
                   base::WeakPtr<tabs::TabInterface> source,
                   GURL url,
                   space_routing::ResolvedRoute route,
                   bool initial,
                   bool foreground) {
  if (!window || !source || source->GetBrowserWindowInterface() != window.get())
    return;
  auto& spaces = WindowSpaces::From(window.get());
  if (spaces.closing())
    return;
  const auto& data = OpenTabData::From(source.get());
  const std::string container =
      route.use_route_container ? route.target_container : data.container();
  bool opened = false;
  if (route.open_in_little_window) {
    opened = space_routing::OpenInLittleWindow(window->GetProfile(), url,
                                               container) != nullptr;
  } else {
    auto* to = spaces.Find(route.target_space);
    if (!to)
      return;
    NavigateParams params(window.get(), url, ui::PAGE_TRANSITION_LINK);
    params.disposition =
        foreground && source->IsActivated()
            ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
            : ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
    params.open_container = container;
    // Once routed, the entire redirect chain belongs to the chosen Space.
    params.open_skip_space_routing = true;
    auto insertion = spaces.SetInsertionSpace(route.target_space);
    Navigate(&params);
    opened = params.navigated_or_inserted_contents != nullptr;
  }
  if (initial && opened && source && window &&
      source->GetBrowserWindowInterface() == window.get() &&
      source->GetContents()->GetController().IsInitialNavigation()) {
    window->GetTabStripModel()->CloseTab(source->GetHandle(), CLOSE_NONE);
  }
}

class SpaceRoutingThrottle : public content::NavigationThrottle {
 public:
  explicit SpaceRoutingThrottle(content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}
  ~SpaceRoutingThrottle() override = default;

  ThrottleCheckResult WillStartRequest() override {
    if (IsLockTab())
      return CANCEL_AND_IGNORE;
    // A server can turn POST into GET on redirect. Keep the original
    // submission and its entire redirect chain in the source tab.
    skip_chain_ = navigation_handle()->GetRequestMethod() != "GET";
    return CheckRoute();
  }
  ThrottleCheckResult WillRedirectRequest() override { return CheckRoute(); }
  ThrottleCheckResult WillCommitWithoutUrlLoader() override {
    return IsLockTab() ? CANCEL_AND_IGNORE : PROCEED;
  }
  const char* GetNameForLogging() override { return "OpenSpaceRoutingThrottle"; }

 private:
  // The transient selection must stay empty even for navigations initiated
  // by browser commands, bookmark clicks and renderer-less internal URLs.
  bool IsLockTab() {
    auto* tab = tabs::TabInterface::MaybeGetFromContents(
        navigation_handle()->GetWebContents());
    return tab && OpenTabData::From(tab).lock_tab();
  }

  bool skip_chain_ = false;

  ThrottleCheckResult CheckRoute() {
    auto* handle = navigation_handle();
    auto* ui =
        static_cast<ChromeNavigationUIData*>(handle->GetNavigationUIData());
    if (skip_chain_ || (ui && ui->open_skip_space_routing) ||
        handle->IsPost() || handle->GetRequestMethod() != "GET" ||
        !handle->IsInPrimaryMainFrame() || handle->IsSameDocument() ||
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
    if (current_url == url || agents::Controls(contents)) {
      return PROCEED;
    }
    auto* spaces = WindowSpaces::MaybeFrom(window);
    if (!spaces) {
      return PROCEED;
    }
    auto route = space_routing::ResolveNewTabRoute(
        window, url, data.container(), /*from_external=*/false, data.space());
    if (!route) {
      return PROCEED;
    }
    if (!route->open_in_little_window && route->target_space == data.space() &&
        (!route->use_route_container ||
         route->target_container == data.container())) {
      return PROCEED;
    }

    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&OpenRoutedTab, window->GetWeakPtr(), tab->GetWeakPtr(),
                       url, std::move(*route),
                       contents->GetController().IsInitialNavigation(),
                       tab->IsActivated()));
    return CANCEL_AND_IGNORE;
  }
};

// Without its container, a tab would load with the cookies of the default one.
class MissingContainerThrottle : public content::NavigationThrottle {
 public:
  explicit MissingContainerThrottle(
      content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}

  ThrottleCheckResult WillStartRequest() override { return Check(); }
  ThrottleCheckResult WillCommitWithoutUrlLoader() override { return Check(); }
  const char* GetNameForLogging() override {
    return "OpenMissingContainerThrottle";
  }

 private:
  ThrottleCheckResult Check() {
    auto* tab = tabs::TabInterface::MaybeGetFromContents(
        navigation_handle()->GetWebContents());
    if (!tab || !OpenTabData::From(tab).MissingContainer(tab))
      return PROCEED;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<tabs::TabInterface> weak) {
                         if (weak && OpenTabData::From(weak.get())
                                         .MissingContainer(weak.get()))
                           HoldMissingContainer(weak.get());
                       },
                       tab->GetWeakPtr()));
    return CANCEL_AND_IGNORE;
  }
};

}  // namespace

void InitializeSiteFeatures(BrowserWindowInterface* window) {
  if (!window || window->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }
  if (!WindowSiteFeatures::Get(window->GetUnownedUserDataHost())) {
    auto& spaces = WindowSpaces::From(window);
    spaces.site_features = std::make_unique<WindowSiteFeatures>(window);
    spaces.site_features_close = window->RegisterBrowserDidClose(
        base::BindRepeating([](BrowserWindowInterface* closing) {
          WindowSpaces::From(closing).site_features.reset();
        }));
  }
}

void MaybeAddSpaceRoutingThrottle(
    content::NavigationThrottleRegistry& registry) {
  open_desktop::translate::TranslateEngineHost::MaybeAddNavigationThrottle(
      registry);
  auto& handle = registry.GetNavigationHandle();
  if (!handle.IsInPrimaryMainFrame() || handle.IsSameDocument()) {
    return;
  }
  auto* contents = handle.GetWebContents();
  auto* tab = tabs::TabInterface::MaybeGetFromContents(contents);
  if (tab && OpenTabData::From(tab).MissingContainer(tab)) {
    registry.AddThrottle(std::make_unique<MissingContainerThrottle>(registry));
  }
  Profile* profile = Profile::FromBrowserContext(contents->GetBrowserContext());
  const bool is_lock_tab = tab && OpenTabData::From(tab).lock_tab();
  const bool may_route =
      profile && !profile->IsOffTheRecord() &&
      space_routing::HasRules(profile) &&
      (!tab ||
       (!tab->IsPinned() && OpenTabData::From(tab).parent() == nullptr));
  if (is_lock_tab || may_route) {
    registry.AddThrottle(std::make_unique<SpaceRoutingThrottle>(registry));
  }
}

}  // namespace open_desktop
