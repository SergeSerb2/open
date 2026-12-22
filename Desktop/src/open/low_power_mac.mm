#import <Foundation/Foundation.h>

#include "base/functional/bind.h"
#include "open/low_power.h"

namespace open_desktop {

bool IsMacLowPower() {
  return NSProcessInfo.processInfo.lowPowerModeEnabled;
}

base::ScopedClosureRunner ObserveMacLowPower(base::RepeatingClosure changed) {
  NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
  // The system posts this on a thread of its own.
  id observer = [center
      addObserverForName:NSProcessInfoPowerStateDidChangeNotification
                  object:nil
                   queue:NSOperationQueue.mainQueue
              usingBlock:^(NSNotification* event) {
                changed.Run();
              }];
  return base::ScopedClosureRunner(base::BindOnce(^{
    [center removeObserver:observer];
  }));
}

}  // namespace open_desktop
