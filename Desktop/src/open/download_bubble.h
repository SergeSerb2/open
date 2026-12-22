#ifndef OPEN_DOWNLOAD_BUBBLE_H_
#define OPEN_DOWNLOAD_BUBBLE_H_

#include "base/memory/raw_ptr.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/bubble/bubble_border.h"

class BrowserView;
namespace download {
class DownloadItem;
}
namespace views {
class View;
}

namespace open_desktop {

struct DownloadBubbleAnchor {
  // Non-null when anchored to the visible sidebar Library button; null when
  // anchored to the page's bottom left while the Compact Mode sidebar is
  // hidden, so SidebarReveal does not open the sidebar.
  raw_ptr<views::View> anchor_view = nullptr;
  gfx::Rect anchor_rect;
  views::BubbleBorder::Arrow arrow = views::BubbleBorder::BOTTOM_LEFT;
  bool valid = false;
};

// Returns the anchor for Chromium's dangerous/insecure download prompt bubble
// in an Open Desktop window. `valid` is false for windows Open does not manage.
DownloadBubbleAnchor GetDownloadBubbleAnchor(BrowserView* view);

// True when `view` is the top visible, non-minimized window of `item`'s exact
// profile that may auto-open a warning bubble (a Little window only for its own
// downloads).
bool CanAutoShowDownloadBubble(BrowserView* view, download::DownloadItem* item);

// Per-item flag recording that an unresolved warning has already auto-opened
// once in its current warning state.
bool WasDownloadWarningAutoShown(const download::DownloadItem* item);
void MarkDownloadWarningAutoShown(download::DownloadItem* item);
void ClearDownloadWarningAutoShown(download::DownloadItem* item);

}  // namespace open_desktop

#endif  // OPEN_DOWNLOAD_BUBBLE_H_
