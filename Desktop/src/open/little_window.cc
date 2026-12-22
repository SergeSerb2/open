#include "open/little_window.h"

#include <algorithm>
#include <optional>

#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/common/webui_url_constants.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "open/overlays.h"
#include "open/panels.h"
#include "open/tab_actions.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/display/screen.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

namespace open_desktop {
using Window = BrowserWindowInterface;

Window* RegularWindow(Profile* profile) {
  for (auto* candidate : GetAllBrowserWindowInterfaces()) {
    if (candidate->GetProfile() == profile &&
        candidate->GetType() == Window::TYPE_NORMAL &&
        WindowSpaces::From(candidate).synced() &&
        !WindowSpaces::From(candidate).closing())
      return candidate;
  }
  return nullptr;
}

namespace {
constexpr gfx::Size kFieldSize(490, 66);
constexpr gfx::Size kSmallestPage(360, 240);
constexpr int kScreenInset = 20;
constexpr auto kFade = base::Milliseconds(120);

// The window has its final size and page before the first frame. Only its
// opacity moves, so this also suits reduced motion.
class WindowFade : public views::AnimationDelegateViews,
                   public views::WidgetObserver {
 public:
  explicit WindowFade(views::View* view)
      : views::AnimationDelegateViews(view),
        widget_(view->GetWidget()),
        animation_(kFade, gfx::LinearAnimation::kDefaultFrameRate, this) {
    observation_.Observe(widget_);
    widget_->SetOpacity(0.f);
    animation_.Start();
  }

 private:
  void AnimationProgressed(const gfx::Animation* animation) override {
    widget_->SetOpacity(gfx::Tween::CalculateValue(
        gfx::Tween::EASE_OUT, animation->GetCurrentValue()));
  }
  void AnimationEnded(const gfx::Animation*) override {
    if (!widget_)
      return;
    widget_->SetOpacity(1.f);
    Finish();
  }
  void OnWidgetDestroying(views::Widget*) override { Finish(); }
  void Finish() {
    observation_.Reset();
    widget_ = nullptr;
    animation_.Stop();
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE, this);
  }

  raw_ptr<views::Widget> widget_;
  gfx::LinearAnimation animation_;
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
};

void Place(Window* window, const gfx::Rect& bounds) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  view->GetWidget()->OnSizeConstraintsChanged();
  view->InvalidateLayout();
  view->GetWidget()->SetBounds(bounds);
  view->GetWidget()->LayoutRootViewIfNecessary();
}

// The top right corner of the screen with the pointer.
void PlaceField(Window* window) {
  auto* screen = display::Screen::Get();
  auto area = screen->GetDisplayNearestPoint(screen->GetCursorScreenPoint())
                  .work_area();
  area.Inset(kScreenInset);
  Place(window, gfx::Rect(area.right() - kFieldSize.width(), area.y(),
                          kFieldSize.width(), kFieldSize.height()));
}

// Around the pointer, or from the top right corner of the field it replaces.
void PlacePage(Window* window, std::optional<gfx::Rect> field = {}) {
  auto* screen = display::Screen::Get();
  const auto pointer = screen->GetCursorScreenPoint();
  auto* prefs = window->GetProfile()->GetPrefs();
  gfx::Size size(prefs->GetInteger("open.little.width"),
                 prefs->GetInteger("open.little.height"));
  size.SetToMax(kSmallestPage);
  gfx::Rect bounds =
      field ? gfx::Rect(gfx::Point(field->right() - size.width(), field->y()),
                        size)
            : gfx::Rect(gfx::Point(pointer.x() - size.width() / 2,
                                   pointer.y() - size.height() / 2),
                        size);
  auto area = screen
                  ->GetDisplayNearestPoint(field ? field->CenterPoint()
                                                 : pointer)
                  .work_area();
  area.Inset(kScreenInset);
  bounds.AdjustToFit(area);
  Place(window, bounds);
}

// The tab that shows `url` with the same data, in a Little window if there is
// one. Locked Spaces do not tell what they hold.
tabs::TabInterface* FindOpenPage(Profile* profile,
                                 const GURL& url,
                                 const std::string& container) {
  for (const bool little : {true, false}) {
    for (auto* window : GetAllBrowserWindowInterfaces()) {
      if (window->GetProfile() != profile ||
          window->GetType() != Window::TYPE_NORMAL)
        continue;
      auto& spaces = WindowSpaces::From(window);
      if (spaces.little() != little || spaces.closing())
        continue;
      for (auto* tab : *window->GetTabStripModel()) {
        const auto& data = OpenTabData::From(tab);
        if (!data.dismissed() && !data.Locked(spaces) &&
            data.container() == container &&
            tab->GetContents()->GetVisibleURL() == url)
          return tab;
      }
    }
  }
  return nullptr;
}
}  // namespace

