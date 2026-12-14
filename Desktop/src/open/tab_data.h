#ifndef OPEN_TAB_DATA_H_
#define OPEN_TAB_DATA_H_

#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
class TabStripModel;
namespace content {
class WebContents;
}
namespace tabs {
class TabInterface;
}

namespace open_desktop {

using OpenTabId = base::Uuid;
inline constexpr char kTabKey[] = "open.tab";
inline constexpr char kWindowKey[] = "open.window";
enum class TabKind { kNormal, kPinned, kEssential };

struct Space {
  std::string id;
  std::string name;
  std::optional<std::string> icon;
  std::string last_tab;
};

struct Folder {
  std::string id;
  std::string space;
  std::string name;
  std::optional<std::string> parent;
  bool collapsed = false;
  // Tabs revealed by selection stay under the collapsed header when focus
  // moves away. This is window presentation state.
  base::flat_set<std::string> revealed;
};

// Owned by the window's TabStripServiceFeature, independent of WebUI lifetime.
class WindowSpaces {
 public:
  DECLARE_USER_DATA(WindowSpaces);
  explicit WindowSpaces(ui::UnownedUserDataHost& host);
  ~WindowSpaces();
  static WindowSpaces& From(BrowserWindowInterface* window);

  const std::vector<Space>& all() const { return spaces_; }
  const std::string& active() const { return active_; }
  Space* Find(const std::string& id);
  std::string Create(BrowserWindowInterface* window,
                     std::string name,
                     std::optional<std::string> icon);
  void Rename(BrowserWindowInterface* window, Space& space, std::string name);
  void SelectEmpty(const Space& space) { active_ = space.id; }
  int ConstrainIndex(TabStripModel& strip,
                     tabs::TabInterface* tab,
                     int index,
                     int moving = -1) const;
  void Selected(tabs::TabInterface* tab);
  void Save(BrowserWindowInterface* window);
  std::string Serialize() const;
  void BeginRestore(BrowserWindowInterface* window, const std::string& data);
  void FinishRestore(BrowserWindowInterface* window);
  const std::vector<Folder>& folders() const { return folders_; }
  const Folder* FindFolder(const std::string& id) const;
  bool Contains(const Folder& folder, const tabs::TabInterface* tab) const;
  size_t FolderLevel(const Folder& folder) const;
  std::string CreateFolder(BrowserWindowInterface* window,
                           const std::string& space,
                           std::string name,
                           const Folder* parent);
  void RenameFolder(BrowserWindowInterface* window,
                    const std::string& id,
                    std::string name);
  void SetFolderCollapsed(BrowserWindowInterface* window,
                          const std::string& id,
                          bool collapsed);
  void ForgetRevealedTab(const tabs::TabInterface* tab);
  base::CallbackListSubscription Observe(base::RepeatingClosure callback);

 private:
  Folder* FindMutableFolder(const std::string& id);
  void Restore(const std::string& data);
  void RestoreFolders(BrowserWindowInterface* window);
  void SaveFolders(BrowserWindowInterface* window, const std::string& space);
  void RevealSelectedTab(tabs::TabInterface* tab, bool expand_if_all_revealed);

  std::vector<Space> spaces_;
  std::vector<Folder> folders_;
  std::string active_;
  bool restoring_ = false;
  base::RepeatingClosureList changed_;
  ui::ScopedUnownedUserData<WindowSpaces> registration_;
};

// Owned by TabModel's TabFeatures, independent of the current WebContents.
class OpenTabData {
 public:
  DECLARE_USER_DATA(OpenTabData);

  explicit OpenTabData(tabs::TabInterface& tab);
  ~OpenTabData();
  static OpenTabData& From(tabs::TabInterface* tab);
  static const OpenTabData& From(const tabs::TabInterface* tab);
  static tabs::TabInterface* Find(const std::string& id);
  static void StageRestore(content::WebContents* contents,
                           const std::string& data);
  static std::string Id(const tabs::TabInterface* tab);
  static std::string Id(content::WebContents* contents);
  static std::string Serialize(content::WebContents* contents);
  base::TimeTicks last_selected() const { return last_selected_; }
  void PrepareForInsertion(WindowSpaces& spaces);
  TabKind kind() const { return kind_; }
  const std::string& space() const { return space_; }
  const std::optional<std::string>& folder() const { return folder_; }
  const auto& pinned_entry() const { return pinned_entry_; }
  bool Visible(const std::string& active) const;
  bool Changed(const GURL& url) const;
  void SetKind(tabs::TabInterface* tab, TabKind kind);
  void Move(tabs::TabInterface* tab, const std::string& space);
  void SetFolder(tabs::TabInterface* tab, const Folder* folder);

 private:
  void Save(tabs::TabInterface* tab);
  void OnPinned(tabs::TabInterface* tab, bool pinned);

  OpenTabId id_;
  // Background tabs have a WebContents creation time but no selection time.
  base::TimeTicks last_selected_;
  TabKind kind_ = TabKind::kNormal;
  std::string space_;
  std::optional<std::string> folder_;
  std::optional<sessions::SerializedNavigationEntry> pinned_entry_;
  base::CallbackListSubscription activated_;
  base::CallbackListSubscription pinned_;
  ui::ScopedUnownedUserData<OpenTabData> registration_;
};

}  // namespace open_desktop

#endif  // OPEN_TAB_DATA_H_
