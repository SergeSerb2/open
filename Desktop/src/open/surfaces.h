#ifndef OPEN_SURFACES_H_
#define OPEN_SURFACES_H_

#include <memory>
#include <string_view>

#include "ui/views/view.h"

namespace gfx {
class Rect;
}
namespace tabs {
class TabInterface;
}
class BrowserWindowInterface;

namespace open_desktop {

inline constexpr int kSidebarViewId = 819501;
// Linux single-toolbar layout in DIPs. The WebUI starts below both rows.
inline constexpr int kAddressToolbarHeight = 37;
inline constexpr int kSidebarHeaderHeight = 41 + kAddressToolbarHeight;

std::unique_ptr<views::View> CreateSidebar(BrowserWindowInterface* window);
void SetSidebarHovered(views::View* region, bool hovered);
inline constexpr int kSyncPreviewId = 819520;
void InstallSyncPreview(BrowserWindowInterface* window, views::View* contents);
inline constexpr int kGlanceFrameId = 819521;
inline constexpr int kGlanceViewId = 819502;
void ShowGlance(BrowserWindowInterface* window,
                views::View* contents,
                views::View* foreground);
// A transient layout child, never a WebContents or a member of a saved split.
class EmptySplitPane : public views::View {
  METADATA_HEADER(EmptySplitPane, views::View)

 public:
  EmptySplitPane(int index, int count, std::string_view layout);
  static EmptySplitPane* Find(const views::View* host);
  gfx::Rect BoundsFor(int index, int width, int height) const;
  const int index;
  const int count;

 private:
  void OnPaint(gfx::Canvas* canvas) override;
  const bool grid_;
  const bool vertical_;
};

gfx::Rect PaneBounds(tabs::TabInterface* tab,
                     int index,
                     int count,
                     int width,
                     int height);
bool GlanceParentInteractive(views::View* contents);
void HideGlance(views::View* contents);

}  // namespace open_desktop

#endif  // OPEN_SURFACES_H_
