#import "open/updater_sparkle.h"

#import <AppKit/AppKit.h>
#import <Security/Security.h>
#import <Sparkle/Sparkle.h>
#include <sys/mount.h>
#include <sys/xattr.h>
#include <unistd.h>

namespace {

NSString* const kLastSuccess = @"OpenUpdateLastSuccess";
NSString* const kReady = @"OpenUpdateReady";          // {build, since}
NSString* const kRejected = @"OpenUpdateRejected";    // A build we refused.
NSString* const kVerified = @"OpenUpdateVerified";    // The installed build.
constexpr NSTimeInterval kCheckInterval = 4 * 60 * 60;

NSString* Build(NSBundle* bundle) {
  return [bundle objectForInfoDictionaryKey:@"CFBundleVersion"];
}

SecStaticCodeRef CopyCode(NSURL* app) CF_RETURNS_RETAINED {
  SecStaticCodeRef code = nullptr;
  SecStaticCodeCreateWithPath((__bridge CFURLRef)app, kSecCSDefaultFlags, &code);
  return code;
}

// What every update must satisfy: the designated requirement of the running
// app. With a Developer ID signature that is our bundle ID and our team.
// An ad-hoc signature names one exact binary, so there is nothing to follow.
SecRequirementRef CopyOwnRequirement() CF_RETURNS_RETAINED {
  SecStaticCodeRef code = CopyCode(NSBundle.mainBundle.bundleURL);
  if (!code) {
    return nullptr;
  }
  SecRequirementRef requirement = nullptr;
  CFDictionaryRef info = nullptr;
  if (SecCodeCopySigningInformation(code, kSecCSSigningInformation, &info) ==
      errSecSuccess) {
    NSDictionary* signing = CFBridgingRelease(info);
    const uint32_t flags =
        [signing[(__bridge NSString*)kSecCodeInfoFlags] unsignedIntValue];
    if (signing[(__bridge NSString*)kSecCodeInfoIdentifier] &&
        !(flags & kSecCodeSignatureAdhoc)) {
      SecCodeCopyDesignatedRequirement(code, kSecCSDefaultFlags, &requirement);
    }
  }
  CFRelease(code);
  return requirement;
}

// The same depth as `codesign --verify --deep --strict`. Sparkle checks only
// the outer signature, so damage inside its own Updater.app would pass there.
BOOL IsIntact(NSURL* app) {
  SecRequirementRef requirement = CopyOwnRequirement();
  SecStaticCodeRef code = CopyCode(app);
  const BOOL intact =
      requirement && code &&
      SecStaticCodeCheckValidity(
          code,
          kSecCSCheckAllArchitectures | kSecCSCheckNestedCode |
              kSecCSStrictValidate,
          requirement) == errSecSuccess;
  if (requirement) {
    CFRelease(requirement);
  }
  if (code) {
    CFRelease(code);
  }
  return intact;
}

// Sparkle's installer keeps the unpacked app in its own cache until it swaps.
NSURL* StagedApp() {
  NSFileManager* files = NSFileManager.defaultManager;
  NSURL* root = [[files URLsForDirectory:NSCachesDirectory
                               inDomains:NSUserDomainMask].firstObject
      URLByAppendingPathComponent:
          [NSString stringWithFormat:@"%@/org.sparkle-project.Sparkle/Installation",
                                     NSBundle.mainBundle.bundleIdentifier]];
  NSURL* newest = nil;
  NSDate* newest_date = nil;
  auto children = ^(NSURL* folder) {
    return [files contentsOfDirectoryAtURL:folder
                includingPropertiesForKeys:@[ NSURLCreationDateKey ]
                                   options:0
                                     error:nil];
  };
  for (NSURL* session in children(root)) {
    for (NSURL* unpacked in children(session)) {
      NSDate* date = nil;
      [unpacked getResourceValue:&date forKey:NSURLCreationDateKey error:nil];
      for (NSURL* item in children(unpacked)) {
        if ([item.pathExtension isEqualToString:@"app"] &&
            (!newest_date || [date compare:newest_date] == NSOrderedDescending)) {
          newest = item;
          newest_date = date;
        }
      }
    }
  }
  return newest;
}

// NSBundle caches by path, so read the file.
NSString* BuildAt(NSURL* app) {
  return [NSDictionary
      dictionaryWithContentsOfURL:
          [app URLByAppendingPathComponent:@"Contents/Info.plist"]
                            error:nil][@"CFBundleVersion"];
}

BOOL IsStagedIntact(NSString* build) {
  NSURL* app = StagedApp();
  return app && [BuildAt(app) isEqualToString:build] &&
         build.longLongValue > Build(NSBundle.mainBundle).longLongValue &&
         IsIntact(app);
}

BOOL CanReplaceApp() {
  NSString* app = NSBundle.mainBundle.bundlePath;
  struct statfs volume;
  if (statfs(app.fileSystemRepresentation, &volume) != 0 ||
      (volume.f_flags & MNT_RDONLY) ||
      [app containsString:@"/AppTranslocation/"]) {
    return NO;
  }
  return access(app.stringByDeletingLastPathComponent.fileSystemRepresentation,
                W_OK) == 0;
}

BOOL IsOffline(NSError* error) {
  for (; error; error = error.userInfo[NSUnderlyingErrorKey]) {
    if ([error.domain isEqualToString:NSURLErrorDomain]) {
      switch (error.code) {
        case NSURLErrorNotConnectedToInternet:
        case NSURLErrorNetworkConnectionLost:
        case NSURLErrorCannotFindHost:
        case NSURLErrorDNSLookupFailed:
        case NSURLErrorTimedOut:
          return YES;
      }
    }
  }
  return NO;
}

}  // namespace

