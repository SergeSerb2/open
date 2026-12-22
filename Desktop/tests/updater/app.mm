// A small app around the browser's own updater_sparkle.mm. It has no window.
// It logs every state to <TestDir>/log and obeys the file <TestDir>/command.
// <TestDir>/trigger is {phase, count, command}: it runs the command when the
// app gets into that phase for the count-th time, which no test could time.
#import <AppKit/AppKit.h>
#include <signal.h>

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

// Like Chromium's relauncher: it waits for the exit and starts the app once.
static void StartAfterExit() {
  NSTask* task = [[NSTask alloc] init];
  task.executableURL = [NSURL fileURLWithPath:@"/bin/sh"];
  task.arguments = @[
    @"-c", @"while kill -0 $0 2>/dev/null; do sleep 0.05; done; exec open -g -n \"$1\"",
    @(getpid()).stringValue, NSBundle.mainBundle.bundlePath
  ];
  [task launchAndReturnError:nil];
}

static void Obey(NSString* command) {
  OpenUpdater* updater = OpenUpdater.shared;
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
  } else if ([command isEqualToString:@"crash"]) {
    // Also the negative control: plain Sparkle checks nothing at the exit.
    Log(@{@"exit" : command});
    kill(getpid(), SIGKILL);
  } else {
    const BOOL restart = [command isEqualToString:@"restart"];
    const BOOL handed = [updater prepareForExitWithRelaunch:restart];
    if (restart && !handed) {
      StartAfterExit();
    }
    Log(@{@"exit" : command, @"handedOver" : @(handed)});
    _exit(0);  // At once: the hand-over must not need a slow exit.
  }
}

static void RunTrigger(OpenUpdatePhase phase) {
  static int count = 0;
  NSString* path = [Folder() stringByAppendingPathComponent:@"trigger"];
  NSData* data = [NSData dataWithContentsOfFile:path];
  if (!data) {
    return;
  }
  NSDictionary* trigger = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
  if ([trigger[@"phase"] intValue] != (int)phase || ++count != [trigger[@"count"] intValue]) {
    return;
  }
  [NSFileManager.defaultManager removeItemAtPath:path error:nil];
  dispatch_async(dispatch_get_main_queue(), ^{
    Obey(trigger[@"command"]);
  });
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
      RunTrigger(updater.phase);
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
      Obey(command);
    }];
    [NSRunLoop.mainRunLoop run];
  }
  return 0;
}
