// Drive the Dock delegate of the disposable test browser on its main thread.
// No system events or activation of other apps. The driver arms the callback
// only after it has checked that the outside link is the only open page.
#import <AppKit/AppKit.h>

static void WaitForReopen(NSString* directory) {
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC),
                 dispatch_get_main_queue(), ^{
    NSString* request = [directory stringByAppendingPathComponent:@"reopen"];
    if (![[NSFileManager defaultManager] fileExistsAtPath:request]) {
      WaitForReopen(directory);
      return;
    }
    id<NSApplicationDelegate> delegate = NSApp.delegate;
    if (![delegate respondsToSelector:
                      @selector(applicationShouldHandleReopen:hasVisibleWindows:)])
      return;
    // The socket verified that Little is the only browser window. It has
    // the same native class as a normal window, so exclude that instance.
    Class browser = NSClassFromString(@"BrowserNativeWidgetWindow");
    NSWindow* little = nil;
    for (NSWindow* window in NSApp.windows) {
      if ([window isKindOfClass:browser] && !window.parentWindow &&
          window.visible && !window.miniaturized) {
        little = window;
        break;
      }
    }
    NSMutableArray* calls = [NSMutableArray array];
    int count = getenv("OPEN_TEST_REOPEN_TWICE") ? 2 : 1;
    for (int i = 0; little && i < count; ++i) {
      NSMutableArray* visible = [NSMutableArray array];
      for (NSWindow* window in NSApp.windows) {
        if (window != little && [window isKindOfClass:browser] &&
            !window.parentWindow && window.visible && !window.miniaturized)
          [visible addObject:@(window.windowNumber)];
      }
      [calls addObject:visible];
      [delegate applicationShouldHandleReopen:NSApp
                           hasVisibleWindows:visible.count > 0];
    }
    NSData* log = [NSJSONSerialization dataWithJSONObject:calls options:0 error:NULL];
    [log writeToFile:[directory stringByAppendingPathComponent:@"reopened"]
           atomically:YES];
  });
}

__attribute__((constructor)) static void StartReopenTest(void) {
  const char* directory = getenv("OPEN_TEST_REOPEN_DIR");
  if (!directory)
    return;
  @autoreleasepool {
    // Chromium also starts helpers with the browser's environment.
    for (NSString* arg in NSProcessInfo.processInfo.arguments) {
      if ([arg hasPrefix:@"--type="])
        return;
    }
    WaitForReopen([NSString stringWithUTF8String:directory]);
  }
}
