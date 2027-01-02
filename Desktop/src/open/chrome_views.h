#ifndef OPEN_CHROME_VIEWS_H_
#define OPEN_CHROME_VIEWS_H_

#include <memory>
#include <string>

#include "base/callback_list.h"
#include "build/build_config.h"
#include "open/content_card.h"
#include "open/space_theme.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/models/image_model.h"

class BrowserView;
class BrowserWindowInterface;
class ContentsWebView;

namespace gfx {
class Point;
class RectF;
class RoundedCornersF;
}
namespace gfx {
class Canvas;
}
namespace content {
class WebContents;
}
namespace views {
class Background;
class View;
class Widget;
}  // namespace views

namespace open_desktop {

inline constexpr int kToggleButtonId = 819530;
inline constexpr int kBackButtonId = 819531;
inline constexpr int kForwardButtonId = 819532;
inline constexpr int kReloadButtonId = 819533;
inline constexpr int kSiteButtonId = 819515;
inline constexpr int kDeveloperMarkId = 819516;
inline constexpr int kTranslateButtonId = 819518;
bool IsPaneSiteButton(BrowserView* owner, gfx::Point point);
inline constexpr int kSplitPaneHeaderHeight = 34;

bool IsDarkTheme(const views::View* view);
SkColor ThemeColor(const space_theme::Role& role,
                   bool dark,
                   double strength = 1);
SkColor WindowBgColor(bool dark);
// Text and icons that are not the main thing to read.
SkColor QuietInkColor(bool dark);
// The window fill: the active Space's stops, or the step of the sidebar's
// current Space swipe. `changed` runs when it changes.
struct FrameFill {
  space_theme::Stops stops;
  double texture = space_theme::kDefaultTexture;
  bool IsSolid() const { return stops[0] == stops[1] && stops[1] == stops[2]; }
};
FrameFill GetFrameFill(BrowserWindowInterface* window, bool dark);
SkColor FrameColor(BrowserWindowInterface* window, bool dark);
void PaintFrameBackground(gfx::Canvas* canvas,
                          const views::View* view,
                          BrowserView* browser_view);
void PaintFrameBackground(gfx::Canvas* canvas,
                          const views::View* view,
                          BrowserView* browser_view,
                          const gfx::RectF& rect,
                          float radius);
base::CallbackListSubscription ObserveFrameColor(BrowserWindowInterface* window,
                                                 base::RepeatingClosure changed);
#if BUILDFLAG(IS_MAC)
void SetWindowFrameColor(views::Widget* widget, SkColor color);
#endif
SkColor UrlbarPillColor(BrowserWindowInterface* window,
                        bool dark,
                        bool hovered);
SkColor SplitActiveOutlineColor(bool dark);
SkColor SpaceAccentColor(BrowserWindowInterface* window, bool dark);

std::unique_ptr<views::Background> CreateWindowFrameBackground(
    BrowserView* browser_view);
std::unique_ptr<views::Background> CreateSidebarHeaderBackground(
    BrowserView* browser_view);

// The floating card of Compact Mode, a child of the strip region that also
// paints its shadow around the region.
inline constexpr int kSidebarCardOutset = 16;
std::unique_ptr<views::View> CreateSidebarCard(BrowserView* browser_view);
void SetSidebarCardVisible(views::View* region, bool visible);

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

struct SplitPaneDragState {
  bool active = false;
  std::string dragged_tab;
  std::string target_tab;
  int picture_width = 0;
  int picture_height = 0;
};
bool CancelSplitPaneDrag(BrowserView* browser_view);
SplitPaneDragState GetSplitPaneDragState(BrowserView* browser_view);

}  // namespace open_desktop

#endif  // OPEN_CHROME_VIEWS_H_
