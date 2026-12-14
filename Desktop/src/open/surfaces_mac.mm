#include "content/app_shim_remote_cocoa/web_contents_view_cocoa.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/geometry/rect.h"

namespace open_desktop {

// AppKit hit-tests native sibling views again after Views selects a WebView.
void SetNativeHitRegion(content::WebContents* contents,
                        const gfx::Rect& region) {
  auto* view = static_cast<WebContentsViewCocoa*>(
      contents->GetNativeView().GetNativeNSView());
  view.inputRegion =
      NSMakeRect(region.x(), region.y(), region.width(), region.height());
}

}  // namespace open_desktop
