#ifndef OPEN_LIVE_FOLDERS_H_
#define OPEN_LIVE_FOLDERS_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/functional/callback.h"
#include "base/values.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class Profile;

namespace open_desktop::live_folders {

inline constexpr char kLiveFoldersPref[] = "open.live_folders";

void Initialize(Profile* profile);
std::string Create(BrowserWindowInterface* window,
                   const std::string& type,
                   const GURL& url,
                   std::string name);
std::optional<base::DictValue> Get(const std::string& folder_id);
bool Exists(const std::string& folder_id);
bool Refresh(const std::string& folder_id,
             base::OnceCallback<void(bool)> done);
void RecordDismissal(Profile* profile, const std::string& composite_item_id);
void OnFolderDeleted(Profile* profile, const std::string& folder_id);

}  // namespace open_desktop::live_folders

#endif  // OPEN_LIVE_FOLDERS_H_
