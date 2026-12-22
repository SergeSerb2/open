#include "open/overlay_surface.h"

#import <AppKit/AppKit.h>
#import <objc/runtime.h>

#include "content/public/browser/web_contents.h"

namespace open_desktop {

void SetInputRects(content::WebContents* contents,
                   std::optional<std::vector<gfx::RectF>> rects) {
  NSBezierPath* region = nil;
  if (rects) {
    region = [NSBezierPath bezierPath];
    region.windingRule = NSWindingRuleNonZero;
    for (const auto& rect : *rects) {
      [region appendBezierPathWithRect:NSMakeRect(rect.x(), rect.y(),
                                                  rect.width(),
                                                  rect.height())];
    }
  }
  objc_setAssociatedObject(contents->GetNativeView().GetNativeNSView(),
                           @selector(hitTest:), region,
                           OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

}  // namespace open_desktop
