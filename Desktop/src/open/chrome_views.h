#ifndef OPEN_CHROME_VIEWS_H_
#define OPEN_CHROME_VIEWS_H_

#include <memory>

#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/models/image_model.h"

class BrowserView;
class BrowserWindowInterface;
class ContentsWebView;

namespace gfx {
class Point;
class RoundedCornersF;
}
namespace content {
class WebContents;
}
namespace ui {
class NativeTheme;
}
namespace views {
class Background;
class View;
}  // namespace views

namespace open_desktop {

inline constexpr int kSiteButtonId = 819515;
inline constexpr int kDeveloperMarkId = 819516;
bool IsPaneSiteButton(BrowserView* owner, gfx::Point point);
inline constexpr int kSplitPaneHeaderHeight = 34;
inline constexpr float kContentCardRadius = 5.0f;

bool IsDarkTheme(const ui::NativeTheme* theme);
SkColor WindowBgColor(bool dark);
SkColor UrlbarPillColor(bool dark, bool hovered);
SkColor SplitActiveOutlineColor(bool dark);

std::unique_ptr<views::Background> CreateWindowFrameBackground(
    BrowserView* browser_view);
std::unique_ptr<views::Background> CreateSidebarHeaderBackground();

ui::ImageModel CreateDotsMenuIcon(SkColor color, int size);

std::unique_ptr<views::View> CreateSidebarToggleButton(
    BrowserWindowInterface* browser);
void UpdateTopRowControls(views::View* controls, bool in_split);

std::unique_ptr<views::View> CreateUrlbarTrailingControls(
    BrowserWindowInterface* browser);
void UpdateUrlbarTrailingControls(views::View* controls,
                                  bool hovered,
                                  bool floating_open,
                                  bool invalidate = true);

std::unique_ptr<views::View> CreateSplitPaneHeader(
    BrowserView* browser_view,
    ContentsWebView* contents_view);
void UpdateSplitPaneHeader(views::View* header,
                           content::WebContents* contents,
                           bool is_in_split,
                           bool is_active);
void SetSplitPaneHeaderTopCorners(views::View* header,
                                  const gfx::RoundedCornersF& radii);

}  // namespace open_desktop

#endif  // OPEN_CHROME_VIEWS_H_
