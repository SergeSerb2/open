#ifndef OPEN_SIDEBAR_STORE_H_
#define OPEN_SIDEBAR_STORE_H_

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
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

// The Open records in a Chromium session. A reader gets a record that has every
// field it needs, or learns why there is none.
enum class NoRecord { kAbsent, kMalformed };
using ExtraData = std::map<std::string, std::string>;
// A session command holds less than 64 KB. A larger record is stored in
// pieces under more keys, and is only read when all of them belong together.
ExtraData WriteRecord(const char* key, const base::DictValue& record);
base::expected<base::DictValue, NoRecord> ReadWindowRecord(
    const ExtraData& extra_data);
base::expected<base::DictValue, NoRecord> ReadTabRecord(
    const ExtraData& extra_data);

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
// tabs. docs/desktop/spec/state-store.md lists the promises that this class
// and SidebarFile keep, and the one place that keeps each of them.
class SidebarStore : public base::SupportsUserData::Data,
                     public TabStripModelObserver {
 public:
  using SessionWindows = std::vector<std::unique_ptr<sessions::SessionWindow>>;

  // Where the record of this profile comes from in this run.
  enum class State {
    // The file is not read yet.
    kLoading,
    kReady,
    // The document has the pins of an import, and the windows do not show all
    // of them yet. See Add().
    kAdding,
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
  // Until the first good write, the session records stay complete.
  bool durable() const;
  // Identifies this sidebar in this profile directory, in every run. A copy of
  // the file in another profile has another ID. Empty until the file is read.
  std::string id() const;
  const std::optional<base::DictValue>& document() const;

  // Called once for each new normal window, before it has a tab.
  void Open(BrowserWindowInterface* window);
  void Changed();
  // A kind change or a move across the shared sidebar boundary.
  void PinChanged(BrowserWindowInterface* window,
                  const std::string& id,
                  bool pinned);
  // True while the open windows show every stored pin.
  bool ready() const;
  // Called after a window can no longer refuse to close and before any of its
  // tabs move or close.
  void WindowClosing(BrowserWindowInterface* window);
  // Pins of a container that no open window holds. The second call removes them
  // or moves them out of the container.
  int CountStoredPins(const std::string& container) const;
  void ReleaseStoredPins(const std::string& container, bool keep);
  // Adds the rows of `items` (Spaces, folders, pins, their splits and their
  // order) in one write and shows the new Spaces and folders. Returns false and
  // changes nothing if the sidebar cannot take them. The caller then inserts
  // the tabs, in as many steps as it needs, and calls FinishAdd().
  bool Add(BrowserWindowInterface* window, const base::DictValue& items);
  // The store inserts the new pins that are still missing. Add() and this call
  // belong together, also when the caller goes away early.
  void FinishAdd();
  // Makes a saved session agree with the store before windows are restored.
  void Reconcile(SessionWindows* windows);
  // Pins stay in the sidebar, so they are not recently closed tabs.
  static void DropPins(SessionWindows* windows);

  // TabStripModelObserver:
  void OnTabWillBeRemoved(tabs::TabHandle handle) override;
  void OnTabStripModelChanged(TabStripModel* strip,
                              const TabStripModelChange& change,
                              const TabStripSelectionChange& selection) override;
  void OnSplitTabChanged(const SplitTabChange& change) override;

 private:
  void OnLoaded();
  void RunSettled();
  void SetState(State state);
  void NotifyWindows();
  std::vector<BrowserWindowInterface*> Windows() const;
  std::vector<const base::DictValue*> Missing() const;
  bool Editing(BrowserWindowInterface* window) const;
  void Update();
  bool Seed(BrowserWindowInterface* window);
  void SeedSplits();
  void DropUnusedSeed(const std::vector<BrowserWindowInterface*>& windows,
                      const std::string& id);
  base::DictValue Snapshot(const std::vector<BrowserWindowInterface*>& windows);
  bool Save(base::DictValue document);
  bool RestoreMissingRows(base::DictValue& next) const;

  const raw_ptr<Profile> profile_;
  State state_ = State::kLoading;
  std::vector<base::OnceClosure> when_settled_;
  base::OneShotTimer timer_;
  // One snapshot may omit these pins or these (split, pane) memberships.
  std::set<std::string> removed_;
  std::set<std::pair<std::string, std::string>> separated_;
  bool recovered_ = false;
  // The store itself is changing the strips.
  bool seeding_ = false;
  // The strips do not have the stored order yet.
  bool arrange_ = false;
  // The first window that closed on quit saved the sidebar of all of them.
  bool saved_for_quit_ = false;
  base::WeakPtrFactory<SidebarStore> weak_{this};
};

}  // namespace open_desktop

#endif  // OPEN_SIDEBAR_STORE_H_
