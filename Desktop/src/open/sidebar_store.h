#ifndef OPEN_SIDEBAR_STORE_H_
#define OPEN_SIDEBAR_STORE_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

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

  // Null for a private profile.
  static SidebarStore* For(Profile* profile);

  explicit SidebarStore(Profile* profile);
  ~SidebarStore() override;

  // The sequence that joins the strips of all synced windows.
  std::vector<std::string> order;

  // Called once for each new normal window, before it has a tab.
  void Open(BrowserWindowInterface* window);
  void Changed();
  // True once the open windows hold every stored pin.
  bool ready() const { return seeded_; }
  // Called after a window can no longer refuse to close and before any of its
  // tabs move or close.
  void WindowClosing(BrowserWindowInterface* window);
  // Adds the rows of `items` (Spaces, folders, pins and their order) in one
  // write and shows the new Spaces and folders. Returns false and changes
  // nothing if the sidebar cannot take them. The caller then inserts the tabs,
  // in as many steps as it needs, and calls FinishAdd(). Until then no snapshot
  // can drop the pins that are not live yet.
  bool Add(BrowserWindowInterface* window, const base::DictValue& items);
  // Without `complete`, the store inserts the pins that are missing.
  void FinishAdd(bool complete);
  // Makes a saved session agree with the store before windows are restored.
  void Reconcile(SessionWindows* windows);
  // Pins stay in the sidebar, so they are not recently closed tabs.
  static void DropPins(SessionWindows* windows);

  // TabStripModelObserver:
  void OnTabStripModelChanged(TabStripModel* strip,
                              const TabStripModelChange& change,
                              const TabStripSelectionChange& selection) override;

 private:
  const std::optional<base::DictValue>& document() const;
  std::vector<BrowserWindowInterface*> Windows() const;
  void Update();
  bool Seed(BrowserWindowInterface* window);
  void Save(const std::vector<BrowserWindowInterface*>& windows);
  void ReadLastSession();
  void Migrate(const SessionWindows& windows);

  const raw_ptr<Profile> profile_;
  base::OneShotTimer timer_;
  // See ready(). Until then a snapshot would drop the pins that are missing.
  bool seeded_ = false;
  bool adding_ = false;
  bool asked_ = false;
  bool waiting_for_session_ = false;
  base::WeakPtrFactory<SidebarStore> weak_{this};
};

}  // namespace open_desktop

#endif  // OPEN_SIDEBAR_STORE_H_
