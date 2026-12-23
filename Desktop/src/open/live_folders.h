#ifndef OPEN_LIVE_FOLDERS_H_
#define OPEN_LIVE_FOLDERS_H_

#include <cstdint>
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

struct FolderMetadata {
  FolderMetadata();
  FolderMetadata(const FolderMetadata&);
  FolderMetadata(FolderMetadata&&);
  FolderMetadata& operator=(const FolderMetadata&);
  FolderMetadata& operator=(FolderMetadata&&);
  ~FolderMetadata();

  std::string type;
  std::string url;
  std::optional<std::string> icon;
  std::optional<std::string> error;
  bool loading = false;
  int64_t last_fetched_ms = 0;
  int64_t interval_ms = 30 * 60 * 1000;
  int max_items = 10;
  int64_t time_range_ms = 0;
};

void Initialize(Profile* profile);
std::string Create(BrowserWindowInterface* window,
                   const std::string& type,
                   const GURL& url,
                   std::string name);
std::optional<base::DictValue> Get(const std::string& folder_id);
std::optional<FolderMetadata> GetMetadata(Profile* profile,
                                          const std::string& folder_id);
std::optional<std::string> GetItemSublabel(
    Profile* profile,
    const std::string& composite_item_id);
bool HasPullRequests(Profile* profile);
bool Exists(const std::string& folder_id);
bool Refresh(const std::string& folder_id,
             base::OnceCallback<void(bool)> done);
bool UpdateOptions(const std::string& folder_id,
                   std::optional<GURL> url,
                   std::optional<int64_t> interval_ms,
                   std::optional<int> max_items,
                   std::optional<int64_t> time_range_ms);
bool RetryErrorAction(BrowserWindowInterface* window,
                      const std::string& folder_id);
bool DeleteFolder(BrowserWindowInterface* window, const std::string& folder_id);
void RecordDismissal(Profile* profile, const std::string& composite_item_id);
void OnFolderDeleted(Profile* profile, const std::string& folder_id);
// Runs the fetches that were due in the Spaces while they were locked.
void OnSpacesUnlocked(Profile* profile);
// Refreshes the signed-out GitHub folders of a container.
void OnGitHubSignIn(Profile* profile, const std::string& container);

}  // namespace open_desktop::live_folders

#endif  // OPEN_LIVE_FOLDERS_H_
