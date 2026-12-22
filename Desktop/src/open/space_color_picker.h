#ifndef OPEN_SPACE_COLOR_PICKER_H_
#define OPEN_SPACE_COLOR_PICKER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "open/overlays.mojom.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/view_tracker.h"

class BrowserView;

namespace views {
class WebView;
}

namespace open_desktop {

// Owns the on-demand Space color picker popover for one browser window.
class SpaceColorPickerHost {
 public:
  explicit SpaceColorPickerHost(BrowserView* owner);
  SpaceColorPickerHost(const SpaceColorPickerHost&) = delete;
  SpaceColorPickerHost& operator=(const SpaceColorPickerHost&) = delete;
  ~SpaceColorPickerHost();

  bool Open(const std::string& space_id,
            std::optional<gfx::Point> anchor_in_browser);
  bool IsOpen() const;
  views::WebView* overlay() const;

  void OutsidePress(gfx::Point point);
  void CommitAndClose();
  void Cancel();
  void Relayout();

 private:
  class PickerView;

  PickerView* surface() const;
  mojom::SpaceColorModelPtr BuildModel() const;
  gfx::Point ComputeAnchor() const;
  std::string BuildThemeJson(
      const std::vector<mojom::SpaceColorStopPtr>& colors,
      double opacity,
      double texture) const;
  void Preview(const std::vector<mojom::SpaceColorStopPtr>& colors,
               double opacity,
               double texture);
  void Save(const std::vector<mojom::SpaceColorStopPtr>& colors,
            double opacity,
            double texture);
  void FlushSave();
  void OnSpacesChanged();
  void CloseView();

  raw_ptr<BrowserView> owner_;
  views::ViewTracker view_;
  std::string space_id_;
  std::string original_theme_json_;
  std::string current_theme_json_;
  std::string last_persisted_theme_json_;
  std::optional<gfx::Point> explicit_anchor_;
  bool dirty_ = false;
  bool saved_any_ = false;
  base::TimeTicks last_save_;
  base::OneShotTimer save_timer_;
  base::CallbackListSubscription spaces_sub_;
};

}  // namespace open_desktop

#endif  // OPEN_SPACE_COLOR_PICKER_H_
