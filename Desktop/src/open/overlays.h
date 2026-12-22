#ifndef OPEN_OVERLAYS_H_
#define OPEN_OVERLAYS_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/values.h"
#include "build/build_config.h"
#include "ui/gfx/geometry/rect_f.h"

#if BUILDFLAG(IS_MAC) && defined(__OBJC__)
@class NSEvent;
#endif
class BrowserView;
class BrowserWindowInterface;
namespace views {
class View;
class WebView;
class Widget;
}  // namespace views
namespace content {
class WebContents;
}
namespace input {
struct NativeWebKeyboardEvent;
}

namespace open_desktop {
class PageSurface;
class WindowDrag;
PageSurface* GetPageSurface(BrowserView* view);
WindowDrag* GetWindowDrag(BrowserView* view);

struct FrameMode {
  bool right;
  bool horizontal;
  bool little;
  bool welcome;
  bool urlbar_only;
  int library_width = 0;
};
FrameMode GetFrameMode(views::View* view);
class Panels;
Panels* GetPanels(BrowserWindowInterface* window);
enum class PopoverOwner { kAppMenu, kSiteControl };
void PinPopover(BrowserView* view, PopoverOwner owner, bool pinned);
class FloatingView;
void ShowSiteOverlay(BrowserView* view, std::unique_ptr<FloatingView> overlay);
void InstallOverlays(BrowserView* view);
void LayoutOverlays(BrowserView* view);
void OverlayTabChanged(BrowserView* view, content::WebContents* contents);
void FloatingSelection(BrowserWindowInterface* window);
bool IsCompact(views::View* view);
bool IsCompactDrawerShown(views::View* view);
bool ShowCompactToolbar(views::View* view);
bool FloatingEdit(BrowserWindowInterface* window);
class Urlbar;
Urlbar* FloatingUrlbar(BrowserView* view);
views::WebView* FloatingToasts(BrowserView* view);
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
enum class ToolbarHold { kExtensionsMenu, kExtensionPopup };
void HoldToolbar(BrowserWindowInterface* window, ToolbarHold hold, bool show);
views::WebView* VisibleSidebar(BrowserView* view);
bool ImplementsAction(std::string_view id);
bool RunAction(BrowserWindowInterface* window, std::string_view id);
void ReadOverlays(BrowserView* view, base::DictValue& state);
void AfterShortcut(BrowserView* view, base::OnceCallback<void(bool)> done);

#if BUILDFLAG(IS_MAC)
#ifdef __OBJC__
bool HandleOverlayEvent(NSEvent* event);
#endif
void SetNativeRects(content::WebContents* contents,
                    const std::vector<gfx::RectF>& rects);
void RaiseNativeView(content::WebContents* contents);
// Keeps the native views of `front` above their siblings, last on top.
void OrderNativeViews(const std::vector<content::WebContents*>& front);
// True while the focused text field shows uncommitted input method text.
bool HasMarkedText(views::Widget* widget);
#endif
bool OverlayKey(BrowserView* view, const input::NativeWebKeyboardEvent& key);
void OverlayPointer(BrowserView* view, gfx::Point point, bool pressed);

}  // namespace open_desktop
#endif