Window* OpenLittleWindow(Profile* profile,
                         const GURL& url,
                         const std::string& container) {
  if (auto* open = url.is_empty() ? nullptr
                                  : FindOpenPage(profile, url, container)) {
    auto* window = open->GetBrowserWindowInterface();
    ActivateInWindow(window, open);
    if (window->GetWindow()->IsMinimized())
      window->GetWindow()->Restore();
    window->GetWindow()->Activate();
    return window;
  }
  auto* window = OpenUnsyncedWindow(profile, /*little=*/true);
  if (!window)
    return nullptr;
  auto& spaces = WindowSpaces::From(window);
  spaces.Find(spaces.active())->container = container;
  auto* strip = window->GetTabStripModel();
  // The empty field must also start in the opener's storage partition.
  if (!url.is_empty() || !container.empty()) {
    auto* empty = strip->GetActiveTab();
    NavigateParams params(window, url.is_empty() ? GURL("about:blank") : url,
                          ui::PAGE_TRANSITION_TYPED);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.open_container = container;
    params.open_skip_space_routing = true;
    Navigate(&params);
    if (!params.navigated_or_inserted_contents) {
      window->GetWindow()->Close();
      return nullptr;
    }
    strip->CloseTab(empty->GetHandle(), CLOSE_NONE);
  }
  spaces.set_urlbar_only(url.is_empty());
  if (url.is_empty())
    PlaceField(window);
  else
    PlacePage(window);
  window->GetWindow()->Show();
  if (url.is_empty()) {
    auto* field = BrowserView::GetBrowserViewForBrowser(window)
                      ->GetLocationBarView()
                      ->GetOmniboxView();
    field->SetFocus(false);
    field->SetUserText(u"", true);
  } else {
    GetPanels(window)->Show("little");
  }
  return window;
}

