#ifndef OPEN_SURFACES_H_
#define OPEN_SURFACES_H_

#include <memory>

class BrowserWindowInterface;
namespace views {
class View;
}

namespace open_desktop {

inline constexpr int kSidebarViewId = 819501;

std::unique_ptr<views::View> CreateSidebar(BrowserWindowInterface* window);
void SetSidebarHovered(views::View* region, bool hovered);
inline constexpr int kGlanceViewId = 819502;
void ShowGlance(BrowserWindowInterface* window,
                views::View* contents,
                views::View* foreground);
void HideGlance(views::View* contents);

}  // namespace open_desktop

#endif  // OPEN_SURFACES_H_
