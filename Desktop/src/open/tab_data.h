#ifndef OPEN_TAB_DATA_H_
#define OPEN_TAB_DATA_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/uuid.h"
#include "base/values.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "content/public/browser/storage_partition_config.h"
#include "open/sidebar_file.h"
#include "open/space_lock.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class Profile;
class TabStripModel;

namespace content {
class BrowserContext;
class SiteInstance;
class WebContents;
}  // namespace content
namespace tabs {
class TabInterface;
}

namespace open_desktop {

using OpenTabId = base::Uuid;
// The click modifier for Peek besides Shift. The key keeps its first name, so
// that a stored choice stays valid.
inline constexpr char kGlanceModifier[] = "open.glance.activation_modifiers";
inline constexpr char kPreview[] = "glance";
inline constexpr char kTabKey[] = "open.tab";
inline constexpr char kWindowKey[] = "open.window";
inline constexpr char kContainersPref[] = "open.containers";
inline constexpr char kContainersMetaPref[] = "open.containers_meta";
inline constexpr char kContainersEnabledPref[] = "open.containers_enabled";
inline constexpr char kSeparateEssentialsPref[] =
    "open.spaces.separate_essentials";
inline constexpr char kContainerPartitionDomain[] = "opencontainer";
enum class TabKind { kNormal, kPinned, kEssential };

// The time that decides when an unused tab goes to the Archive. Wall-clock
// time, so it runs while Open is closed. Tests can move it forward.
base::Time UseClock();
void AdvanceUseClock(base::TimeDelta delta);

struct ContainerInfo {
  std::string id;
  std::string name;
  std::string color;
  std::string icon;
  int tab_count = 0;
};

bool HasContainer(Profile* profile, const std::string& id);
std::string CreateContainer(Profile* profile, std::string name);
std::string CreateContainer(Profile* profile,
                            std::string name,
                            std::string color,
                            std::string icon);
bool UpdateContainer(Profile* profile,
                     const std::string& id,
                     std::string name,
                     std::string color,
                     std::string icon);
bool DeleteContainer(Profile* profile, const std::string& id);
bool ReorderContainers(Profile* profile,
                       const std::vector<std::string>& ordered_ids);
int CountContainerTabs(Profile* profile, const std::string& id);
std::vector<std::string> ContainerTabIds(Profile* profile,
                                         const std::string& id);
void CloseContainerTabs(Profile* profile, const std::string& id);
std::vector<ContainerInfo> ListContainers(Profile* profile);
content::StoragePartitionConfig ContainerStoragePartitionConfig(
    content::BrowserContext* context,
    const std::string& container_id);
scoped_refptr<content::SiteInstance> CreateContainerSiteInstance(
    content::BrowserContext* context,
    const GURL& url,
    const std::string& container_id);

struct Space {
  std::string id;
  std::string name;
  std::optional<std::string> icon;
  std::string last_tab;
  std::string container;
  std::string theme_json = {};
};

struct Folder {
  std::string id;
  std::string space;
  std::string name;
  std::optional<std::string> parent;
  bool collapsed = false;
  bool is_live_folder = false;
  // Tabs revealed by selection stay under the collapsed header when focus
  // moves away. This is window presentation state.
  base::flat_set<std::string> revealed;
};

// Owned by the window's TabStripServiceFeature, independent of WebUI lifetime.
// The window frame's color, a step between the themes of two Spaces. The
// sidebar pager sets it. Until then the frame shows the active Space.
struct FrameBlend {
  std::string from;
  std::string to;
  double progress = 0;
  base::RepeatingClosureList changed;
};

class WindowSpaces {
 public:
  DECLARE_USER_DATA(WindowSpaces);
  explicit WindowSpaces(ui::UnownedUserDataHost& host);
  ~WindowSpaces();
  static WindowSpaces& From(BrowserWindowInterface* window);
  static WindowSpaces* MaybeFrom(BrowserWindowInterface* window);

