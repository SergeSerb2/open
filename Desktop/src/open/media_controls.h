#ifndef OPEN_MEDIA_CONTROLS_H_
#define OPEN_MEDIA_CONTROLS_H_

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/values.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
namespace tabs {
class TabInterface;
}

namespace open_desktop::media_controls {

inline constexpr char kMediaControlsEnabledPref[] =
    "open.media.controls_enabled";

class MediaControlsController : public TabStripModelObserver {
 public:
  DECLARE_USER_DATA(MediaControlsController);

  explicit MediaControlsController(BrowserWindowInterface* window);
  ~MediaControlsController() override;

  static MediaControlsController* From(BrowserWindowInterface* window);

  base::DictValue GetState() const;
  // Returns empty string on success, or an error code ("no_such_element",
  // "invalid_args").
  std::string RunAction(tabs::TabInterface* tab, std::string_view action);

  bool controls_enabled() const { return controls_enabled_; }
  uint64_t NextOrderSeq() { return ++next_order_seq_; }
  BrowserWindowInterface* window() const { return window_; }

 private:
  class TabWatcher;

  void OnEnabledPrefChanged();
  void AttachTab(tabs::TabInterface* tab);
  void DetachTab(tabs::TabInterface* tab);
  void HandleActiveTabChanged(tabs::TabInterface* active_tab);

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;

  raw_ptr<BrowserWindowInterface> window_;
  bool controls_enabled_ = true;
  uint64_t next_order_seq_ = 0;
  PrefChangeRegistrar pref_registrar_;
  std::map<tabs::TabInterface*, std::unique_ptr<TabWatcher>> watchers_;
  ui::ScopedUnownedUserData<MediaControlsController> registration_;
};

}  // namespace open_desktop::media_controls

#endif  // OPEN_MEDIA_CONTROLS_H_
