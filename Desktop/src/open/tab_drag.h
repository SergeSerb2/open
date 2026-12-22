#ifndef OPEN_TAB_DRAG_H_
#define OPEN_TAB_DRAG_H_

#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "open/sidebar.mojom.h"

class BrowserView;
class SkBitmap;

namespace views {
class View;
class Widget;
}  // namespace views

namespace open_desktop {

struct MoveTarget;

// For the automation socket. Render the image without starting a system drag.
SkBitmap TabDragPictureForTesting(BrowserView* view,
                                  const std::string& id,
                                  int width,
                                  int height);

// The part of a sidebar drag that the sidebar page cannot do: outside the
// page, over the web pages and in other windows. See
// docs/desktop/spec/tab-drag.md.

// Runs a system drag of these tabs, or of one folder, to its end.
void DragOut(BrowserView* view,
             std::vector<std::string> ids,
             mojom::DragPicturePtr picture,
             base::OnceCallback<void(mojom::DragEnd)> done);

// The items of that drag, when this window can take them.
mojom::DragOfferPtr CurrentDrag(BrowserView* view);

// Opens what was last dropped on the sidebar of this window. Reports why it
// cannot, or an empty string.
void OpenDropped(BrowserView* view,
                 const MoveTarget& target,
                 base::OnceCallback<void(std::string)> done);

// Marks the place of this pane until the result goes away.
std::unique_ptr<views::Widget> ShowPlace(views::View* pane);

}  // namespace open_desktop

#endif  // OPEN_TAB_DRAG_H_
