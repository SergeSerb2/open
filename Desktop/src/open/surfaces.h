#ifndef OPEN_SURFACES_H_
#define OPEN_SURFACES_H_

#include <memory>

namespace content {
class WebContents;
}
namespace gfx {
class Rect;
}
namespace tabs {
class TabInterface;
}
class BrowserWindowInterface;
namespace content {
class WebContents;
}
namespace views {
class View;
class WebView;
}

namespace open_desktop {

inline constexpr int kSidebarViewId = 819501;
// Linux single-toolbar layout in DIPs. The WebUI starts below both rows.
inline constexpr int kAddressToolbarHeight = 37;
inline constexpr int kSidebarHeaderHeight = 41 + kAddressToolbarHeight;

// Call before the first load. The renderer's base colour only applies once it
// draws; until then Aura fills the surface with an opaque white fallback.
void SetTransparentBackground(content::WebContents* contents);
// The one rule for every surface above the page: nothing of it is drawn before
// its renderer has a frame with the surface's own content. A document paints
// before its scripts run, and that first paint can fill the whole window.
void ConcealSurface(views::View* surface);
// Draws a concealed surface from the frame with its current content on.
void RevealSurface(views::WebView* surface);
std::unique_ptr<views::View> CreateSidebar(BrowserWindowInterface* window);
void SetSidebarHovered(views::View* region, bool hovered);
// Tells the page that nobody can see it, so it stops its own animations. The
// page stays visible to Chromium and keeps its last frame for the next reveal.
void SetSidebarPresentation(views::View* region, bool card, bool concealed);
inline constexpr int kSyncPreviewId = 819520;
void InstallSyncPreview(BrowserWindowInterface* window, views::View* contents);
inline constexpr int kGlanceFrameId = 819521;
inline constexpr int kGlanceViewId = 819502;
void ShowGlance(BrowserWindowInterface* window,
                views::View* contents,
                views::View* foreground);
gfx::Rect PaneBounds(tabs::TabInterface* tab,
                     int index,
                     int count,
                     int width,
                     int height);
bool GlanceParentInteractive(views::View* contents);
// Before `next` shows. The overlay stays for another Peek of the same source.
void HideGlance(views::View* contents, content::WebContents* next = nullptr);

}  // namespace open_desktop

#endif  // OPEN_SURFACES_H_
