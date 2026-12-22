#ifndef OPEN_ARCHIVE_H_
#define OPEN_ARCHIVE_H_

#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/power_monitor/power_observer.h"
#include "base/scoped_observation.h"
#include "base/supports_user_data.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/timer/wall_clock_timer.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_service_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "open/archive_database.h"
#include "open/tab_actions.h"

class BrowserWindowInterface;
class Profile;

namespace content {
class WebContents;
}

namespace open_desktop {

// Hours without use before a tab goes to the Archive. 0 is never.
inline constexpr char kArchiveHoursPref[] = "open.archive.hours";
inline constexpr int kArchiveHours[] = {0, 12, 24, 7 * 24, 30 * 24};
// The note about the first archived tabs was on screen.
inline constexpr char kArchiveNotedPref[] = "open.archive.noted";

// Keeps the closed tabs of one profile, and closes the tabs that nobody used
// for a while. A tab that is open is never in the Archive.
class Archive : public base::SupportsUserData::Data,
                public ProfileObserver,
                public TabStripModelObserver,
                public base::PowerSuspendObserver,
                public history::HistoryServiceObserver,
                public sessions::TabRestoreServiceObserver {
 public:
  // Null for private and guest windows, which never write to the Archive.
  static Archive* For(Profile* profile);

  explicit Archive(Profile* profile);
  ~Archive() override;

  // Called while a tab that a person closed is still in its strip. False if the
  // Archive closes this tab itself, so it is not a recently closed tab.
  static bool TabClosing(content::WebContents* contents);

  void Watch(BrowserWindowInterface* window);
  // These tabs are about to close because a person cleared the Space.
  void Clearing(const Panes& tabs);
  // Why this tab stays in the sidebar at any age, or an empty string.
  static std::string_view Keeps(tabs::TabInterface* tab);

  void Query(ArchiveQuery query,
             BrowserWindowInterface* window,
             base::OnceCallback<void(ArchiveResult)> done);
  struct Restored {
    int count = 0;
    // Their Space is gone, so the caller must choose one.
    std::vector<std::string> homeless;
  };
  // Puts tabs back where they were, or at the top of `space` if it is set.
  void Restore(BrowserWindowInterface* window,
               std::vector<std::string> ids,
               std::string space,
               bool select,
               base::OnceCallback<void(Restored)> done);
  void Delete(std::vector<std::string> ids, base::OnceClosure done);
  void Clear(BrowserWindowInterface* window,
             base::Time begin,
             base::OnceClosure done);
  void ForgetSite(const std::string& domain);
  // A person removed a recently closed tab or window.
  void ForgetClosedEntry(SessionID id);

  base::CallbackListSubscription Observe(base::RepeatingClosure changed);
  // The tabs that the first note is about. Empty once somebody took them.
  bool HasNote() const { return !more_ && writing_.empty() && !note_.empty(); }
  std::vector<std::string> TakeNote();

  // Moves the clock forward and does what is due.
  void AdvanceForTesting(base::TimeDelta delta);

  // base::PowerSuspendObserver
  void OnSuspend() override;
  void OnResume() override;

 private:
  // ProfileObserver
  void OnProfileWillBeDestroyed(Profile* profile) override;
  // TabStripModelObserver
  void OnTabStripModelChanged(TabStripModel* strip,
                              const TabStripModelChange& change,
                              const TabStripSelectionChange& selection) override;
  // history::HistoryServiceObserver
  void OnHistoryDeletions(history::HistoryService* service,
                          const history::DeletionInfo& deletion) override;
  // sessions::TabRestoreServiceObserver
  void TabRestoreServiceLoaded(sessions::TabRestoreService* service) override;
  void TabRestoreServiceDestroyed(
      sessions::TabRestoreService* service) override;

  ArchiveEntry Capture(tabs::TabInterface* tab, ArchiveReason reason);
  void Opened(tabs::TabInterface* tab);
  std::vector<std::string> LockedSpaces(BrowserWindowInterface* window);
  // Looks at the tabs after `delay`, and not before the quiet time is over.
  void WaitFor(base::TimeDelta delay);
  // True if these panes can go now. Otherwise lowers `when` to the time to
  // look again.
  bool Due(const Panes& panes, base::Time* when) const;
  void Sweep();
  void Written(std::vector<std::vector<tabs::TabHandle>> groups,
               base::TimeDelta next,
               bool written);
  void Loaded(base::WeakPtr<BrowserWindowInterface> window,
              std::string space,
              bool select,
              base::OnceCallback<void(Restored)> done,
              std::vector<ArchiveEntry> entries);
  tabs::TabInterface* Reopen(BrowserWindowInterface* window,
                             const ArchiveEntry& entry,
                             const std::string& space);
  // A tab that left the Archive must not come back with Cmd+Shift+T.
  void Removed(std::vector<std::string> ids);
  void ForgetClosed(const std::vector<std::string>& ids);
  void DropReopened();

  const raw_ptr<Profile> profile_;
  base::SequenceBound<ArchiveDatabase> database_;
  PrefChangeRegistrar prefs_;
  base::WallClockTimer sweep_;
  // Nothing leaves the sidebar before this time.
  base::Time quiet_until_;
  // Tabs that are on their way to the database. One that is used or moved in
  // the meantime leaves this set and stays open.
  std::set<std::string> writing_;
  // Tabs that the Archive is closing now.
  std::set<std::string> closing_;
  std::set<std::string> clearing_;
  // Open tabs whose entries still exist. Deleting an entry waits until the
  // session file has the tab, so a crash cannot lose it.
  std::set<std::string> reopened_;
  base::OneShotTimer drop_reopened_;
  // Removed before the recently closed tabs were loaded.
  std::set<std::string> forget_closed_;
  // The last sweep left some tabs for the next one.
  bool more_ = false;
  std::vector<std::string> note_;
  base::RepeatingClosureList changed_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  base::ScopedObservation<history::HistoryService,
                          history::HistoryServiceObserver>
      history_{this};
  base::ScopedObservation<sessions::TabRestoreService,
                          sessions::TabRestoreServiceObserver>
      closed_tabs_{this};
  base::WeakPtrFactory<Archive> weak_{this};
};

}  // namespace open_desktop

#endif  // OPEN_ARCHIVE_H_
