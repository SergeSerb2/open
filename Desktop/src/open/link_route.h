#ifndef OPEN_LINK_ROUTE_H_
#define OPEN_LINK_ROUTE_H_

#include <memory>

#include "base/memory/weak_ptr.h"
#include "ui/gfx/geometry/rect.h"

struct NavigateParams;
namespace content {
class NavigationThrottleRegistry;
class WebContents;
}  // namespace content
namespace tabs {
class TabInterface;
}

namespace open_desktop {

struct LinkRoute {
  LinkRoute();
  LinkRoute(const LinkRoute&);
  ~LinkRoute();
  // The link is open somewhere else. Nothing is left to navigate.
  bool handled = false;
  // The page with the link opens a Peek.
  base::WeakPtr<tabs::TabInterface> peek_from;
  gfx::Rect link;
};

// Decides where a link that the user opened from a page goes: a Peek, the
// Little window, or where Chromium would open it. Changes `params` to match.
LinkRoute RouteLink(NavigateParams& params);

// Puts the page that `RouteLink` sent to a Peek on the stack of its source tab.
void AttachPeek(const LinkRoute& route, content::WebContents* page);

// A plain click on a link navigates its own tab and does not pass through
// `Navigate`. This stops the ones that belong in a Peek.
void AddPeekThrottle(content::NavigationThrottleRegistry& registry);

}  // namespace open_desktop

#endif  // OPEN_LINK_ROUTE_H_
