#ifndef OPEN_SITE_CONTROL_H_
#define OPEN_SITE_CONTROL_H_

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/values.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/view_tracker.h"

class BrowserWindowInterface;
namespace content {
class WebContents;
}
class Profile;
namespace tabs {
class TabInterface;
}
namespace views {
class WebView;
}

namespace open_desktop::site_control {

class SiteView;
bool DeveloperMode(Profile* profile, content::WebContents* contents);

class SiteControlController {
 public:
  DECLARE_USER_DATA(SiteControlController);

  explicit SiteControlController(BrowserWindowInterface* window);
  ~SiteControlController();

  static SiteControlController* From(BrowserWindowInterface* window);

  bool Open();
  bool OpenBoostEditor(const std::string& id);
  void ReadAnchor(base::OnceCallback<void(std::string)> reply);
  void OutsidePress(gfx::Point point);
  bool editing() const;
  views::WebView* overlay() const;
  bool Close();
  bool IsOpen() const;
  base::DictValue GetState() const;

  // Returns empty string on success, or an error code ("invalid_args",
  // "not_loaded", "rejected").
  static std::string SetPermission(tabs::TabInterface* tab,
                                   std::string_view permission,
                                   std::string_view state);
  // Returns {error_code, new_state}. error_code is empty on success.
  std::pair<std::string, std::string> TogglePermission(
      std::string_view permission);

 private:
  SiteView* surface() const;

  raw_ptr<BrowserWindowInterface> window_;
  mutable views::ViewTracker view_;
  ui::ScopedUnownedUserData<SiteControlController> registration_;
};

}  // namespace open_desktop::site_control

#endif  // OPEN_SITE_CONTROL_H_
