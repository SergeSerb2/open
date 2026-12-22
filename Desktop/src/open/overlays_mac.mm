/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 * Caller tracking adapted from Zen a9b6d24f,
 * src/zen/toolkit/common/cocoa/ZenPreviousApplication.mm. */

#include "open/overlays.h"
#include "open/little_window.h"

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

namespace {
NSRunningApplication* previous_application;

void RememberApplication(NSRunningApplication* app) {
  if (app && ![app isEqual:NSRunningApplication.currentApplication])
    previous_application = app;
}
}  // namespace

void ObserveLittleCaller() {
  NSWorkspace* workspace = NSWorkspace.sharedWorkspace;
  RememberApplication(workspace.frontmostApplication);
  // Launch Services can activate the browser before delivering the URL.
  [workspace.notificationCenter
      addObserverForName:NSWorkspaceDidDeactivateApplicationNotification
                  object:nil
                   queue:NSOperationQueue.mainQueue
              usingBlock:^(NSNotification* event) {
                RememberApplication(event.userInfo[NSWorkspaceApplicationKey]);
              }];
}

base::OnceClosure CaptureLittleCaller() {
  RememberApplication(NSWorkspace.sharedWorkspace.frontmostApplication);
  NSRunningApplication* caller = previous_application;
  if (!caller || caller.terminated)
    return {};
  return base::BindOnce(^{
    if (!caller.terminated)
      [caller activateWithOptions:0];
  });
}

bool HandleOverlayEvent(NSEvent* event) {
  if (event.type != NSEventTypeKeyDown && event.type != NSEventTypeMouseMoved &&
      event.type != NSEventTypeMouseExited &&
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
  // Views inside the window have tracking areas of their own.
  if (event.type == NSEventTypeMouseExited &&
      ![client.trackingAreas containsObject:event.trackingArea]) {
    return false;
  }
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

void SetInputRects(content::WebContents* contents,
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

base::ScopedClosureRunner ObserveMenuTracking(
    base::RepeatingCallback<void(bool)> callback) {
  NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
  id opened = [center
      addObserverForName:NSMenuDidBeginTrackingNotification
                  object:nil
                   queue:nil
              usingBlock:^(NSNotification* event) {
                if (event.object != NSApp.mainMenu)
                  callback.Run(true);
              }];
  id closed = [center addObserverForName:NSMenuDidEndTrackingNotification
                                  object:nil
                                   queue:nil
                              usingBlock:^(NSNotification* event) {
                                if (event.object != NSApp.mainMenu)
                                  callback.Run(false);
                              }];
  return base::ScopedClosureRunner(base::BindOnce(^{
    [center removeObserver:opened];
    [center removeObserver:closed];
  }));
}

void OrderNativeViews(const std::vector<content::WebContents*>& front) {
  NSMutableArray<NSView*>* raised = [NSMutableArray array];
  for (auto* contents : front) {
    NSView* view =
        contents ? contents->GetNativeView().GetNativeNSView() : nil;
    if (view.superview)
      [raised addObject:view];
  }
  NSView* parent = raised.firstObject.superview;
  NSMutableArray<NSView*>* order = [parent.subviews mutableCopy];
  [order removeObjectsInArray:raised];
  [order addObjectsFromArray:raised];
  // This runs on each layout. Moving a view that is already in place would
  // drop its hover state and first responder.
  if (!parent || [order isEqualToArray:parent.subviews])
    return;
  [parent
      sortSubviewsUsingFunction:[](__kindof NSView* a, __kindof NSView* b,
                                   void* context) {
        NSArray<NSView*>* wanted = (__bridge NSArray<NSView*>*)context;
        const NSUInteger first = [wanted indexOfObjectIdenticalTo:a];
        const NSUInteger second = [wanted indexOfObjectIdenticalTo:b];
        return first < second   ? NSOrderedAscending
               : first > second ? NSOrderedDescending
                                : NSOrderedSame;
      }
                        context:(__bridge void*)order];
}

bool HasMarkedText(views::Widget* widget) {
  // Pages and Views text fields both receive text through this protocol.
  NSResponder* responder =
      widget->GetNativeWindow().GetNativeNSWindow().firstResponder;
  return [responder conformsToProtocol:@protocol(NSTextInputClient)] &&
         [(id<NSTextInputClient>)responder hasMarkedText];
}

}  // namespace open_desktop
