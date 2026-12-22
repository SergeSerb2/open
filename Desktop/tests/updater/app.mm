// A small app around the browser's own updater_sparkle.mm. It has no window.
// It logs every state to <TestDir>/log and obeys the file <TestDir>/command.
#import <AppKit/AppKit.h>

#import "open/updater_sparkle.h"

static NSString* Folder() {
  return [NSBundle.mainBundle objectForInfoDictionaryKey:@"TestDir"];
}

static void Log(NSDictionary* entry) {
  NSMutableDictionary* line = [entry mutableCopy];
  line[@"pid"] = @(getpid());
  line[@"build"] = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleVersion"];
  line[@"path"] = NSBundle.mainBundle.bundlePath;
  NSMutableData* data = [[NSJSONSerialization dataWithJSONObject:line options:0 error:nil] mutableCopy];
  [data appendBytes:"\n" length:1];
  int file = open([Folder() stringByAppendingPathComponent:@"log"].fileSystemRepresentation,
                  O_WRONLY | O_APPEND | O_CREAT, 0644);
  write(file, data.bytes, data.length);
  close(file);
}

__attribute__((visibility("default"))) extern "C" int TestMain() {
  @autoreleasepool {
    [NSApplication sharedApplication];
    NSApp.activationPolicy = NSApplicationActivationPolicyProhibited;
    OpenUpdater* updater = OpenUpdater.shared;
    updater.changed = ^{
      OpenUpdater* updater = OpenUpdater.shared;
      Log(@{
        @"phase" : @(updater.phase),
        @"progress" : @(updater.progress),
        @"version" : updater.version ?: @"",
        @"security" : @(updater.security),
        @"readySince" : @(updater.readySince.timeIntervalSince1970),
      });
    };
    Log(@{@"started" : @YES});
    [updater start];
    Log(@{@"phase" : @(updater.phase)});
    [NSTimer scheduledTimerWithTimeInterval:0.05 repeats:YES block:^(NSTimer*) {
      NSString* path = [Folder() stringByAppendingPathComponent:@"command"];
      NSString* command = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
      if (!command.length) {
        return;
      }
      [NSFileManager.defaultManager removeItemAtPath:path error:nil];
      if ([command isEqualToString:@"check"]) {
        [updater check];
      } else if ([command isEqualToString:@"manual"]) {
        updater.automatic = NO;
      } else if ([command isEqualToString:@"download"]) {
        [updater download];
      } else if ([command isEqualToString:@"move"]) {
        [updater moveToApplications:^(NSURL* app) {
          Log(@{@"moved" : app.path ?: @""});
        }];
      } else if ([command isEqualToString:@"exit-unchecked"]) {
        // The negative control: what plain Sparkle does.
        Log(@{@"exit" : @"unchecked"});
        _exit(0);
      } else {
        BOOL handed = [updater prepareForExitWithRelaunch:[command isEqualToString:@"restart"]];
        Log(@{@"exit" : command, @"handedOver" : @(handed)});
        _exit(0);  // At once: the hand-over must not need a slow exit.
      }
    }];
    [NSRunLoop.mainRunLoop run];
  }
  return 0;
}