  const std::vector<Space>& all() const { return spaces_; }
  const std::string& active() const { return active_; }
  SpaceLock* lock() const { return lock_.get(); }
  bool Locked(const std::string& id) const {
    return lock_ && lock_->Locked(id);
  }
  bool HasLockedSpace() const;
  WindowLockState lock_state;
  FrameBlend frame_blend;
  bool restoring() const { return restoring_; }
  bool restoring_blank() const { return restoring_blank_; }
  bool crash_hold() const { return crash_hold_; }
  const std::string& crash_hold_tab() const { return crash_hold_tab_; }
  void SetCrashHoldTab(std::string id) { crash_hold_tab_ = std::move(id); }
  void ClearCrashHold() {
    crash_hold_ = false;
    crash_hold_tab_.clear();
  }
  bool synced() const { return synced_; }
  bool separate_essentials() const { return separate_essentials_; }
  void SetSeparateEssentials(bool separate);
  void Initialize(BrowserWindowInterface* window,
                  bool synced,
                  base::RepeatingCallback<void(BrowserWindowInterface*)> focus);
  std::vector<BrowserWindowInterface*> Peers(
      BrowserWindowInterface* window) const;
  void NotifyPeers(BrowserWindowInterface* window) const;
  bool little() const { return little_; }
  void MarkLittle() { little_ = true; }
  std::unique_ptr<base::SupportsUserData::Data> site_features;
  base::CallbackListSubscription site_features_close;
  std::string calendar_anchor;
  std::string last_calendar_tab;
  std::map<std::string, std::string> calendar_states;
  bool urlbar_only() const { return urlbar_only_; }
  void set_urlbar_only(bool value) { urlbar_only_ = value; }
  void NotifyChanged() { changed_.Notify(); }
  const std::string& placeholder_tab() const { return placeholder_tab_; }
  void SetPlaceholder(BrowserWindowInterface* window, std::string tab_id);
  void ClearPlaceholder(BrowserWindowInterface* window);
  Space* Find(const std::string& id);
  std::string Create(
      BrowserWindowInterface* window,
      std::string name,
      std::optional<std::string> icon,
      std::string container = {},
      std::string id = base::Uuid::GenerateRandomV4().AsLowercaseString());
  void Rename(BrowserWindowInterface* window, Space& space, std::string name);
  void RemoveSpace(BrowserWindowInterface* window, const std::string& id);
  void ClearContainer(BrowserWindowInterface* window,
                      const std::string& container_id);
  // True for a window that shares its sidebar with the other synced windows.
  bool Shares(BrowserWindowInterface* window) const;
  // The last settled sidebar order. See ArrangeIds() in sidebar_store.h.
  std::vector<std::string>& Order(BrowserWindowInterface* window);
  // Shows the stored Spaces and folders in a window that has no peers.
  void Adopt(BrowserWindowInterface* window, const base::DictValue& document);
  // Adds the stored Spaces and folders that this window and its peers lack.
  void AdoptNew(BrowserWindowInterface* window,
                const base::DictValue& document);
  void ReorderSpaces(BrowserWindowInterface* window,
                     const std::vector<std::string>& ordered_ids);
  void UngroupFolder(BrowserWindowInterface* window, const std::string& id);
  void UpdateSpace(BrowserWindowInterface* window, const Space& space);
  // Updates a Space's theme in memory for live preview without saving to disk.
  void PreviewSpaceTheme(BrowserWindowInterface* window,
                         const std::string& id,
                         const std::string& theme_json);
  void ShowSplitLimit();
  base::CallbackListSubscription ObserveSplitLimit(
      base::RepeatingClosure callback);
  // The sidebar page has the selection, so it answers the keyboard commands
  // that move the selected tabs one place.
  void MoveSelected(bool down) { move_selected_callbacks_.Notify(down); }
  base::CallbackListSubscription ObserveMoveSelected(
      base::RepeatingCallback<void(bool)> callback) {
    return move_selected_callbacks_.Add(std::move(callback));
  }
  bool transferring() const { return transferring_; }
  bool closing() const { return closing_; }
  void BeginClose() { closing_ = true; }
  base::AutoReset<bool> BeginTransfer() {
    return base::AutoReset<bool>(&transferring_, true);
  }
  // The order is final while this lives. ConstrainIndex() allows every move.
  base::AutoReset<bool> BeginArrange() {
    return base::AutoReset<bool>(&arranging_, true);
  }
  // Input and the page's model updates travel on different pipes.
  void AwaitSidebar(std::string action, base::OnceCallback<void(bool)> done);
  uint32_t requested_revision() const {
    return sidebar_wait_ && sidebar_action_.empty() ? revision_ : 0;
  }
  void SidebarRendered(uint32_t revision);
  void SidebarActed(const std::string& id);
  // The same transient contents can stand in for an ordinary empty Space or
  // conceal a locked one. Only the former is a saved empty selection.
  void SelectEmpty(const Space& space) {
    active_ = space.id;
    empty_selection_ = !Locked(active_);
    ClearCrashHold();
  }
  bool empty_selection() const { return empty_selection_; }
  // An Essential shows in many Spaces, so selecting it does not say which.
  void SelectEssentialIn(const Space& space) { active_ = space.id; }
  // Call before tabs close. When the last tab that shows in this Space goes and
  // the window has other tabs, the window stays in the Space without a tab.
  // Returns true if the strip must first add the blank that shows this. Only
  // the strip can, because it can be inside a guarded close.
  bool KeepSpace(BrowserWindowInterface* window,
                 const std::vector<tabs::TabInterface*>& leaving);
  void EnsureBlank(BrowserWindowInterface* window, bool select);
  void DiscardUnusedBlank(BrowserWindowInterface* window);
  base::AutoReset<std::string> SetInsertionSpace(const std::string& id) {
    return base::AutoReset<std::string>(&insertion_space_, id);
  }
  std::string TakeInsertionSpace();
  int ConstrainIndex(TabStripModel& strip,
                     tabs::TabInterface* tab,
                     int index,
                     int moving = -1,
                     std::optional<bool> pinned = std::nullopt,
                     int moving_count = 1) const;
  void Selected(tabs::TabInterface* tab);
  void Save(BrowserWindowInterface* window);
  // The session record. See WriteRecord() in sidebar_store.h.
  std::map<std::string, std::string> Serialize(
      BrowserWindowInterface* window) const;
  // A malformed record isolates the window from the shared sidebar.
  void BeginRestore(BrowserWindowInterface* window,
                    const std::map<std::string, std::string>& extra_data);
  // For a recently closed window, before its tabs return.
  void Reopen(BrowserWindowInterface* window,
              const std::map<std::string, std::string>& extra_data);
  // False for the session record of a window with its own sidebar.
  static bool Synced(const std::map<std::string, std::string>& extra_data);
  void FinishRestore(BrowserWindowInterface* window);
  const std::vector<Folder>& folders() const { return folders_; }
  const Folder* FindFolder(const std::string& id) const;
  bool Contains(const Folder& folder, const tabs::TabInterface* tab) const;
  size_t FolderLevel(const Folder& folder) const;
  std::string CreateFolder(
      BrowserWindowInterface* window,
      const std::string& space,
      std::string name,
      const Folder* parent,
      std::string id = base::Uuid::GenerateRandomV4().AsLowercaseString(),
      bool collapsed = false);
  bool DeleteEmptyFolder(BrowserWindowInterface* window, const std::string& id);
  std::string CreateLiveFolder(BrowserWindowInterface* window,
                               const std::string& space,
                               std::string name);
  void RenameFolder(BrowserWindowInterface* window,
                    const std::string& id,
                    std::string name);
  bool SetFolderCollapsed(BrowserWindowInterface* window,
                          const std::string& id,
                          bool collapsed);
  // Moves a folder and its subfolders. The caller moves the tabs.
  void MoveFolder(BrowserWindowInterface* window,
                  const std::string& id,
                  const std::string& space,
                  const Folder* parent);
  void CollapseUnloadedFolder(BrowserWindowInterface* window,
                              const Folder& root);
  void ForgetRevealedTab(const tabs::TabInterface* tab);
  base::CallbackListSubscription Observe(base::RepeatingClosure callback);

