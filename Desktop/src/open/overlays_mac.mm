#include "open/overlays.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>

#include "base/functional/bind.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/widget/widget.h"

namespace open_desktop {

base::OnceClosure CaptureLittleCaller() {
  NSRunningApplication* caller =
      NSWorkspace.sharedWorkspace.frontmostApplication;
  if (!caller || [caller isEqual:NSRunningApplication.currentApplication])
    return {};
  return base::BindOnce(^{
    if (!caller.terminated)
      [caller activateWithOptions:0];
  });
}

bool HandleOverlayEvent(NSEvent* event) {
  if (event.type != NSEventTypeKeyDown && event.type != NSEventTypeMouseMoved &&
      event.type != NSEventTypeLeftMouseDown &&
      event.type != NSEventTypeRightMouseDown &&
      event.type != NSEventTypeLeftMouseDragged) {
    return false;
  }
  if (!event.window)
    return false;
  auto* view = BrowserView::GetBrowserViewForNativeWindow(
      gfx::NativeWindow(event.window));
  if (!view) {
    return false;
  }
  if (event.type == NSEventTypeKeyDown) {
    return OverlayKey(view,
                      input::NativeWebKeyboardEvent(gfx::NativeEvent(event)));
  }
  NSView* client = event.window.contentView;
  auto point = [client convertPoint:event.locationInWindow fromView:nil];
  gfx::Point local(
      point.x, client.isFlipped ? point.y : NSHeight(client.bounds) - point.y);
  views::View::ConvertPointToTarget(view->GetWidget()->GetRootView(), view,
                                    &local);
  OverlayPointer(view, local,
                 event.type == NSEventTypeLeftMouseDown ||
                     event.type == NSEventTypeRightMouseDown);
  return false;
}

// The native material lives inside the transparent WebContents and follows
// its measured menu. AppKit composites the rest of the browser underneath.
void SetMenuMaterial(content::WebContents* contents, const gfx::RectF& bounds) {
  NSView* web = contents->GetNativeView().GetNativeNSView();
  NSVisualEffectView* material =
      objc_getAssociatedObject(web, @selector(material));
  if (!material) {
    material = [[NSVisualEffectView alloc] init];
    material.material = NSVisualEffectMaterialMenu;
    material.blendingMode = NSVisualEffectBlendingModeWithinWindow;
    material.state = NSVisualEffectStateActive;
    material.wantsLayer = YES;
    material.layer.cornerRadius = 12;
    material.layer.masksToBounds = YES;
    [web addSubview:material positioned:NSWindowBelow relativeTo:nil];
    objc_setAssociatedObject(web, @selector(material), material,
                             OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  }
  const auto y =
      web.isFlipped ? bounds.y() : NSHeight(web.bounds) - bounds.bottom();
  material.frame = NSMakeRect(bounds.x(), y, bounds.width(), bounds.height());
}

void SetNativeRects(content::WebContents* contents,
                    const std::vector<gfx::RectF>& rects) {
  NSView* view = contents->GetNativeView().GetNativeNSView();
  NSBezierPath* region = [NSBezierPath bezierPath];
  region.windingRule = NSWindingRuleNonZero;
  for (const auto& rect : rects) {
    [region appendBezierPathWithRect:NSMakeRect(rect.x(), rect.y(),
                                                rect.width(), rect.height())];
  }
  objc_setAssociatedObject(view, @selector(hitTest:), region,
                           OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

void RaiseNativeView(content::WebContents* contents) {
  if (!contents)
    return;
  NSView* view = contents->GetNativeView().GetNativeNSView();
  NSView* superview = view ? view.superview : nil;
  if (!superview || superview.subviews.lastObject == view)
    return;
  [superview addSubview:view positioned:NSWindowAbove relativeTo:nil];
}

}  // namespace open_desktop
