#ifndef OPEN_SURFACES_H_
#define OPEN_SURFACES_H_

#include <memory>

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
}

namespace open_desktop {

inline constexpr int kSidebarViewId = 819501;
// Linux single-toolbar layout in DIPs. The WebUI starts below both rows.
inline constexpr int kAddressToolbarHeight = 37;
inline constexpr int kSidebarHeaderHeight = 41 + kAddressToolbarHeight;

// Call before the first load. The renderer's base colour only applies once it
// draws; until then Aura fills the surface with an opaque white fallback.
void SetTransparentBackground(content::WebContents* contents);
std::unique_ptr<views::View> CreateSidebar(BrowserWindowInterface* window);
void SetSidebarHovered(views::View* region, bool hovered);
// Tells the page that nobody can see it, so it stops its own animations. The
// page stays visible to Chromium and keeps its last frame for the next reveal.
void SetSidebarConcealed(views::View* region, bool concealed);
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
void HideGlance(views::View* contents);

}  // namespace open_desktop

#endif  // OPEN_SURFACES_H_
