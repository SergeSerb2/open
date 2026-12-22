// A virtual pointer for a test process of Open Desktop, loaded with
// DYLD_INSERT_LIBRARIES. It sends NSEvents inside the process and answers
// "where is the mouse" for that process only. The system pointer never moves
// and no permission is needed. The app bundle is not changed.
//
// Protocol on the Unix socket $OPEN_VISUAL_POINTER, one command per line, points
// from the top-left of the browser window. Each command answers "ok TICKS\n",
// where TICKS is mach_absolute_time() at the first event it sent.
//   path X Y MS          move there in MS milliseconds (drags while pressed)
//   down | up            left button
//   frame X Y W H MS     move and size the window to this screen rect
//   resize W H MS        drag the bottom right corner through the window delegate
//   zoom                 perform the window's zoom action
//   hide                 give the pointer position back to the system
#import <AppKit/AppKit.h>
#import <mach/mach_time.h>
#import <objc/runtime.h>
#import <sys/socket.h>
#import <sys/un.h>

static BOOL active, pressed;
static NSPoint where;  // Top-left window points.
static NSView* hovered;
static __weak NSWindow* resizing;

static NSWindow* Browser(void) {
  NSWindow* best = nil;
  for (NSWindow* w in NSApp.windows) {
    if (w.visible && !w.parentWindow && w.frame.size.width * w.frame.size.height >
            best.frame.size.width * best.frame.size.height)
      best = w;
  }
  return best;
}
static NSPoint InWindow(NSWindow* w) {
  return NSMakePoint(where.x, w.frame.size.height - where.y);
}
static NSPoint OnScreen(void) {
  NSWindow* w = Browser();
  return [w convertPointToScreen:InWindow(w)];
}

@implementation NSEvent (OpenVisual)
+ (NSPoint)ov_mouseLocation { return active ? OnScreen() : [self ov_mouseLocation]; }
+ (NSUInteger)ov_pressedMouseButtons { return active ? pressed : [self ov_pressedMouseButtons]; }
@end
@implementation NSWindow (OpenVisual)
- (BOOL)ov_inLiveResize { return self == resizing || [self ov_inLiveResize]; }
- (NSUInteger)ov_liveResizeEdges {
  // NSWindowLiveResizeEdgesBottom | Right in views_nswindow_delegate.h.
  return self == resizing ? (1 << 1) | (1 << 2) : [self ov_liveResizeEdges];
}
- (NSPoint)ov_mouseLocationOutsideOfEventStream {
  return active ? [self convertPointFromScreen:OnScreen()] : [self ov_mouseLocationOutsideOfEventStream];
}
@end

static void Send(NSEventType type) {
  NSWindow* w = Browser();
  NSEvent* event = [NSEvent mouseEventWithType:type
                                      location:InWindow(w)
                                 modifierFlags:0
                                     timestamp:NSProcessInfo.processInfo.systemUptime
                                  windowNumber:w.windowNumber
                                       context:nil
                                   eventNumber:0
                                    clickCount:type == NSEventTypeMouseMoved ? 0 : 1
                                      pressure:pressed];
  [NSApp sendEvent:event];
  if (type != NSEventTypeMouseMoved)
    return;
  // AppKit delivers moves and exits through tracking areas, which follow the
  // system pointer. Deliver them to the view under the virtual pointer.
  NSView* frame = w.contentView.superview;
  NSView* hit = [frame hitTest:[frame convertPoint:InWindow(w) fromView:nil]];
  if (hovered && hovered != hit && hovered.window) {
    [hovered mouseExited:[NSEvent enterExitEventWithType:NSEventTypeMouseExited
                                                location:InWindow(w)
                                           modifierFlags:0
                                               timestamp:event.timestamp
                                            windowNumber:w.windowNumber
                                                 context:nil
                                             eventNumber:0
                                          trackingNumber:0
                                                userData:nil]];
  }
  hovered = hit;
  [hit mouseMoved:event];
}

// Runs step(0...1) once per 120 Hz tick on the main thread and waits.
static void Animate(double ms, void (^step)(double)) {
  dispatch_semaphore_t done = dispatch_semaphore_create(0);
  dispatch_async(dispatch_get_main_queue(), ^{
    double start = CACurrentMediaTime();
    [NSRunLoop.mainRunLoop addTimer:[NSTimer timerWithTimeInterval:1 / 120.0 repeats:YES block:^(NSTimer* timer) {
      double part = ms <= 0 ? 1 : fmin(1, (CACurrentMediaTime() - start) * 1000 / ms);
      step(part);
      if (part >= 1) {
        [timer invalidate];
        dispatch_semaphore_signal(done);
      }
    }] forMode:NSRunLoopCommonModes];
  });
  dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, (ms + 5000) * NSEC_PER_MSEC));
}

static void Swap(Class cls, SEL a, SEL b) {
  method_exchangeImplementations(class_getInstanceMethod(cls, a), class_getInstanceMethod(cls, b));
}

static void SwapResizeMethods(void) {
  Swap(NSWindow.class, @selector(inLiveResize), @selector(ov_inLiveResize));
  Swap(NSWindow.class, NSSelectorFromString(@"liveResizeEdges"), @selector(ov_liveResizeEdges));
}