void OpenLittleLinkInBrowser(Window* source, const GURL& url) {
  auto* profile = source->GetProfile();
  auto alive = source->GetWeakPtr();
  auto* target = RegularWindow(profile);
  if (!target)
    target = chrome::OpenEmptyWindow(profile, false);
  if (!target || !alive)
    return;
  NavigateParams params(target, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.open_container =
      OpenTabData::From(source->GetTabStripModel()->GetActiveTab()).container();
  Navigate(&params);
  target->GetWindow()->Activate();
}

void SwitchLittleContainer(Window* window, const std::string& container) {
  auto& spaces = WindowSpaces::From(window);
  auto* strip = window->GetTabStripModel();
  auto* tab = strip->GetActiveTab();
  if (!spaces.little() || !tab ||
      (!container.empty() && !HasContainer(window->GetProfile(), container)) ||
      OpenTabData::From(tab).container() == container)
    return;
  auto url = tab->GetContents()->GetVisibleURL();
  if (!url.SchemeIsHTTPOrHTTPS())
    return;
  NavigateParams params(window, url, ui::PAGE_TRANSITION_LINK);
  params.open_container = container;
  params.open_skip_space_routing = true;
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.tabstrip_index = strip->active_index();
  auto handle = tab->GetHandle();
  Navigate(&params);
  if (params.navigated_or_inserted_contents) {
    spaces.Find(spaces.active())->container = container;
    strip->CloseTab(handle, CLOSE_NONE);
  }
}

void SwitchLittleProfile(Window* source, const base::FilePath& path) {
  auto* tab = source->GetTabStripModel()->GetActiveTab();
  if (!WindowSpaces::From(source).little() || !tab ||
      source->GetProfile()->GetPath() == path)
    return;
  const GURL url = tab->GetContents()->GetVisibleURL();
  if (!url.SchemeIsHTTPOrHTTPS())
    return;
  g_browser_process->profile_manager()->LoadProfileByPath(
      path, /*incognito=*/false,
      base::BindOnce(
          [](base::WeakPtr<Window> source, const GURL& url, Profile* profile) {
            auto* window =
                profile ? OpenLittleWindow(profile, url, {}) : nullptr;
            if (!window || !source)
              return;
            if (WindowSpaces::From(window).little()) {
              Place(window, BrowserView::GetBrowserViewForBrowser(source.get())
                                ->GetWidget()
                                ->GetWindowBoundsInScreen());
            }
            CancelLittleCaller(source.get());
            source->GetWindow()->Close();
          },
          source->GetWeakPtr(), url));
}

void ExpandLittleWindow(Window* source) {
  auto* view = BrowserView::GetBrowserViewForBrowser(source);
  const auto field = view->GetWidget()->GetWindowBoundsInScreen();
  auto* target = source;
#if BUILDFLAG(IS_LINUX)
  target = OpenUnsyncedWindow(source->GetProfile(), true);
  if (!target)
    return;
  auto* from = source->GetTabStripModel();
  auto* to = target->GetTabStripModel();
  auto* tab = from->GetActiveTab();
  auto& spaces = WindowSpaces::From(target);
  auto* space = spaces.Find(spaces.active());
  space->container = OpenTabData::From(tab).container();
  // UnloadController skips close requests during tab transfer.
  // Release the guard before closing the old GTK window.
  {
    auto transfer = WindowSpaces::From(source).BeginTransfer();
    chrome::NewTab(source, NewTabTypes::kNoUserAction);
    auto blank = to->GetActiveTab()->GetHandle();
    auto detached = from->DetachTabForInsertion(tab->GetHandle());
    OpenTabData::From(tab).SetDetachedSpace(*space);
    to->InsertDetachedTabAt(0, std::move(detached), AddTabTypes::ADD_ACTIVE);
    to->CloseTab(blank, CLOSE_NONE);
  }
#endif
  WindowSpaces::From(target).set_urlbar_only(false);
  PlacePage(target, field);
  GetPanels(target)->Show("little");
#if BUILDFLAG(IS_LINUX)
  target->GetWindow()->Show();
  source->GetWindow()->Close();
#endif
  // Deletes itself.
  new WindowFade(BrowserView::GetBrowserViewForBrowser(target));
}

Adoption AdoptLittleTabs(Window* source, const std::string& space) {
  Adoption result{};
  auto& state = WindowSpaces::From(source);
  if (!state.little() || state.urlbar_only())
    return result;
  auto* profile = source->GetProfile();
  auto alive = source->GetWeakPtr();
  auto* destination = RegularWindow(profile);
  if (!destination)
    destination = chrome::OpenEmptyWindow(profile, false);
  if (!destination || !alive)
    return result;
  auto& spaces = WindowSpaces::From(destination);
  auto* target = spaces.Find(space);
  // A Space can disappear while the picker is open.
  if (!target)
    target = spaces.Find(spaces.active());
  auto* from = source->GetTabStripModel();
  auto* to = destination->GetTabStripModel();
  Panes tabs;
  for (auto* tab : *from) {
    const auto& url = tab->GetContents()->GetVisibleURL();
    if (!OpenTabData::From(tab).parent() && !url.is_empty() &&
        url != chrome::kChromeUINewTabURL &&
        url != chrome::kChromeUINewTabPageURL && !url.IsAboutBlank())
      tabs.push_back(tab);
  }
  if (tabs.empty())
    return result;
  result.window = destination->GetSessionID().id();
  result.space = target->id;
  auto* selected = from->GetActiveTab();
  // Keep the source alive through the last detach, including any tab-strip
  // notifications. Transfer TabModels, retaining navigation and renderer state.
  {
    auto transfer = state.BeginTransfer();
    chrome::NewTab(source, NewTabTypes::kNoUserAction);
    for (auto* tab : tabs) {
      result.tabs.push_back(OpenTabData::Id(tab));
      auto detached = from->DetachTabForInsertion(tab->GetHandle());
      OpenTabData::From(tab).SetDetachedSpace(*target);
      to->InsertDetachedTabAt(to->count(), std::move(detached),
                              AddTabTypes::ADD_NONE);
      // The session leaves a small window out, so it has no page of this tab.
      // Without one, the next start drops the tab.
      if (auto* service =
              SessionServiceFactory::GetForProfileIfExisting(profile))
        service->TabRestored(tab->GetContents(), tab->IsPinned());
    }
  }
  ActivateInWindow(destination, std::ranges::contains(tabs, selected)
                                    ? selected
                                    : tabs.front());
  CancelLittleCaller(source);
  destination->GetWindow()->Activate();
  source->GetWindow()->Close();
  return result;
}
}  // namespace open_desktop
