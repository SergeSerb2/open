#ifndef OPEN_DOWNLOAD_BUBBLE_H_
#define OPEN_DOWNLOAD_BUBBLE_H_

#include "base/memory/raw_ptr.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/bubble/bubble_border.h"

class BrowserView;
class Profile;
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

// Attempts to open Chromium's warning bubble for `item` once in a visible,
// non-minimized window of `profile` (using a Little window only for downloads
// started in that Little window). Returns true if handled (opened or no prompt
// is applicable), or false if no suitable visible window exists yet so the
// caller should retry when a window becomes available.
bool TryAutoOpenDownloadWarning(Profile* profile,
                                download::DownloadItem* item);

}  // namespace open_desktop

#endif  // OPEN_DOWNLOAD_BUBBLE_H_
