#ifndef OPEN_SIDEBAR_IMPORT_H_
#define OPEN_SIDEBAR_IMPORT_H_

#include "base/values.h"
#include "open/tab_actions.h"

namespace open_desktop {

// Input to the same unloaded navigation path for migration, shares and sync.
struct ImportedTab {
  GURL url;
  std::string title;
  std::string space;
  TabKind kind = TabKind::kPinned;
  std::string container;
  std::string folder;
  std::string custom_title;
  std::string id = base::Uuid::GenerateRandomV4().AsLowercaseString();
};

tabs::TabInterface* InsertUnloaded(BrowserWindowInterface* window,
                                   const ImportedTab& item);
std::optional<base::DictValue> ImportBookmarks(BrowserWindowInterface* window,
                                               const base::ListValue& tree);
base::DictValue ImportArcSidebar(BrowserWindowInterface* window,
                                 const base::DictValue& document,
                                 const std::string* profile);
}  // namespace open_desktop
#endif