 private:
  base::WeakPtr<SpaceLock> lock_;
  bool little_ = false;
  bool urlbar_only_ = false;
  bool closing_ = false;
  bool transferring_ = false;
  bool arranging_ = false;
  bool synced_ = true;
  bool separate_essentials_ = true;
  base::CallbackListSubscription focus_;
  std::string placeholder_tab_;

  void CompleteSidebarWait(bool completed);
  base::RepeatingClosureList split_limit_callbacks_;
  base::RepeatingCallbackList<void(bool)> move_selected_callbacks_;
  base::OneShotTimer sidebar_timeout_;
  base::OnceCallback<void(bool)> sidebar_wait_;
  std::string sidebar_action_;
  uint32_t revision_ = 0;
  void PostDiscardUnusedBlank(BrowserWindowInterface* window);
  Folder* FindMutableFolder(const std::string& id);
  void Restore(BrowserWindowInterface* window,
               const std::map<std::string, std::string>& extra_data);
  void SaveFolders(BrowserWindowInterface* window);
  void RevealSelectedTab(tabs::TabInterface* tab, bool expand_if_all_revealed);

  std::vector<std::string> order_;
  std::vector<Space> spaces_;
  std::vector<Folder> folders_;
  std::string active_;
  std::string insertion_space_;
  bool restoring_ = false;
  bool restoring_blank_ = false;
  bool crash_hold_ = false;
  std::string crash_hold_tab_;
  bool empty_selection_ = false;
  base::RepeatingClosureList changed_;
  ui::ScopedUnownedUserData<WindowSpaces> registration_;
};

// The last input of the user in a page, seen as the use of a link.
struct LinkPress {
  // A left click that has not opened anything yet.
  bool pending = false;
  // Of the last click or key.
  int modifiers = 0;
  // From the top left corner of the page. Empty when it is not known.
  gfx::Rect link;
};

// Owned by TabModel's TabFeatures, independent of the current WebContents.
class OpenTabData {
 public:
  DECLARE_USER_DATA(OpenTabData);

