#ifndef OPEN_ARCHIVE_H_
#define OPEN_ARCHIVE_H_

#include <map>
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
// for a while. An entry stays when its tab opens again, so no crash can lose the
// tab. It is hidden while the tab is open and replaced when the tab closes.
class Archive : public base::SupportsUserData::Data,
                public ProfileObserver,
                public TabStripModelObserver,
                public base::PowerSuspendObserver,
                public history::HistoryServiceObserver,
                public sessions::TabRestoreServiceObserver {
 public:
  // Null for private and guest windows, which never write to the Archive, and
  // for a profile that is going away.
  static Archive* For(Profile* profile);

  explicit Archive(Profile* profile);
  ~Archive() override;

  // The app quits, and the next launch opens the windows of `profile` again. So
  // neither they nor their tabs are closed.
  static bool ReturnsAtNextLaunch(Profile* profile);

  // Called while the tab is still in its strip. Only a tab that returns at
  // the next launch should stay out of recently closed tabs here.
  static bool TabClosing(content::WebContents* contents);

  void Watch(BrowserWindowInterface* window);
  // Attaches to HistoryService to mirror history deletions. Deferred past
  // startup first paint so Archive does not force History SQLite open early.
  void AttachHistory();
  // These tabs are about to close because a person cleared the Space.
  void Clearing(const Panes& tabs);
  // The one rule for a tab that is in use: why it stays in the sidebar at any
  // age, or an empty string. The answer right before the close decides.
  static std::string_view Keeps(tabs::TabInterface* tab);
  // Another device archived this tab, and it closes here too.
  void File(tabs::TabInterface* tab, ArchiveReason reason);
  // The reasons of the tabs that are in the Archive.
  using Reasons = std::map<std::string, ArchiveReason>;
  void FindReasons(std::vector<std::string> ids,
                   base::OnceCallback<void(Reasons)> done);

  void Query(ArchiveQuery query,
             BrowserWindowInterface* window,
             base::OnceCallback<void(ArchiveResult)> done);
  struct Restored {
    int count = 0;
    // Their Space is gone, so the caller must choose one.
    std::vector<std::string> homeless;
    // Nothing in the entry can be opened. It stays in the Archive.
    std::vector<std::string> damaged;
  };
  // Puts tabs back where they were, or at the top of `space` if it is set. They
  // open in `window` if it has their Space, or else in one that does.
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
  // Clear Data for browsing history.
  void ForgetHistory(base::Time begin, base::Time end, base::OnceClosure done);
  // A person removed a recently closed tab or window.
  void ForgetClosedEntry(SessionID id);

  base::CallbackListSubscription Observe(base::RepeatingClosure changed);
  // The tabs that the first note is about. Empty once somebody took them.
  bool HasNote() const { return !more_ && writing_.empty() && !note_.empty(); }
  std::vector<std::string> TakeNote();

  // Lets time pass and does what is due. With `jump`, somebody set the clock
  // instead.
  void AdvanceForTesting(base::TimeDelta delta, bool jump);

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
  Panes OpenTabs() const;
  // Looks at the tabs after `delay`, and not before the quiet time is over.
  void WaitFor(base::TimeDelta delay);
  void StartQuiet();
  // Keeps the age of the tabs when the wall clock was set.
  void FollowClock();
  // True if these panes can go now. Otherwise lowers `when` to the time to
  // look again.
  bool Due(const Panes& panes,
           const std::set<content::WebContents*>& downloading,
           base::Time* when) const;
  void Sweep();
  void Written(std::vector<std::vector<tabs::TabHandle>> groups,
               base::TimeDelta next,
               bool written);
  void Loaded(base::WeakPtr<BrowserWindowInterface> window,
              std::string space,
              bool select,
              base::OnceCallback<void(Restored)> done,
              std::vector<ArchiveEntry> entries);
  // `window`, or another one that can show `space`. Null if there is none.
  BrowserWindowInterface* WindowFor(BrowserWindowInterface* window,
                                    const std::string& space) const;
  // Null if nothing in the entry can be opened.
  tabs::TabInterface* Reopen(BrowserWindowInterface* window,
                             const ArchiveEntry& entry,
                             const std::string& space);
  // Call this right before the database removes entries, and pass it the result.
  base::OnceCallback<void(std::vector<std::string>)> Removing();
  // A tab that left the Archive must not come back with Cmd+Shift+T.
  void Removed(std::vector<std::string> ids);
  void ForgetClosed(const std::vector<std::string>& ids);

  const raw_ptr<Profile> profile_;
  base::SequenceBound<ArchiveDatabase> database_;
  PrefChangeRegistrar prefs_;
  base::OneShotTimer sweep_;
  // Nothing leaves the sidebar before this time. Nobody can set this clock.
  base::TimeTicks quiet_until_;
  // UseClock() and the ticks at the same moment. They move together unless
  // somebody sets the clock.
  base::Time clock_;
  base::TimeTicks clock_ticks_;
  // Tabs that are on their way to the database. One that is used or moved in
  // the meantime leaves this set and stays open.
  std::set<std::string> writing_;
  // Tabs that the Archive is closing now. By handle, because a closed tab has
  // lost its ID when the strip reports that it is gone.
  std::set<tabs::TabHandle> closing_;
  std::set<std::string> clearing_;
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
