#ifndef OPEN_ZEN_IMPORT_H_
#define OPEN_ZEN_IMPORT_H_

#include <map>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/values.h"
#include "open/zen_profile.h"

class BrowserWindowInterface;
class Profile;

namespace open_desktop {

struct ZenParts {
  bool sidebar = false;
  bool bookmarks = false;
  bool history = false;
};

struct ZenImportResult {
  // The sidebar changed while the import was open, or the window cannot take
  // it. Nothing of the sidebar was imported.
  bool sidebar_failed = false;
  bool bookmarks_failed = false;
  bool history_failed = false;
  int spaces = 0;
  int folders = 0;
  int essentials = 0;
  int pins = 0;
  int tabs = 0;
  int bookmarks = 0;
  int history = 0;
  // Items that an earlier import, or the person, already added.
  int present = 0;
  // The Space to show next, or empty.
  std::string space;
  std::vector<ZenSkipped> skipped;
};

// Adds a profile that was read and checked in full. Only adds: it never changes
// or removes anything that is in Open. The sidebar goes to the store in one
// write. Tabs are then inserted unloaded in short tasks. Deleting the importer
// stops it, and the store completes the pins.
class ZenImporter {
 public:
  using Progress = base::RepeatingCallback<void(int done, int total)>;
  using Done = base::OnceCallback<void(ZenImportResult)>;

  // `window` must outlive this.
  ZenImporter(BrowserWindowInterface* window,
              ZenProfile profile,
              ZenParts parts,
              Progress progress,
              Done done);
  ~ZenImporter();
  ZenImporter(const ZenImporter&) = delete;
  ZenImporter& operator=(const ZenImporter&) = delete;

  // Replies after it returns.
  void Start();

 private:
  bool AddSidebar();
  void InsertTabs();
  void FinishSidebar();
  void AddBookmarks();
  void AddHistory();
  void HistoryAdded(bool complete, int added, int present);
  void Finish();
  void Advance(int count);

  const raw_ptr<BrowserWindowInterface> window_;
  const raw_ptr<Profile> browser_profile_;
  ZenProfile profile_;
  const ZenParts parts_;
  const Progress progress_;
  Done done_;
  ZenImportResult result_;
  int completed_ = 0;
  int total_ = 0;
  // True between SidebarStore::Add() and FinishAdd().
  bool adding_ = false;
  // Rows that have no tab yet, from `next_` on.
  std::vector<base::DictValue> rows_;
  size_t next_ = 0;
  std::vector<std::string> order_;
  std::map<GURL, const ZenIcon*> icons_;
  base::CancelableTaskTracker tracker_;
  base::WeakPtrFactory<ZenImporter> weak_{this};
};

}  // namespace open_desktop

#endif  // OPEN_ZEN_IMPORT_H_
