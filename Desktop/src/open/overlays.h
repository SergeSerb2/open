#ifndef OPEN_OVERLAYS_H_
#define OPEN_OVERLAYS_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/values.h"
#include "build/build_config.h"
#include "ui/gfx/geometry/rect_f.h"

#if BUILDFLAG(IS_MAC) && defined(__OBJC__)
@class NSEvent;
#endif
class BrowserView;
class BrowserWindowInterface;
namespace views {
class NativeWidget;
class View;
class WebView;
class Widget;
}  // namespace views
namespace content {
class WebContents;
}
namespace tabs {
class TabInterface;
}
namespace input {
struct NativeWebKeyboardEvent;
}

namespace open_desktop {
inline constexpr int kLittleCloseId = 819534;
class PageSurface;
class WindowDrag;
struct LoadingIndicatorState {
  bool visible = false;
  bool long_load = false;
};
PageSurface* GetPageSurface(BrowserView* view);
LoadingIndicatorState GetLoadingIndicatorState(BrowserView* view);
WindowDrag* GetWindowDrag(BrowserView* view);

struct FrameMode {
  bool right;
  bool horizontal;
  bool little;
  bool welcome;
  bool urlbar_only;
  int library_width = 0;
  // The start page has the whole page area. It is no card and has no gap.
  bool start_page = false;
  bool rail = false;
  // False in windows without our sidebar, such as web apps and popups.
  bool has_sidebar = false;
#if BUILDFLAG(IS_MAC)
  bool little_back = false;
  int little_actions = 0;
#endif
};
FrameMode GetFrameMode(views::View* view);
// A Mac browser fullscreen window keeps its sidebar. Content fullscreen
// never participates in sidebar layout or edge tracking.
bool UsesSidebarLayout(BrowserView* view);
#if BUILDFLAG(IS_MAC)
views::NativeWidget* CreateMacDialogWidget(views::Widget* widget);
int DialogTitlebarHeight(views::Widget* widget);
// In BrowserView coordinates. HTNOWHERE leaves the decision to Chromium.
int SurfaceHitTest(BrowserView* view, const gfx::Point& point);
int CaptionWidth(BrowserView* view);
int FullscreenTopInset(views::View* view);
base::ListValue WindowButtonFrames(views::Widget* widget);
#endif
class Panels;
Panels* GetPanels(BrowserWindowInterface* window);
enum class PopoverOwner {
  kAppMenu,
  kSiteControl,
  kProtectedMedia,
  kSpaceColor,
  kExtensionPopup,
};
void PinPopover(BrowserView* view, PopoverOwner owner, bool pinned);
int SidebarExtensionRowHeight(views::View* view);
void InvalidateSidebarHeader(BrowserView* view);
views::View* GetSiteButtonAnchorView(BrowserView* view);
class FloatingView;
void ShowSiteOverlay(BrowserView* view, std::unique_ptr<FloatingView> overlay);
void InstallOverlays(BrowserView* view);
void LayoutOverlays(BrowserView* view);
void OverlayTabChanged(BrowserView* view, content::WebContents* contents);
void FloatingSelection(BrowserWindowInterface* window);
bool IsCompact(views::View* view);
// Where layout puts the sidebar and its header. SidebarReveal owns the value.
struct SidebarPlacement {
  // The floating card of Compact Mode, not the docked strip.
  bool card = false;
  // The sidebar covers the page, or is hidden. The page keeps its full width.
  bool over_page = false;
  bool operator==(const SidebarPlacement&) const = default;
};
SidebarPlacement GetSidebarPlacement(views::View* view);
bool FloatingEdit(BrowserWindowInterface* window);
// Opens the address bar where the line of the start page is.
bool OpenBarFromStart(BrowserWindowInterface* window);
class Urlbar;
Urlbar* FloatingUrlbar(BrowserView* view);
views::WebView* FloatingToasts(BrowserView* view);
views::WebView* FloatingSpaceColorPicker(BrowserView* view);
bool OpenSpaceColorPicker(BrowserView* view,
                          std::string space_id = {},
                          std::optional<gfx::Point> anchor = std::nullopt);
bool IsFloatingUrlbarOpen(BrowserWindowInterface* window);
void ShowToast(BrowserView* view,
               std::string id,
               std::string message,
               std::string keys);
// Opens the tab's native menu at a point in `view`.
bool OpenTabContextMenu(BrowserView* view,
                        const std::string& tab_id,
                        int x,
                        int y);
// The open context menu's items, or no value when none is open.
std::optional<base::ListValue> ReadMenu(BrowserView* view);
// Runs an enabled item of the open menu and closes it.
bool ChooseMenuItem(BrowserView* view, const std::string& id);
void CloseTabContextMenu(BrowserView* view);
views::WebView* VisibleSidebar(BrowserView* view);
bool BeginTabEdit(BrowserView* view, tabs::TabInterface* tab, bool new_folder);
bool ImplementsAction(std::string_view id);
bool RunAction(BrowserWindowInterface* window, std::string_view id);
void ReadOverlays(BrowserView* view, base::DictValue& state);
// The sidebar offsets applied since the last call, one entry per frame.
base::ListValue TakeRevealFrames(BrowserView* view);
void AfterShortcut(BrowserView* view, base::OnceCallback<void(bool)> done);

#if BUILDFLAG(IS_MAC)
#ifdef __OBJC__
bool HandleOverlayEvent(NSEvent* event);
#endif
void RaiseNativeView(content::WebContents* contents);
// Runs when a menu other than the menu bar opens or closes in this app.
base::ScopedClosureRunner ObserveMenuTracking(
    base::RepeatingCallback<void(bool)> callback);
// Keeps the native views of `front` above their siblings, last on top.
void OrderNativeViews(const std::vector<content::WebContents*>& front);
// True while the focused text field shows uncommitted input method text.
bool HasMarkedText(views::Widget* widget);
#endif
bool OverlayKey(BrowserView* view, const input::NativeWebKeyboardEvent& key);
void OverlayPointer(BrowserView* view, gfx::Point point, bool pressed);

}  // namespace open_desktop
#endif