  explicit OpenTabData(tabs::TabInterface& tab);
  ~OpenTabData();
  static OpenTabData& From(tabs::TabInterface* tab);
  static const OpenTabData& From(const tabs::TabInterface* tab);
  // Two profiles can have the same ID, for example after an import or a sync.
  static tabs::TabInterface* Find(const Profile* profile,
                                  const std::string& id);
  // Null if tabs of two profiles have the ID.
  static tabs::TabInterface* Find(const std::string& id);
  // For a tab whose record belongs to another tab of its profile.
  void TakeNewId(tabs::TabInterface* tab);
  // Does nothing without a good record. The tab is then a new normal one.
  static void StageRestore(content::WebContents* contents,
                           const std::map<std::string, std::string>& data);
  // Empty selects default storage. A deleted or unknown Container returns
  // nullopt so restore also drops the sessionStorage namespace from its old
  // partition.
  static std::optional<std::string> RestoredContainer(
      Profile* profile,
      const std::map<std::string, std::string>& data);
  // A New Tab page that was never used for anything.
  static bool UnusedNewTab(tabs::TabInterface* tab);
  // True for a tab of a closing window that must not become a recently closed
  // tab, because it stays in the sidebar or never had a page.
  static bool LeavesNoHistory(content::WebContents* contents);
  static std::string Id(const tabs::TabInterface* tab);
  static std::string Id(content::WebContents* contents);
  // The session record. The sidebar store has the rest of a shared pin, but a
  // recently closed tab must describe itself.
  static std::map<std::string, std::string> Serialize(
      content::WebContents* contents, bool closed = false);
  // Everything a new tab needs to be this tab.
  base::DictValue Record() const;
  // True when a tab with the ID of this session record is open.
  static bool IsOpen(const Profile* profile,
                     const std::map<std::string, std::string>& extra_data);
  base::TimeTicks last_selected() const { return last_selected_; }
  // The last time that a person selected this tab or did something in it.
  base::Time last_used() const { return last_used_; }
  void Use(tabs::TabInterface* tab);
  void SetLastUsed(tabs::TabInterface* tab, base::Time time);
  void PrepareForInsertion(WindowSpaces& spaces);
  void SetDetachedSpace(const Space& space) {
    space_ = space.id;
    folder_.reset();
  }
  TabKind kind() const { return kind_; }
  const std::string& space() const { return space_; }
  const std::string& container() const { return container_; }
  const std::optional<std::string>& folder() const { return folder_; }
  const std::optional<std::string>& live_folder_item_id() const {
    return live_folder_item_id_;
  }
  const auto& pinned_entry() const { return pinned_entry_; }
  // The source tab of a Peek, on every level of its stack and also while the
  // Peek waits for Undo. Only `PeekStack` changes a stack.
  tabs::TabInterface* parent() const { return parent_.get(); }
  // The open Peeks of a source tab, from the bottom to the top.
  std::vector<tabs::TabInterface*> peeks() const;
  tabs::TabInterface* glance() const;
  // A closed Peek that waits for Undo, out of sight.
  bool dismissed() const { return peek_state_ == PeekState::kDismissed; }
  LinkPress TakeLinkPress();
  bool grid() const { return grid_; }
  bool single_left() const { return single_left_; }
  static bool RemoveGridLeaf(const std::vector<tabs::TabInterface*>& panes,
                             tabs::TabInterface* removed);
  void SetGrid(tabs::TabInterface* tab, bool grid);
  // Shared non-session blank. Check WindowSpaces::Locked for lock policy.
  static std::unique_ptr<content::WebContents> CreateLockTab(Profile* profile);
  static bool IsLockTab(const content::WebContents* contents);
  bool lock_tab() const { return lock_tab_; }
  bool Locked(const WindowSpaces& spaces) const;
  bool BlocksSelection(const WindowSpaces& spaces) const;
  bool Visible(const WindowSpaces& spaces) const;
  bool VisibleIn(const WindowSpaces& spaces, const std::string& space) const;
  const std::string& icon() const { return icon_; }
  void ApplyIdentity(tabs::TabInterface* tab,
                     const GURL& url,
                     const std::string& title,
                     const std::string& container,
                     const std::string& icon);
  // The container was deleted, but this tab still belongs to it. The tab must
  // not load before the user moves it out. A container that comes back does not
  // change the storage of the page that the tab got without it.
  bool MissingContainer(tabs::TabInterface* tab) const;
  // The question about it is open.
  bool asking_container = false;
  void LeaveContainer(tabs::TabInterface* tab);
  const std::string& custom_title() const { return custom_title_; }
  std::u16string Title(const tabs::TabInterface* tab) const;
  void Rename(tabs::TabInterface* tab, std::string title);
  bool Changed(const tabs::TabInterface* tab) const;
  // True for a restored or stored tab that has not loaded yet.
  bool pending_restore() const;
  void SetKind(tabs::TabInterface* tab, TabKind kind);
  void Move(tabs::TabInterface* tab, const std::string& space);
  void SetFolder(tabs::TabInterface* tab, const Folder* folder);
  // The folder moved to another Space and took this tab along.
  void MoveWithFolder(tabs::TabInterface* tab, const std::string& space);
  void SetLiveFolderItemId(tabs::TabInterface* tab,
                           std::optional<std::string> item_id);