@interface OpenUpdater () <SPUUpdaterDelegate, SPUUserDriver>
@end

@implementation OpenUpdater {
  SPUUpdater* _updater;
  OpenUpdatePhase _phase;
  BOOL _started;
  BOOL _asked;       // A person started this check.
  BOOL _handedOver;  // Sparkle's installer confirmed the relaunch.
  uint64_t _expected;
  uint64_t _received;
  SUAppcastItem* _item;
  // Sparkle waits for one answer at a time.
  void (^_answer)(SPUUserUpdateChoice);
}

@synthesize changed = _changed;

+ (OpenUpdater*)shared {
  static OpenUpdater* updater = [[OpenUpdater alloc] init];
  return updater;
}

- (OpenUpdatePhase)phase {
  return _phase;
}

- (void)setPhase:(OpenUpdatePhase)phase {
  _phase = phase;
  if (_changed) {
    _changed();
  }
}

- (int)progress {
  return _expected ? (int)MIN(100, _received * 100 / _expected) : 0;
}

- (NSString*)version {
  return _item.displayVersionString;
}

- (NSURL*)releaseNotes {
  return _item.fullReleaseNotesURL ?: _item.infoURL;
}

- (BOOL)security {
  return _item.criticalUpdate;
}

- (NSDate*)readySince {
  return _phase == OpenUpdatePhaseReady
             ? [NSUserDefaults.standardUserDefaults dictionaryForKey:kReady][@"since"]
             : nil;
}

- (NSDate*)lastSuccess {
  return [NSUserDefaults.standardUserDefaults objectForKey:kLastSuccess];
}

- (BOOL)automatic {
  return _updater.automaticallyChecksForUpdates;
}

- (void)setAutomatic:(BOOL)automatic {
  _updater.automaticallyChecksForUpdates = automatic;
  if (automatic && _phase == OpenUpdatePhaseAvailable) {
    [self download];
  } else {
    self.phase = _phase;
  }
}

