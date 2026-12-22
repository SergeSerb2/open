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
    int count = getenv("OPEN_TEST_REOPEN_TWICE") ? 2 : 1;
    for (int i = 0; i < count; ++i)
      [delegate applicationShouldHandleReopen:NSApp hasVisibleWindows:NO];
    [@"done" writeToFile:[directory stringByAppendingPathComponent:@"reopened"]
               atomically:YES
                 encoding:NSUTF8StringEncoding
                    error:NULL];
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
