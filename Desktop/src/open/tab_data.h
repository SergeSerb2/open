#ifndef OPEN_TAB_DATA_H_
#define OPEN_TAB_DATA_H_

#include <string>

#include "base/uuid.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace content {
class WebContents;
}
namespace tabs {
class TabInterface;
}

namespace open_desktop {

using OpenTabId = base::Uuid;
inline constexpr char kTabKey[] = "open.tab";

// Owned by TabModel's TabFeatures, independent of the current WebContents.
class OpenTabData {
 public:
  DECLARE_USER_DATA(OpenTabData);

  explicit OpenTabData(tabs::TabInterface& tab);
  ~OpenTabData();
  static tabs::TabInterface* Find(const std::string& id);
  static void StageRestore(content::WebContents* contents,
                           const std::string& id);
  static std::string Id(const tabs::TabInterface* tab);
  static std::string Id(content::WebContents* contents);

 private:
  const OpenTabId id_;
  ui::ScopedUnownedUserData<OpenTabData> registration_;
};

}  // namespace open_desktop

#endif  // OPEN_TAB_DATA_H_