- (void)start {
  if (_started) {
    return;
  }
  _started = YES;
  NSBundle* app = NSBundle.mainBundle;
  // package.sh adds the framework and the key. Without them, or without a
  // signature that an update could match, there is no updater at all.
  // Sparkle lies next to the binary of our framework. privateFrameworksURL
  // needs a top-level link that Chromium's framework does not have.
  NSURL* binary = [NSBundle bundleForClass:OpenUpdater.class]
                      .executableURL.URLByResolvingSymlinksInPath;
  NSBundle* sparkle = [NSBundle
      bundleWithURL:[binary.URLByDeletingLastPathComponent
                        URLByAppendingPathComponent:@"Frameworks/Sparkle.framework"]];
  SecRequirementRef requirement = CopyOwnRequirement();
  if (!requirement) {
    return;
  }
  CFRelease(requirement);
  if (![app objectForInfoDictionaryKey:@"SUPublicEDKey"] || ![sparkle load]) {
    return;
  }
  if (!CanReplaceApp()) {
    self.phase = OpenUpdatePhaseNeedsMove;
    return;
  }
  SPUUpdater* updater =
      [[NSClassFromString(@"SPUUpdater") alloc] initWithHostBundle:app
                                                 applicationBundle:app
                                                        userDriver:self
                                                          delegate:self];
  updater.userAgentString = @"Open Desktop";
  updater.sendsSystemProfile = NO;
  updater.updateCheckInterval = kCheckInterval;
  // This class downloads, so that one path serves both kinds of check and the
  // signature check below always runs before an update counts as ready.
  updater.automaticallyDownloadsUpdates = NO;
  NSError* error = nil;
  if (![updater startUpdater:&error]) {
    NSLog(@"Updates are off: %@", error);
    return;
  }
  _updater = updater;
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  if (!self.lastSuccess) {
    [defaults setObject:NSDate.date forKey:kLastSuccess];
  }
  self.phase = OpenUpdatePhaseIdle;
  if (self.automatic) {
    [updater checkForUpdatesInBackground];
  }

  // The first start of a new build proves that the swap left it intact.
  NSString* build = Build(app);
  if ([[defaults stringForKey:kVerified] isEqualToString:build]) {
    return;
  }
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
    const BOOL intact = IsIntact(app.bundleURL);
    dispatch_async(dispatch_get_main_queue(), ^{
      if (intact) {
        [defaults setObject:build forKey:kVerified];
      } else {
        self.phase = OpenUpdatePhaseDamaged;
      }
    });
  });
}

- (void)check {
  if (!_updater || _updater.sessionInProgress ||
      _phase == OpenUpdatePhaseDamaged) {
    return;
  }
  self.phase = OpenUpdatePhaseChecking;
  [_updater checkForUpdates];
}

- (void)download {
  if (_phase == OpenUpdatePhaseAvailable) {
    [self answer:SPUUserUpdateChoiceInstall];
  }
}

- (void)answer:(SPUUserUpdateChoice)choice {
  void (^reply)(SPUUserUpdateChoice) = _answer;
  _answer = nil;
  if (reply) {
    reply(choice);
  }
}

- (void)refuse {
  [NSUserDefaults.standardUserDefaults setObject:_item.versionString
                                          forKey:kRejected];
  NSLog(@"Refused update %@: its signature is not intact or not ours",
        _item.versionString);
  [self answer:SPUUserUpdateChoiceSkip];
  self.phase = OpenUpdatePhaseFailed;
}

// Runs the main run loop until `done`. Sparkle answers on the main queue.
- (void)waitUntil:(BOOL (^)(void))done {
  NSDate* limit = [NSDate dateWithTimeIntervalSinceNow:10];
  while (!done() && limit.timeIntervalSinceNow > 0) {
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, true);
  }
}

- (BOOL)prepareForExitWithRelaunch:(BOOL)relaunch {
  if (!_answer || _phase == OpenUpdatePhaseAvailable) {
    return NO;
  }
  // The update can wait for days in a cache folder that other programs clean.
  if (!IsStagedIntact(_item.versionString)) {
    [self refuse];
    [self waitUntil:^{
      return (BOOL)!self->_updater.sessionInProgress;
    }];
    return NO;
  }
  if (!relaunch) {
    return NO;  // The installer waits for the exit and then swaps.
  }
  [self answer:SPUUserUpdateChoiceInstall];
  [self waitUntil:^{
    return self->_handedOver;
  }];
  return _handedOver;
}

