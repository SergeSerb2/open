#ifndef OPEN_LOW_POWER_H_
#define OPEN_LOW_POWER_H_

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/power_monitor/power_observer.h"
#include "build/build_config.h"

namespace open_desktop {

// Whether the computer saves energy: Low Power Mode on a Mac, the power saver
// profile on the other systems.
class LowPower : public base::PowerStateObserver {
 public:
  explicit LowPower(base::RepeatingClosure changed);
  LowPower(const LowPower&) = delete;
  LowPower& operator=(const LowPower&) = delete;
  ~LowPower() override;

  bool on() const;

 private:
  void OnBatteryPowerStatusChange(BatteryPowerStatus status) override {}
  void OnPowerSaverModeChange(bool enabled) override;

  base::RepeatingClosure changed_;
#if BUILDFLAG(IS_MAC)
  base::ScopedClosureRunner mac_changes_;
  // The system can still tell about a change after this has gone.
  base::WeakPtrFactory<LowPower> weak_{this};
#endif
};

#if BUILDFLAG(IS_MAC)
// Chromium's monitor does not know the mode of a Mac.
bool IsMacLowPower();
base::ScopedClosureRunner ObserveMacLowPower(base::RepeatingClosure changed);
#endif

}  // namespace open_desktop

#endif  // OPEN_LOW_POWER_H_