static uint64_t Run(NSString* line) {
  NSArray<NSString*>* a = [line componentsSeparatedByString:@" "];
  __block uint64_t first = 0;
  void (^mark)(void) = ^{ if (!first) first = mach_absolute_time(); };
  if ([a[0] isEqual:@"path"]) {
    NSPoint to = NSMakePoint(a[1].doubleValue, a[2].doubleValue);
    __block NSPoint from;
    __block BOOL begun = NO;
    Animate(a[3].doubleValue, ^(double p) {
      if (!begun) { from = active ? where : to; begun = YES; active = YES; }
      where = NSMakePoint(from.x + (to.x - from.x) * p, from.y + (to.y - from.y) * p);
      mark();
      Send(pressed ? NSEventTypeLeftMouseDragged : NSEventTypeMouseMoved);
    });
  } else if ([a[0] isEqual:@"down"] || [a[0] isEqual:@"up"]) {
    BOOL down = [a[0] isEqual:@"down"];
    // A native tracking loop may start inside mouseDown, so do not wait for it.
    dispatch_async(dispatch_get_main_queue(), ^{
      pressed = down;
      Send(down ? NSEventTypeLeftMouseDown : NSEventTypeLeftMouseUp);
    });
    mark();
  } else if ([a[0] isEqual:@"zoom"]) {
    dispatch_sync(dispatch_get_main_queue(), ^{ mark(); [Browser() performZoom:nil]; });
  } else if ([a[0] isEqual:@"resize"]) {
    // Drive the same delegate callbacks as AppKit. Chromium can reject each
    // proposed size and apply it later when the compositor frame arrives.
    __block NSSize from;
    dispatch_sync(dispatch_get_main_queue(), ^{
      SwapResizeMethods();
      resizing = Browser();
      from = resizing.frame.size;
      [resizing.delegate windowWillStartLiveResize:
          [NSNotification notificationWithName:NSWindowWillStartLiveResizeNotification object:resizing]];
    });
    Animate(a[3].doubleValue, ^(double p) {
      NSWindow* w = resizing;
      mark();
      NSSize size = NSMakeSize(round(from.width + (a[1].doubleValue - from.width) * p),
                               round(from.height + (a[2].doubleValue - from.height) * p));
      NSSize accepted = [w.delegate windowWillResize:w toSize:size];
      NSRect r = w.frame;
      if (!NSEqualSizes(accepted, r.size))
        [w setFrame:NSMakeRect(r.origin.x, NSMaxY(r) - accepted.height,
                               accepted.width, accepted.height) display:YES];
    });
    dispatch_sync(dispatch_get_main_queue(), ^{
      NSWindow* w = resizing;
      resizing = nil;
      SwapResizeMethods();
      [w.delegate windowDidEndLiveResize:
          [NSNotification notificationWithName:NSWindowDidEndLiveResizeNotification object:w]];
    });
  } else if ([a[0] isEqual:@"frame"]) {
    NSRect to = NSMakeRect(a[1].doubleValue, 0, a[3].doubleValue, a[4].doubleValue);
    to.origin.y = NSScreen.screens[0].frame.size.height - a[2].doubleValue - to.size.height;
    __block NSRect from;
    __block BOOL begun = NO;
    Animate(a[5].doubleValue, ^(double p) {
      NSWindow* w = Browser();
      if (!begun) { from = w.frame; begun = YES; }
      mark();
      [w setFrame:NSMakeRect(from.origin.x + (to.origin.x - from.origin.x) * p,
                             from.origin.y + (to.origin.y - from.origin.y) * p,
                             from.size.width + (to.size.width - from.size.width) * p,
                             from.size.height + (to.size.height - from.size.height) * p)
          display:YES];
    });
  } else if ([a[0] isEqual:@"hide"]) {
    dispatch_sync(dispatch_get_main_queue(), ^{ active = NO; pressed = NO; });
    mark();
  }
  return first;
}

__attribute__((constructor)) static void Start(void) {
  const char* path = getenv("OPEN_VISUAL_POINTER");
  // Helper processes inherit the environment; only the browser serves.
  if (!path || [NSProcessInfo.processInfo.processName containsString:@"Helper"])
    return;
  unsetenv("DYLD_INSERT_LIBRARIES");
  Swap(object_getClass(NSEvent.class), @selector(mouseLocation), @selector(ov_mouseLocation));
  Swap(object_getClass(NSEvent.class), @selector(pressedMouseButtons), @selector(ov_pressedMouseButtons));
  Swap(NSWindow.class, @selector(mouseLocationOutsideOfEventStream), @selector(ov_mouseLocationOutsideOfEventStream));
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  strlcpy(addr.sun_path, path, sizeof(addr.sun_path));
  int server = socket(AF_UNIX, SOCK_STREAM, 0);
  bind(server, (struct sockaddr*)&addr, sizeof(addr));
  listen(server, 1);
  [NSThread detachNewThreadWithBlock:^{
    int fd = accept(server, NULL, NULL);
    FILE* io = fdopen(fd, "r");
    char line[256];
    while (io && fgets(line, sizeof(line), io)) {
      @autoreleasepool {
        line[strcspn(line, "\n")] = 0;
        uint64_t ticks = Run(@(line));
        dprintf(fd, "ok %llu\n", ticks);
      }
    }
  }];
}