- (void)moveToApplications:(void (^)(NSURL*))done {
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    NSURL* copy = [self copyToApplications];
    dispatch_async(dispatch_get_main_queue(), ^{
      done(copy);
    });
  });
}

- (NSURL*)copyToApplications {
  NSFileManager* files = NSFileManager.defaultManager;
  NSURL* source = NSBundle.mainBundle.bundleURL;
  for (NSNumber* domain in @[ @(NSLocalDomainMask), @(NSUserDomainMask) ]) {
    NSURL* folder = [files URLForDirectory:NSApplicationDirectory
                                  inDomain:(NSSearchPathDomainMask)domain.unsignedLongValue
                         appropriateForURL:nil
                                    create:YES
                                     error:nil];
    if (!folder || access(folder.fileSystemRepresentation, W_OK) != 0) {
      continue;
    }
    NSURL* target = [folder URLByAppendingPathComponent:source.lastPathComponent];
    if ([files fileExistsAtPath:target.path]) {
      // Use our app if it is there and not older. Never touch another app.
      if (!IsIntact(target)) {
        return nil;
      }
      if (BuildAt(target).longLongValue >= Build(NSBundle.mainBundle).longLongValue) {
        return target;
      }
    }
    NSURL* temporary = [files URLForDirectory:NSItemReplacementDirectory
                                     inDomain:NSUserDomainMask
                            appropriateForURL:target
                                       create:YES
                                        error:nil];
    NSURL* copy = [temporary URLByAppendingPathComponent:source.lastPathComponent];
    BOOL moved = temporary && [files copyItemAtURL:source toURL:copy error:nil] &&
                 IsIntact(copy);
    if (moved) {
      // The person already opened this verified app. The copy keeps the
      // download mark, and with it macOS would run the copy from a random path.
      removexattr(copy.fileSystemRepresentation, "com.apple.quarantine",
                  XATTR_NOFOLLOW);
      for (NSURL* item in [files enumeratorAtURL:copy
                      includingPropertiesForKeys:nil
                                         options:0
                                    errorHandler:nil]) {
        removexattr(item.fileSystemRepresentation, "com.apple.quarantine",
                    XATTR_NOFOLLOW);
      }
      moved = [files fileExistsAtPath:target.path]
                  ? [files replaceItemAtURL:target
                              withItemAtURL:copy
                             backupItemName:nil
                                    options:0
                           resultingItemURL:nil
                                      error:nil]
                  : [files moveItemAtURL:copy toURL:target error:nil];
    }
    if (temporary) {
      [files removeItemAtURL:temporary error:nil];
    }
    return moved ? target : nil;
  }
  return nil;
}

#pragma mark SPUUpdaterDelegate

- (BOOL)updater:(SPUUpdater*)updater
    shouldDownloadReleaseNotesForUpdate:(SUAppcastItem*)item {
  return NO;
}

- (void)updater:(SPUUpdater*)updater
    didFinishUpdateCycleForUpdateCheck:(SPUUpdateCheck)check
                                 error:(NSError*)error {
  _asked = NO;
  _answer = nil;
  if (_phase == OpenUpdatePhaseDamaged) {
    return;
  }
  if (error.code == SUNoUpdateError) {
    [NSUserDefaults.standardUserDefaults setObject:NSDate.date
                                            forKey:kLastSuccess];
    self.phase = OpenUpdatePhaseUpToDate;
  } else if (error) {
    NSLog(@"Update check failed: %@", error);
    self.phase = IsOffline(error) ? OpenUpdatePhaseOffline : OpenUpdatePhaseFailed;
  } else if (_phase != OpenUpdatePhaseFailed) {
    self.phase = OpenUpdatePhaseIdle;
  }
}

#pragma mark SPUUserDriver

