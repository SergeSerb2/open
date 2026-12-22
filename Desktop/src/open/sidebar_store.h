#ifndef OPEN_SIDEBAR_STORE_H_
#define OPEN_SIDEBAR_STORE_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "open/tab_data.h"

namespace sessions {
struct SessionWindow;
}

namespace open_desktop {

// Space and folder rows are the same in the store and in the session record
// of an unsynced window.
base::ListValue WriteSpaces(const std::vector<Space>& spaces);
std::vector<Space> ReadSpaces(Profile* profile, const base::ListValue& rows);
base::ListValue WriteFolders(const std::vector<Folder>& folders);
std::vector<Folder> ReadFolders(const base::ListValue& rows);

// What the sidebar order depends on. Entries are in strip order, one strip
// after the other.
struct OrderedTab {
  std::string id;
  TabKind kind = TabKind::kNormal;
  std::string space;
  std::string folder;
  int strip = 0;
  // A later pane of the split that the previous entry belongs to.
  bool follows = false;
};
// Returns the tab and folder IDs from top to bottom. `saved` gives the
// position of a tab among the tabs of other strips, and of an empty folder.
// With `strip_wins`, tabs of one strip keep their strip order.
std::vector<std::string> ArrangeIds(const std::vector<Space>& spaces,
                                    const std::vector<Folder>& folders,
                                    const std::vector<OrderedTab>& tabs,
                                    const std::vector<std::string>& saved,
                                    bool strip_wins);

// The record that a profile's synced windows share. The strips own the live
// tabs. See docs/desktop/spec/state-store.md.
class SidebarStore : public base::SupportsUserData::Data,
                     public TabStripModelObserver {
 public:
  using SessionWindows = std::vector<std::unique_ptr<sessions::SessionWindow>>;

  // Where the record of this profile comes from in this run.
  enum class State {
    // The file is not read yet.
    kLoading,
    // There is no file. The last session of an older build is not read yet.
    kMigrating,
    kReady,
    // The document has the pins of an import, and the windows do not show all
    // of them yet. No snapshot replaces it. See Add().
    kAdding,
    // That session cannot be read. It stays on disk, and nothing is saved until
    // a later read succeeds or the user accepts the sidebar as it is.
    kFailed,
    // The file is not ours to replace. See SidebarFile::Found.
    kReadOnly,
  };

  // Null for a private profile.
  static SidebarStore* For(Profile* profile);

  explicit SidebarStore(Profile* profile);
  ~SidebarStore() override;

  // The sequence that joins the strips of all synced windows.
  std::vector<std::string> order;

  State state() const { return state_; }
  bool Settled() const;
  // Runs `callback` once the windows show the record, or it cannot be loaded.
  // Runs it at once if that is already so.
  void WhenSettled(base::OnceClosure callback);
  // Empty if the user can change the sidebar now. The reason is also in the
  // sidebar until then.
  std::string_view Refusal() const;
  // What the sidebar tells the user about the record, or empty.
  std::string_view Notice() const;
  // Leaves kFailed. The windows as they are become the sidebar.
  void Accept();
  // True until the last session of an older build is no longer needed. Chromium
  // replaces it with the first write of the new session.
  bool NeedsLastSession() const;
  // True once a good file is on disk. Until then the session records stay
  // complete, so the next start can migrate them again.
  bool durable() const;
  // Identifies this sidebar in every run. Empty until the file is read.
  std::string id() const;
  const std::optional<base::DictValue>& document() const;

  // Called once for each new normal window, before it has a tab.
  void Open(BrowserWindowInterface* window);
  void Changed();
  // True once the open windows hold every stored pin.
  bool ready() const { return state_ == State::kReady && seeded_; }
  // Called after a window can no longer refuse to close and before any of its
  // tabs move or close.
  void WindowClosing(BrowserWindowInterface* window);
  // Pins of a container that no open window holds. The second call removes them
  // or moves them out of the container.
  int CountStoredPins(const std::string& container) const;
  void ReleaseStoredPins(const std::string& container, bool keep);
  // Adds the rows of `items` (Spaces, folders, pins and their order) in one
  // write and shows the new Spaces and folders. Returns false and changes
  // nothing if the sidebar cannot take them. The caller then inserts the tabs,
  // in as many steps as it needs, and calls FinishAdd(). Until then no snapshot
  // can drop the pins that are not live yet.
  bool Add(BrowserWindowInterface* window, const base::DictValue& items);
  // Without `complete`, the store inserts the pins that are missing. Add() and
  // this call belong together, also when the caller goes away early.
  void FinishAdd(bool complete);
  // Makes a saved session agree with the store before windows are restored.
  // `complete` is false if a part of the session could not be read.
  void Reconcile(SessionWindows* windows, bool complete);
  // Pins stay in the sidebar, so they are not recently closed tabs.
  static void DropPins(SessionWindows* windows);

  // TabStripModelObserver:
  void OnTabStripModelChanged(TabStripModel* strip,
                              const TabStripModelChange& change,
                              const TabStripSelectionChange& selection) override;
  void OnSplitTabChanged(const SplitTabChange& change) override;

 private:
  void OnLoaded();
  void RunSettled();
  void SetState(State state);
  void AskForLastSession();
  void NotifyWindows();
  std::vector<BrowserWindowInterface*> Windows() const;
  void Update();
  bool Seed(BrowserWindowInterface* window);
  void SeedSplits(const base::ListValue& rows);
  base::DictValue Snapshot(const std::vector<BrowserWindowInterface*>& windows);
  void Save(const std::vector<BrowserWindowInterface*>& windows);
  void ReadLastSession();
  void Migrate(const SessionWindows& windows, bool complete);

  const raw_ptr<Profile> profile_;
  State state_ = State::kLoading;
  std::vector<base::OnceClosure> when_settled_;
  base::OneShotTimer timer_;
  // See ready(). Until then a snapshot would drop the pins that are missing.
  bool seeded_ = false;
  bool asked_ = false;
  bool has_window_ = false;
  base::WeakPtrFactory<SidebarStore> weak_{this};
};

}  // namespace open_desktop

#endif  // OPEN_SIDEBAR_STORE_H_
