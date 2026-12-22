#include "open/low_power.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/power_monitor/power_monitor.h"

namespace open_desktop {

LowPower::LowPower(base::RepeatingClosure changed)
    : changed_(std::move(changed)) {
  base::PowerMonitor::GetInstance()->AddPowerStateObserver(this);
#if BUILDFLAG(IS_MAC)
  mac_changes_ = ObserveMacLowPower(base::BindRepeating(
      &LowPower::OnPowerSaverModeChange, weak_.GetWeakPtr(), true));
#endif
}

LowPower::~LowPower() {
  base::PowerMonitor::GetInstance()->RemovePowerStateObserver(this);
}

bool LowPower::on() const {
#if BUILDFLAG(IS_MAC)
  return IsMacLowPower();
#else
  return base::PowerMonitor::GetInstance()->IsPowerSaverModeEnabled();
#endif
}

void LowPower::OnPowerSaverModeChange(bool enabled) {
  changed_.Run();
}

}  // namespace open_desktop
