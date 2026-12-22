#ifndef OPEN_UPDATER_SPARKLE_H_
#define OPEN_UPDATER_SPARKLE_H_

#import <Foundation/Foundation.h>

// The macOS updater without any Chromium code, so that
// Desktop/tests/updater can compile this same file into a small app and run it.
// Main thread only.

typedef NS_ENUM(NSInteger, OpenUpdatePhase) {
  OpenUpdatePhaseOff,          // An unpackaged or ad-hoc signed build.
  OpenUpdatePhaseIdle,
  OpenUpdatePhaseChecking,
  OpenUpdatePhaseAvailable,    // Found while automatic updates are off.
  OpenUpdatePhaseDownloading,
  OpenUpdatePhasePreparing,    // Unpacking and verifying.
  OpenUpdatePhaseReady,        // Installs when the app exits.
  OpenUpdatePhaseUpToDate,
  OpenUpdatePhaseOffline,
  OpenUpdatePhaseFailed,
  OpenUpdatePhaseNeedsMove,    // A disk image, read-only or translocated path.
  OpenUpdatePhaseDamaged,      // The installed app fails its own signature.
};

@interface OpenUpdater : NSObject

@property(class, readonly) OpenUpdater* shared;

@property(readonly) OpenUpdatePhase phase;
@property(readonly) int progress;                 // Percent of the download.
@property(readonly) NSString* version;            // Of the found update, or nil.
@property(readonly) NSURL* releaseNotes;          // Of the found update, or nil.
@property(readonly) BOOL security;                // The feed marks it critical.
@property(readonly) NSDate* readySince;           // When this update got ready.
@property(readonly) NSDate* lastSuccess;          // Of a check, or the first start.
@property BOOL automatic;
@property(copy) void (^changed)(void);

// Starts the updater and the first check. Later calls do nothing.
- (void)start;
// Checks because the person asked. A running or finished update stays.
- (void)check;
// Downloads the update of OpenUpdatePhaseAvailable.
- (void)download;

// Call when nothing can stop the exit any more. Verifies the waiting update
// again and drops it if it changed. With `relaunch`, returns YES when Sparkle
// took over the relaunch, so that the caller must not start the app itself.
- (BOOL)prepareForExitWithRelaunch:(BOOL)relaunch;

// Copies this app to the Applications folder. `done` gets the copy, or nil.
- (void)moveToApplications:(void (^)(NSURL* app))done;

@end

#endif  // OPEN_UPDATER_SPARKLE_H_
