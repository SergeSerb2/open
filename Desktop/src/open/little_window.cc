#include "open/little_window.h"

#include <algorithm>

#include "chrome/browser/profiles/profile.h"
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
#include "ui/views/widget/widget.h"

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
void SizeWindow(Window* window, bool compact) {
  auto* screen = display::Screen::Get();
  auto center = screen->GetCursorScreenPoint();
  auto area = screen->GetDisplayNearestPoint(center).work_area();
  auto* prefs = window->GetProfile()->GetPrefs();
  gfx::Size size = compact ? gfx::Size(680, 66)
                           : gfx::Size(prefs->GetInteger("open.little.width"),
                                       prefs->GetInteger("open.little.height"));
  if (!compact)
    size.SetToMax(gfx::Size(400, 300));
  gfx::Rect bounds(center.x() - size.width() / 2,
                   center.y() - (compact ? 160 : size.height() / 2),
                   size.width(), size.height());
  bounds.AdjustToFit(area);
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  view->InvalidateLayout();
  view->GetWidget()->SetBounds(bounds);
  view->GetWidget()->LayoutRootViewIfNecessary();
}
}  // namespace

Window* OpenLittleWindow(Profile* profile,
                         const GURL& url,
                         const std::string& container) {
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
    Navigate(&params);
    if (!params.navigated_or_inserted_contents) {
      window->GetWindow()->Close();
      return nullptr;
    }
    strip->CloseTab(empty->GetHandle(), CLOSE_NONE);
  }
  spaces.set_urlbar_only(url.is_empty());
  SizeWindow(window, url.is_empty());
  if (url.is_empty()) {
    auto* field = BrowserView::GetBrowserViewForBrowser(window)
                      ->GetLocationBarView()
                      ->GetOmniboxView();
    field->SetFocus(false);
    field->SetUserText(u"", false);
  } else {
    GetPanels(window)->Show("little");
  }
  return window;
}

void ExpandLittleWindow(Window* window) {
  auto& spaces = WindowSpaces::From(window);
  if (!spaces.urlbar_only())
    return;
  spaces.set_urlbar_only(false);
  SizeWindow(window, false);
  GetPanels(window)->Show("little");
}

Adoption AdoptLittleTabs(Window* source, const std::string& space) {
  Adoption result{};
  auto& state = WindowSpaces::From(source);
  if (!state.little() || state.urlbar_only())
    return result;
  auto* profile = source->GetProfile();
  auto* destination = RegularWindow(profile);
  if (!destination && space.empty())
    destination = chrome::OpenEmptyWindow(profile, false);
  if (!destination)
    return result;
  auto& spaces = WindowSpaces::From(destination);
  auto* target = spaces.Find(space.empty() ? spaces.active() : space);
  if (!target)
    return result;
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
    }
  }
  ActivateInWindow(destination, std::ranges::contains(tabs, selected)
                                    ? selected
                                    : tabs.front());
  destination->GetWindow()->Activate();
  source->GetWindow()->Close();
  return result;
}
}  // namespace open_desktop