 private:
  friend class PeekStack;
  enum class PeekState {
    kOpen,
    // The page asks the user before it closes. It is still on screen.
    kAsking,
    kDismissed,
  };

  void Save(tabs::TabInterface* tab);
  void OnPinned(tabs::TabInterface* tab, bool pinned);

  class Interaction;
  std::unique_ptr<Interaction> interaction_;
  base::WeakPtr<tabs::TabInterface> parent_;
  // Every Peek of this tab, in every state.
  std::vector<base::WeakPtr<tabs::TabInterface>> peeks_;
  PeekState peek_state_ = PeekState::kOpen;
  // The Undo offer of a dismissed Peek.
  base::OneShotTimer dismissal_;
  bool single_left_ = false;
  bool grid_ = false;

  bool lock_tab_ = false;
  const raw_ptr<Profile> profile_;
  OpenTabId id_;
  // Background tabs have a WebContents creation time but no selection time.
  base::TimeTicks last_selected_;
  base::Time last_used_ = UseClock();
  TabKind kind_ = TabKind::kNormal;
  std::string space_;
  std::string container_;
  std::string custom_title_;
  std::string icon_;
  std::optional<std::string> folder_;
  void LeaveLiveFolder(tabs::TabInterface* tab);
  std::optional<std::string> live_folder_item_id_;
  std::optional<sessions::SerializedNavigationEntry> pinned_entry_;
  base::CallbackListSubscription activated_;
  base::CallbackListSubscription hiding_;
  base::CallbackListSubscription pinned_;
  base::CallbackListSubscription detaching_;
  ui::ScopedUnownedUserData<OpenTabData> registration_;
};

// First-visit integration offers, tracked once per service and Profile.
// Always empty in Private (Off-The-Record) profiles.
std::string PendingIntegrationOffer(Profile* profile);
// A person saw the offer. It does not come again after a restart.
void IntegrationOfferShown(Profile* profile, const std::string& service);
// "Turn On" also pins the visited Calendar tab, or creates a folder of pull
// requests in the active Space of `window`.
void RespondIntegrationOffer(BrowserWindowInterface* window,
                             std::string_view service,
                             bool accept);

}  // namespace open_desktop

#endif  // OPEN_TAB_DATA_H_
