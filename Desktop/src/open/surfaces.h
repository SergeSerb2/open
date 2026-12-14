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
namespace views {
class View;
}

namespace open_desktop {

inline constexpr int kSidebarViewId = 819501;

std::unique_ptr<views::View> CreateSidebar(BrowserWindowInterface* window);
void SetSidebarHovered(views::View* region, bool hovered);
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
