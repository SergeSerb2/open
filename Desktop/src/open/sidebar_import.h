#ifndef OPEN_SIDEBAR_IMPORT_H_
#define OPEN_SIDEBAR_IMPORT_H_

#include "base/values.h"
#include "open/tab_actions.h"

namespace open_desktop {

inline constexpr size_t kMaxImportBytes = 25 * 1024 * 1024;
bool FitsImportBudget(const base::DictValue& document);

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

std::unique_ptr<content::WebContents> MakeUnloaded(
    BrowserWindowInterface* window,
    const ImportedTab& item);
tabs::TabInterface* InsertUnloaded(BrowserWindowInterface* window,
                                   const ImportedTab& item);
// `record` is an OpenTabData::Record().
tabs::TabInterface* InsertRecord(BrowserWindowInterface* window,
                                 std::unique_ptr<content::WebContents> contents,
                                 const base::DictValue& record);
std::optional<base::DictValue> ImportBookmarks(BrowserWindowInterface* window,
                                               const base::ListValue& tree);
std::optional<base::DictValue> ImportArcSidebar(BrowserWindowInterface* window,
                                                const base::DictValue& document,
                                                const std::string* profile);
}  // namespace open_desktop
#endif
