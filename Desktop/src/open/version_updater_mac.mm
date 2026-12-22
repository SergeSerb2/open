#include "chrome/browser/ui/webui/help/version_updater.h"

#include <memory>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#import "open/updater_sparkle.h"
#include "open/updates.h"

namespace {

// Shows the phase of the one updater. It keeps no state of its own.
class SparkleVersionUpdater : public VersionUpdater {
 public:
  SparkleVersionUpdater() = default;
  ~SparkleVersionUpdater() override = default;

  void CheckForUpdate(StatusCallback status, PromoteCallback) override {
    open_desktop::updates::Start();
    status_ = std::move(status);
    subscription_ = open_desktop::updates::Observe(base::BindRepeating(
        &SparkleVersionUpdater::Report, base::Unretained(this)));
    [OpenUpdater.shared check];
    Report();
  }

  void PromoteUpdater() override {}

 private:
  void Report() {
    OpenUpdater* updater = OpenUpdater.shared;
    int progress = 0;
    std::string message;
    Status status = CHECKING;
    switch (updater.phase) {
      case OpenUpdatePhaseOff:
        status = DISABLED;
        break;
      case OpenUpdatePhaseIdle:
      case OpenUpdatePhaseChecking:
        break;
      case OpenUpdatePhaseAvailable:
        status = DEFERRED;
        break;
      case OpenUpdatePhaseDownloading:
        status = UPDATING;
        progress = updater.progress;
        break;
      case OpenUpdatePhasePreparing:
        status = UPDATING;
        progress = -1;
        break;
      case OpenUpdatePhaseReady:
        status = NEARLY_UPDATED;
        break;
      case OpenUpdatePhaseUpToDate:
        status = UPDATED;
        break;
      case OpenUpdatePhaseOffline:
        status = FAILED_OFFLINE;
        break;
      case OpenUpdatePhaseFailed:
        status = FAILED;
        break;
      case OpenUpdatePhaseNeedsMove:
        status = NEED_PERMISSION_TO_UPDATE;
        message = "Open Desktop cannot update from this folder";
        break;
      case OpenUpdatePhaseDamaged:
        status = FAILED_DOWNLOAD;
        message = "This copy of Open Desktop is damaged";
        break;
    }
    status_.Run(status, progress, /*rollback=*/false, /*powerwash=*/false,
                base::SysNSStringToUTF8(updater.version), /*update_size=*/0,
                base::UTF8ToUTF16(message));
  }

  StatusCallback status_;
  base::CallbackListSubscription subscription_;
};

}  // namespace

std::unique_ptr<VersionUpdater> VersionUpdater::Create(content::WebContents*) {
  return std::make_unique<SparkleVersionUpdater>();
}
