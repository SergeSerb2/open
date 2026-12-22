#ifndef OPEN_MEDIA_CONTROLS_H_
#define OPEN_MEDIA_CONTROLS_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/values.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
namespace content {
class WebContents;
}
namespace tabs {
class TabInterface;
}

namespace open_desktop::media_controls {

inline constexpr char kMediaControlsEnabledPref[] =
    "open.media.controls_enabled";
inline constexpr char kAutoPipEnabledPref[] = "open.media.auto_pip";

struct CardSnapshot {
  CardSnapshot();
  CardSnapshot(const CardSnapshot&);
  CardSnapshot(CardSnapshot&&);
  CardSnapshot& operator=(const CardSnapshot&);
  CardSnapshot& operator=(CardSnapshot&&);
  ~CardSnapshot();

  std::string tab_id;
  std::string title;
  std::string artist;
  std::optional<std::string> favicon_url;
  bool playing = false;
  bool muted = false;
  bool visible = false;
  bool sharing = false;
  bool can_pip = false;
  bool in_pip = false;
  bool can_play_pause = false;
  bool can_prev = false;
  bool can_next = false;
  bool can_seek = false;
  bool has_position = false;
  double position = 0.0;
  double duration = 0.0;
  double playback_rate = 1.0;
  bool has_mic = false;
  bool has_camera = false;
  bool can_mute_mic = false;
  bool can_mute_camera = false;
  bool mic_muted = false;
  bool camera_muted = false;
  int index = 0;
};

class MediaControlsController : public TabStripModelObserver {
 public:
  DECLARE_USER_DATA(MediaControlsController);

  explicit MediaControlsController(BrowserWindowInterface* window);
  ~MediaControlsController() override;

  static MediaControlsController* From(BrowserWindowInterface* window);

  base::CallbackListSubscription Observe(base::RepeatingClosure callback);
  void NotifyChanged();

  base::DictValue GetState() const;
  std::vector<CardSnapshot> GetCards(bool* out_bar_visible = nullptr) const;

  // Returns empty string on success, or an error code ("no_such_element",
  // "invalid_args").
  std::string RunAction(tabs::TabInterface* tab, std::string_view action);
  std::string SeekTo(tabs::TabInterface* tab, double position_seconds);

  bool controls_enabled() const { return controls_enabled_; }
  uint64_t NextOrderSeq() { return ++next_order_seq_; }
  BrowserWindowInterface* window() const { return window_; }

 private:
  class SharingObserver;
  class TabWatcher;

  void OnEnabledPrefChanged();
  void AttachTab(tabs::TabInterface* tab);
  void DetachTab(tabs::TabInterface* tab);
  void HandleActiveTabChanged(tabs::TabInterface* active_tab);
  void RefreshSharingFor(content::WebContents* web_contents);

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;

  raw_ptr<BrowserWindowInterface> window_;
  bool controls_enabled_ = true;
  uint64_t next_order_seq_ = 0;
  PrefChangeRegistrar pref_registrar_;
  base::RepeatingClosureList changed_;
  std::unique_ptr<SharingObserver> sharing_observer_;
  std::map<tabs::TabInterface*, std::unique_ptr<TabWatcher>> watchers_;
  ui::ScopedUnownedUserData<MediaControlsController> registration_;
};

}  // namespace open_desktop::media_controls

#endif  // OPEN_MEDIA_CONTROLS_H_
