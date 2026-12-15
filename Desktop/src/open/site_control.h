#ifndef OPEN_SITE_CONTROL_H_
#define OPEN_SITE_CONTROL_H_

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/values.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
namespace tabs {
class TabInterface;
}
namespace views {
class Widget;
}

namespace open_desktop::site_control {

class SiteControlController {
 public:
  DECLARE_USER_DATA(SiteControlController);

  explicit SiteControlController(BrowserWindowInterface* window);
  ~SiteControlController();

  static SiteControlController* From(BrowserWindowInterface* window);

  bool Open();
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
  class BubbleView;

  void OnBubbleClosed();
  void RefreshBubble();

  raw_ptr<BrowserWindowInterface> window_;
  std::unique_ptr<BubbleView> bubble_view_;
  std::unique_ptr<views::Widget> bubble_widget_;
  ui::ScopedUnownedUserData<SiteControlController> registration_;
};

}  // namespace open_desktop::site_control

#endif  // OPEN_SITE_CONTROL_H_