- (void)showUpdatePermissionRequest:(SPUUpdatePermissionRequest*)request
                              reply:(void (^)(SUUpdatePermissionResponse*))reply {
  // SUEnableAutomaticChecks in Info.plist already answers this.
  reply([[NSClassFromString(@"SUUpdatePermissionResponse") alloc]
      initWithAutomaticUpdateChecks:YES
                  sendSystemProfile:NO]);
}

- (void)showUserInitiatedUpdateCheckWithCancellation:(void (^)(void))cancel {
  _asked = YES;
  self.phase = OpenUpdatePhaseChecking;
}

- (void)showUpdateFoundWithAppcastItem:(SUAppcastItem*)item
                                 state:(SPUUserUpdateState*)state
                                 reply:(void (^)(SPUUserUpdateChoice))reply {
  _item = item;
  _answer = [reply copy];
  if (state.stage == SPUUserUpdateStageInstalling) {
    // An installer of an earlier run still waits for the exit.
    [self verifyThenWait];
  } else if (item.informationOnlyUpdate ||
             (!_asked && [item.versionString
                             isEqualToString:[NSUserDefaults.standardUserDefaults
                                                 stringForKey:kRejected]])) {
    [self answer:SPUUserUpdateChoiceDismiss];
  } else if (self.automatic) {
    [self answer:SPUUserUpdateChoiceInstall];
  } else {
    self.phase = OpenUpdatePhaseAvailable;
  }
}

- (void)showUpdateReleaseNotesWithDownloadData:(SPUDownloadData*)data {
}

- (void)showUpdateReleaseNotesFailedToDownloadWithError:(NSError*)error {
}

- (void)showUpdateNotFoundWithError:(NSError*)error
                    acknowledgement:(void (^)(void))acknowledge {
  acknowledge();
}

- (void)showUpdaterError:(NSError*)error
         acknowledgement:(void (^)(void))acknowledge {
  acknowledge();
}

- (void)showDownloadInitiatedWithCancellation:(void (^)(void))cancel {
  _expected = _received = 0;
  self.phase = OpenUpdatePhaseDownloading;
}

- (void)showDownloadDidReceiveExpectedContentLength:(uint64_t)length {
  _expected = length;
}

- (void)showDownloadDidReceiveDataOfLength:(uint64_t)length {
  const int before = self.progress;
  _received += length;
  if (self.progress != before) {
    self.phase = _phase;
  }
}

- (void)showDownloadDidStartExtractingUpdate {
  self.phase = OpenUpdatePhasePreparing;
}

- (void)showExtractionReceivedProgress:(double)progress {
}

- (void)showReadyToInstallAndRelaunch:(void (^)(SPUUserUpdateChoice))reply {
  _answer = [reply copy];
  [self verifyThenWait];
}

// Keeps Sparkle's question open. Its installer then swaps when the app exits.
- (void)verifyThenWait {
  self.phase = OpenUpdatePhasePreparing;
  NSString* build = _item.versionString;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
    const BOOL intact = IsStagedIntact(build);
    dispatch_async(dispatch_get_main_queue(), ^{
      if (!self->_answer) {
        return;
      }
      if (!intact) {
        [self refuse];
        return;
      }
      NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
      [defaults setObject:NSDate.date forKey:kLastSuccess];
      if (![[defaults dictionaryForKey:kReady][@"build"] isEqual:build]) {
        [defaults setObject:@{@"build" : build, @"since" : NSDate.date}
                     forKey:kReady];
      }
      self.phase = OpenUpdatePhaseReady;
    });
  });
}

- (void)showInstallingUpdateWithApplicationTerminated:(BOOL)terminated
                          retryTerminatingApplication:(void (^)(void))retry {
  _handedOver = YES;
}

- (void)showUpdateInstalledAndRelaunched:(BOOL)relaunched
                         acknowledgement:(void (^)(void))acknowledge {
  acknowledge();
}

- (void)dismissUpdateInstallation {
}

@end
