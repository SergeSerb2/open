#include "open/archive.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/pickle.h"
#include "base/power_monitor/power_monitor.h"
#include "base/task/thread_pool.h"
#include "base/uuid.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/performance_manager/policies/cannot_discard_reason.h"
#include "chrome/browser/performance_manager/policies/discard_eligibility_policy.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/browser_tabrestore.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/download/public/common/download_item.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/content_live_tab.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/sessions/core/serialized_user_agent_override.h"
#include "components/sessions/core/tab_restore_types.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_capability_type.h"
#include "open/agents/agents.h"
#include "open/sidebar_file.h"
#include "open/sidebar_store.h"
#include "ui/base/base_window.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"

namespace open_desktop {
namespace {

constexpr char kArchive[] = "open.archive";
constexpr base::FilePath::CharType kFile[] = FILE_PATH_LITERAL("Open Archive");

// Nothing disappears while a person finds their place after launch or wake.
constexpr base::TimeDelta kQuiet = base::Minutes(5);
// How soon to look again at an old tab that could not go.
constexpr base::TimeDelta kRetry = base::Minutes(10);
// Many tabs can be due at once. Small batches keep the window responsive.
constexpr size_t kBatch = 20;
constexpr base::TimeDelta kNextBatch = base::Seconds(2);
// The wall clock and the ticks can drift apart by less than this.
constexpr base::TimeDelta kClockSet = base::Minutes(1);

// The limits of the recently closed tabs.
constexpr int kPagesEachWay = 5;
constexpr int kMaxPageBytes = 64 * 1024;

bool SamePlace(const OpenTabData& a, const OpenTabData& b) {
  return a.kind() == b.kind() && a.space() == b.space() &&
         a.folder() == b.folder() && !b.parent() && !b.lock_tab();
}

// The tabs that a running download came from, also after they moved on to
// another page.
std::set<content::WebContents*> Downloading(Profile* profile) {
  content::DownloadManager::DownloadVector items;
  profile->GetDownloadManager()->GetAllDownloads(&items);
  std::set<content::WebContents*> tabs;
  for (download::DownloadItem* item : items) {
    if (item->GetState() == download::DownloadItem::IN_PROGRESS)
      tabs.insert(content::DownloadItemUtils::GetOriginalWebContents(item));
  }
  return tabs;
}

bool OnScreen(tabs::TabInterface* tab) {
  if (tab->IsActivated() || tab->IsVisible())
    return true;
  // Another window can show this tab as the one to come back to.
  const std::string id = OpenTabData::Id(tab);
  return std::ranges::any_of(GetAllBrowserWindowInterfaces(), [&](auto* other) {
    const auto* spaces = WindowSpaces::MaybeFrom(other);
    return spaces && spaces->placeholder_tab() == id;
  });
}

bool Blank(content::WebContents* contents) {
  const GURL& url = contents->GetLastCommittedURL();
  return url.is_empty() || url.IsAboutBlank();
}

// Why this tab must not close now, or an empty string. This is the whole rule.
std::string_view InUse(tabs::TabInterface* tab,
                       const std::set<content::WebContents*>& downloading) {
  const auto& data = OpenTabData::From(tab);
  const auto& spaces = WindowSpaces::From(tab->GetBrowserWindowInterface());
  auto* contents = tab->GetContents();

  // The place of the tab.
  if (data.folder() || data.live_folder_item_id())
    return "folder";
  if (data.kind() == TabKind::kPinned)
    return "pinned";
  if (data.kind() == TabKind::kEssential)
    return "essential";
  if (data.lock_tab() || data.Locked(spaces))
    return "locked-space";
  if (data.parent() || data.glance())
    return "preview";
  if (spaces.little() || spaces.restoring() || spaces.transferring() ||
      spaces.closing())
    return "window";
  if (OnScreen(tab))
    return "on-screen";
  if (OpenTabData::UnusedNewTab(tab) || Blank(contents))
    return "blank";

  // Work that goes on around the page.
  if (contents->IsLoading())
    return "loading";
  if (downloading.contains(contents))
    return "download";
  if (agents::Uses(contents) ||
      content::DevToolsAgentHost::IsDebuggerAttached(contents))
    return "agent";

  // No page runs in a tab that was not loaded yet, was discarded or crashed.
  if (!contents->GetPrimaryMainFrame()->IsRenderFrameLive())
    return {};

  // What Chromium's rule for discarding a tab does not cover.
  if (contents->NeedToFireBeforeUnload())
    return "leave-prompt";
  if (contents->HasFileSystemAccessHandles())
    return "files";
  if (contents->IsCapabilityActive(content::WebContentsCapabilityType::kHID) ||
      contents->IsCapabilityActive(content::WebContentsCapabilityType::kSerial))
    return "device";
  if (contents->IsBeingCaptured() ||
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator()
          ->IsCapturingTab(contents))
    return "capture";

  using performance_manager::policies::CannotDiscardReason;
  using performance_manager::policies::DiscardEligibilityPolicy;
  const auto page = performance_manager::PerformanceManager::
      GetPrimaryPageNodeForWebContents(contents);
  const auto* policy = DiscardEligibilityPolicy::GetFromGraph();
  if (!page || !policy)
    return "unknown";
  if (page->UsesWebRTC())
    return "call";
  // Sound, camera, screen, devices, typed text, given files, PDF and more.
  std::vector<CannotDiscardReason> reasons;
  policy->CanDiscard(page.get(),
                     DiscardEligibilityPolicy::DiscardReason::URGENT,
                     /*ignore_recent_visibility=*/true, &reasons);
  // A page from a file or an extension is not in use for that reason alone.
  std::erase(reasons, CannotDiscardReason::kNotWebOrInternal);
  return reasons.empty() ? std::string_view()
                         : performance_manager::policies::
                               CannotDiscardReasonToString(reasons.front());
}

// Calls `visit` with the ID and the pages of every tab in this entry.
template <typename Visit>
void ForEachClosedTab(const sessions::tab_restore::Entry& entry, Visit visit) {
  using sessions::tab_restore::Type;
  auto one = [&](const sessions::tab_restore::Tab& tab) {
    auto it = tab.extra_data.find(kTabKey);
    const auto row =
        it == tab.extra_data.end()
            ? std::nullopt
            : base::JSONReader::ReadDict(it->second, base::JSON_PARSE_RFC);
    if (const auto* id = row ? row->FindString("id") : nullptr)
      visit(*id, tab.navigations);
  };
  auto each = [&](const auto& group) {
    for (const auto& tab : group.tabs)
      one(*tab);
  };
  switch (entry.type) {
    case Type::TAB:
      return one(static_cast<const sessions::tab_restore::Tab&>(entry));
    case Type::WINDOW:
      return each(static_cast<const sessions::tab_restore::Window&>(entry));
    case Type::GROUP:
      return each(static_cast<const sessions::tab_restore::Group&>(entry));
    case Type::SPLIT:
      return each(static_cast<const sessions::tab_restore::Split&>(entry));
  }
}

}  // namespace

// static
Archive* Archive::For(Profile* profile) {
  // Private and guest profiles have no sidebar file either.
  if (!SidebarFile::Get(profile) || profile->ShutdownStarted())
    return nullptr;
  if (!profile->GetUserData(kArchive))
    profile->SetUserData(kArchive, std::make_unique<Archive>(profile));
  return static_cast<Archive*>(profile->GetUserData(kArchive));
}

Archive::Archive(Profile* profile)
    : profile_(profile),
      database_(base::ThreadPool::CreateSequencedTaskRunner(
                    {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
                     base::TaskShutdownBehavior::BLOCK_SHUTDOWN}),
                profile->GetPath().Append(kFile)) {
  profile_observation_.Observe(profile);
  base::PowerMonitor::GetInstance()->AddPowerSuspendObserver(this);
  if (auto* history =
          HistoryServiceFactory::GetForProfileWithoutCreating(profile)) {
    history_.Observe(history);
  }
  prefs_.Init(profile->GetPrefs());
  // Leave time to change one's mind about a shorter limit.
  prefs_.Add(kArchiveHoursPref,
             base::BindRepeating(&Archive::WaitFor, base::Unretained(this),
                                 base::Minutes(1)));
  StartQuiet();
}

Archive::~Archive() {
  base::PowerMonitor::GetInstance()->RemovePowerSuspendObserver(this);
}

void Archive::OnProfileWillBeDestroyed(Profile* profile) {
  // The services that this object observes go away with the profile.
  profile->RemoveUserData(kArchive);
}

void Archive::Watch(BrowserWindowInterface* window) {
  auto* strip = window->GetTabStripModel();
  strip->AddObserver(this);
  for (auto* tab : *strip)
    Opened(tab);
}

void Archive::AttachHistory() {
  if (history_.IsObserving() || profile_->ShutdownStarted())
    return;
  if (auto* history = HistoryServiceFactory::GetForProfile(
          profile_, ServiceAccessType::EXPLICIT_ACCESS)) {
    history_.Observe(history);
  }
}

void Archive::Opened(tabs::TabInterface* tab) {
  const std::string id = OpenTabData::Id(tab);
  writing_.erase(id);
  closing_.erase(tab->GetHandle());
}

Panes Archive::OpenTabs() const {
  Panes open;
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetProfile() != profile_ || !WindowSpaces::MaybeFrom(window))
      continue;
    for (auto* tab : *window->GetTabStripModel())
      open.push_back(tab);
  }
  return open;
}

void Archive::OnTabStripModelChanged(TabStripModel* strip,
                                     const TabStripModelChange& change,
                                     const TabStripSelectionChange&) {
  if (change.type() == TabStripModelChange::kInserted) {
    for (const auto& inserted : change.GetInsert()->contents)
      Opened(inserted.tab);
    changed_.Notify();
  } else if (change.type() == TabStripModelChange::kRemoved) {
    for (const auto& removed : change.GetRemove()->contents)
      closing_.erase(removed.tab->GetHandle());
  }
}

// static
bool Archive::ReturnsAtNextLaunch(Profile* profile) {
  return browser_shutdown::IsTryingToQuit() &&
         SessionStartupPref::GetStartupPref(profile).ShouldRestoreLastSession();
}

// static
bool Archive::TabClosing(content::WebContents* contents) {
  auto* tab = tabs::TabInterface::GetFromContents(contents);
  auto* profile = tab->GetBrowserWindowInterface()->GetProfile();
  if (ReturnsAtNextLaunch(profile))
    return false;
  auto* archive = For(profile);
  if (!archive)
    return true;
  const std::string id = OpenTabData::Id(tab);
  // The sweep already filed this tab as unused. Keep that reason and let
  // Chromium record the close for Reopen Closed Tab.
  if (archive->closing_.contains(tab->GetHandle()))
    return true;
  const auto& data = OpenTabData::From(tab);
  if (data.parent() || data.lock_tab() || OpenTabData::UnusedNewTab(tab) ||
      OpenTabData::LeavesNoHistory(contents)) {
    return true;
  }
  archive->File(tab, archive->clearing_.erase(id) ? ArchiveReason::kCleared
                                                  : ArchiveReason::kClosed);
  return true;
}

void Archive::File(tabs::TabInterface* tab, ArchiveReason reason) {
  if (Blank(tab->GetContents()))
    return;
  std::vector<ArchiveEntry> entries;
  entries.push_back(Capture(tab, reason));
  writing_.erase(entries.back().id);
  database_.AsyncCall(&ArchiveDatabase::Add)
      .WithArgs(std::move(entries))
      .Then(base::BindOnce(
          [](base::WeakPtr<Archive> archive, bool) {
            if (archive)
              archive->changed_.Notify();
          },
          weak_.GetWeakPtr()));
}

void Archive::FindReasons(std::vector<std::string> ids,
                          base::OnceCallback<void(Reasons)> done) {
  database_.AsyncCall(&ArchiveDatabase::Reasons)
      .WithArgs(std::move(ids))
      .Then(std::move(done));
}

void Archive::Clearing(const Panes& tabs) {
  for (auto* tab : tabs)
    clearing_.insert(OpenTabData::Id(tab));
}

ArchiveEntry Archive::Capture(tabs::TabInterface* tab, ArchiveReason reason) {
  auto* window = tab->GetBrowserWindowInterface();
  auto* contents = tab->GetContents();
  auto* strip = window->GetTabStripModel();
  const auto& data = OpenTabData::From(tab);
  ArchiveEntry entry;
  entry.id = OpenTabData::Id(tab);
  entry.time = UseClock();
  entry.reason = reason;
  entry.space = data.space();
  if (const auto* space = WindowSpaces::From(window).Find(data.space()))
    entry.space_name = space->name;
  entry.container = data.container();
  entry.url = contents->GetLastCommittedURL().spec();
  entry.title = data.Title(tab);
  auto record = data.Record();
  // A tab comes back on its own, not as a pane.
  record.Remove("grid");
  record.Remove("single_left");
  entry.record = base::WriteJson(record).value();

  bool below = false;
  for (auto* other : *strip) {
    if (other == tab) {
      below = true;
    } else if (SamePlace(data, OpenTabData::From(other))) {
      if (below) {
        entry.next = OpenTabData::Id(other);
        break;
      }
      entry.previous = OpenTabData::Id(other);
      ++entry.position;
    }
  }

  if (auto* shown = contents->GetController().GetLastCommittedEntry();
      shown && shown->GetFavicon().valid) {
    entry.icon = shown->GetFavicon()
                     .image.AsImageSkia()
                     .GetRepresentation(2.0f)
                     .GetBitmap();
  }

  auto* live = sessions::ContentLiveTab::GetOrCreateForWebContents(contents);
  const int current = live->GetCurrentEntryIndex();
  const int first = std::max(0, current - kPagesEachWay);
  const int last = std::min(live->GetEntryCount() - 1, current + kPagesEachWay);
  for (int i = first; i <= last; ++i) {
    const auto page = live->GetEntryAtIndex(i);
    base::Pickle state;
    page.WriteToPickle(kMaxPageBytes, &state);
    entry.pages.push_back({page.virtual_url().spec(), page.timestamp(),
                           std::string(base::as_string_view(state))});
  }
  entry.page = current - first;
  return entry;
}

// static
std::string_view Archive::Keeps(tabs::TabInterface* tab) {
  return InUse(tab,
               Downloading(tab->GetBrowserWindowInterface()->GetProfile()));
}

void Archive::WaitFor(base::TimeDelta delay) {
  sweep_.Start(FROM_HERE,
               std::max(delay, quiet_until_ - base::TimeTicks::Now()), this,
               &Archive::Sweep);
}

void Archive::StartQuiet() {
  clock_ = UseClock();
  clock_ticks_ = base::TimeTicks::Now();
  quiet_until_ = clock_ticks_ + kQuiet;
  WaitFor(kQuiet);
}

void Archive::OnSuspend() {
  sweep_.Stop();
}

void Archive::OnResume() {
  // The ticks can stand still during sleep. That time counts as not used.
  StartQuiet();
}

void Archive::FollowClock() {
  const base::Time now = UseClock();
  const base::TimeTicks ticks = base::TimeTicks::Now();
  const base::TimeDelta set = (now - clock_) - (ticks - clock_ticks_);
  clock_ = now;
  clock_ticks_ = ticks;
  if (set.magnitude() < kClockSet)
    return;
  // No tab gets older by this, and none was used in the future.
  for (auto* tab : OpenTabs()) {
    auto& data = OpenTabData::From(tab);
    data.SetLastUsed(
        tab, std::min(now, data.last_used() + std::max(set, base::TimeDelta())));
  }
}

void Archive::AdvanceForTesting(base::TimeDelta delta, bool jump) {
  AdvanceUseClock(delta);
  if (!jump) {
    clock_ += delta;
    quiet_until_ -= delta;
  }
  Sweep();
}

bool Archive::Due(const Panes& panes,
                  const std::set<content::WebContents*>& downloading,
                  base::Time* when) const {
  const int hours = profile_->GetPrefs()->GetInteger(kArchiveHoursPref);
  if (hours == 0)
    return false;
  const base::Time now = UseClock();
  base::Time used;
  for (auto* pane : panes)
    used = std::max(used, OpenTabData::From(pane).last_used());
  if (const base::Time due = used + base::Hours(hours); due > now) {
    *when = std::min(*when, due);
    return false;
  }
  if (std::ranges::any_of(panes, [&](auto* pane) {
        return !InUse(pane, downloading).empty();
      })) {
    *when = std::min(*when, now + kRetry);
    return false;
  }
  return true;
}

void Archive::Sweep() {
  FollowClock();
  const int hours = profile_->GetPrefs()->GetInteger(kArchiveHoursPref);
  if (hours == 0 || !writing_.empty())
    return;
  if (base::TimeTicks::Now() < quiet_until_)
    return WaitFor(base::TimeDelta());
  // The sidebar is still loading, takes an import or was not restored.
  if (!SidebarStore::For(profile_)->Refusal().empty())
    return WaitFor(kRetry);

  // A tab that opens later is not due before this either.
  const base::Time now = UseClock();
  base::Time next = now + base::Hours(hours);
  const auto downloading = Downloading(profile_);
  std::vector<Panes> due;
  for (auto* tab : OpenTabs()) {
    const Panes panes = tab->IsSplit() ? SplitPanes(tab) : Panes{tab};
    if (OpenTabData::From(tab).kind() == TabKind::kNormal &&
        panes.front() == tab && Due(panes, downloading, &next)) {
      due.push_back(panes);
    }
  }
  more_ = due.size() > kBatch;
  if (more_) {
    due.resize(kBatch);
    next = now + kNextBatch;
  }
  if (due.empty())
    return WaitFor(next - now);

  std::vector<ArchiveEntry> entries;
  std::vector<std::vector<tabs::TabHandle>> groups;
  for (const auto& panes : due) {
    auto& group = groups.emplace_back();
    for (auto* pane : panes) {
      entries.push_back(Capture(pane, ArchiveReason::kUnused));
      writing_.insert(entries.back().id);
      group.push_back(pane->GetHandle());
    }
  }
  database_.AsyncCall(&ArchiveDatabase::Add)
      .WithArgs(std::move(entries))
      .Then(base::BindOnce(&Archive::Written, weak_.GetWeakPtr(),
                           std::move(groups), next - now));
}

void Archive::Written(std::vector<std::vector<tabs::TabHandle>> groups,
                      base::TimeDelta next,
                      bool written) {
  const auto untouched = std::exchange(writing_, {});
  // The tabs stay open when the disk is full.
  if (!written)
    return WaitFor(kRetry);

  const auto downloading = Downloading(profile_);
  bool closed = false;
  for (const auto& group : groups) {
    Panes panes;
    for (auto handle : group) {
      if (auto* tab = handle.Get())
        panes.push_back(tab);
    }
    // Somebody may have come back to a tab while its entry was written. The
    // entry of a tab that stays is hidden, as for every open tab.
    base::Time ignored;
    if (panes.size() != group.size() ||
        base::TimeTicks::Now() < quiet_until_ ||
        !std::ranges::all_of(panes,
                             [&](auto* pane) {
                               return untouched.contains(OpenTabData::Id(pane));
                             }) ||
        !Due(panes, downloading, &ignored)) {
      continue;
    }
    for (auto handle : group) {
      // Closing one pane can take the other with it.
      auto* pane = handle.Get();
      if (!pane)
        continue;
      const std::string id = OpenTabData::Id(pane);
      closing_.insert(handle);
      if (!profile_->GetPrefs()->GetBoolean(kArchiveNotedPref))
        note_.push_back(id);
      closed = true;
      pane->GetBrowserWindowInterface()->GetTabStripModel()->CloseTab(
          handle, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
    }
  }
  if (closed)
    changed_.Notify();
  WaitFor(next);
}

std::vector<std::string> Archive::TakeNote() {
  profile_->GetPrefs()->SetBoolean(kArchiveNotedPref, true);
  return std::exchange(note_, {});
}

base::CallbackListSubscription Archive::Observe(base::RepeatingClosure changed) {
  return changed_.Add(std::move(changed));
}

void Archive::Query(ArchiveQuery query,
                    BrowserWindowInterface* window,
                    base::OnceCallback<void(ArchiveResult)> done) {
  query.hidden_spaces = LockedSpaces(window);
  for (auto* tab : OpenTabs())
    query.hidden_ids.push_back(OpenTabData::Id(tab));
  database_.AsyncCall(&ArchiveDatabase::Query)
      .WithArgs(std::move(query))
      .Then(std::move(done));
}

void Archive::Restore(BrowserWindowInterface* window,
                      std::vector<std::string> ids,
                      std::string space,
                      bool select,
                      base::OnceCallback<void(Restored)> done) {
  database_.AsyncCall(&ArchiveDatabase::Load)
      .WithArgs(std::move(ids))
      .Then(base::BindOnce(&Archive::Loaded, weak_.GetWeakPtr(),
                           window->GetWeakPtr(), std::move(space), select,
                           std::move(done)));
}

void Archive::Loaded(base::WeakPtr<BrowserWindowInterface> window,
                     std::string space,
                     bool select,
                     base::OnceCallback<void(Restored)> done,
                     std::vector<ArchiveEntry> entries) {
  Restored result;
  std::vector<std::string> opened;
  // Newest first, the reverse of how they left. Each tab finds the neighbors
  // that it had.
  for (const auto& entry : entries) {
    if (OpenTabData::Find(profile_, entry.id))
      continue;
    // Only an Essential has no Space.
    const std::string& target = space.empty() ? entry.space : space;
    auto* owner = WindowFor(window.get(), target);
    if (!owner) {
      result.homeless.push_back(entry.id);
      continue;
    }
    if (WindowSpaces::From(owner).Locked(target))
      continue;
    auto* tab = Reopen(owner, entry, space);
    if (!tab) {
      result.damaged.push_back(entry.id);
      continue;
    }
    if (select && opened.empty()) {
      ActivateInWindow(owner, tab);
      if (owner != window.get())
        owner->GetWindow()->Activate();
    }
    opened.push_back(entry.id);
  }
  result.count = static_cast<int>(opened.size());
  ForgetClosed(opened);
  std::move(done).Run(std::move(result));
}

BrowserWindowInterface* Archive::WindowFor(BrowserWindowInterface* window,
                                           const std::string& space) const {
  auto takes = [&](BrowserWindowInterface* other) {
    auto* spaces = WindowSpaces::MaybeFrom(other);
    return spaces && other->GetProfile() == profile_ && !spaces->little() &&
           !spaces->closing() && (space.empty() || spaces->Find(space));
  };
  if (window && takes(window))
    return window;
  const auto windows = GetAllBrowserWindowInterfaces();
  const auto it = std::ranges::find_if(windows, takes);
  return it == windows.end() ? nullptr : *it;
}

tabs::TabInterface* Archive::Reopen(BrowserWindowInterface* window,
                                    const ArchiveEntry& entry,
                                    const std::string& space) {
  if (!base::Uuid::ParseLowercase(entry.id).is_valid())
    return nullptr;
  std::vector<sessions::SerializedNavigationEntry> pages;
  int current = 0;
  for (size_t i = 0; i < entry.pages.size(); ++i) {
    const auto state =
        base::Pickle::WithUnownedBuffer(base::as_byte_span(entry.pages[i].state));
    base::PickleIterator reader(state);
    sessions::SerializedNavigationEntry page;
    const bool shown = static_cast<int>(i) == entry.page;
    if (!page.ReadFromPickle(&reader) || !page.virtual_url().is_valid()) {
      page = sessions::SerializedNavigationEntry();
      // The entry itself also has the address of the page that was open.
      if (shown) {
        page.set_virtual_url(GURL(entry.url));
        page.set_title(entry.title);
      }
    }
    page.set_index(static_cast<int>(pages.size()));
    if (page.virtual_url().is_valid())
      pages.push_back(std::move(page));
    // Without it, this is the page before it.
    if (shown)
      current = std::max(0, static_cast<int>(pages.size()) - 1);
  }
  if (pages.empty())
    return nullptr;

  const base::DictValue plain = base::DictValue()
                                    .Set("id", entry.id)
                                    .Set("space", entry.space)
                                    .Set("container", entry.container);
  // A record that the sidebar cannot read keeps only the place of the tab.
  auto read = ReadTabRecord({{kTabKey, entry.record}});
  base::DictValue record = read.has_value() ? *std::move(read) : plain.Clone();
  record.Merge(plain.Clone());
  const auto* pinned = record.FindString("pin");
  if (!pinned || !GURL(*pinned).is_valid()) {
    for (const auto* key : {"pin", "title", "folder", "live_item"})
      record.Remove(key);
    if (entry.space.empty())
      record.Set("space", WindowSpaces::From(window).active());
  }
  if (!space.empty()) {
    record.Set("space", space);
    record.Remove("folder");
    record.Remove("live_item");
    if (entry.space.empty())
      record.Remove("pin");
  }
  const bool pin = record.contains("pin");
  auto* strip = window->GetTabStripModel();
  auto* contents = chrome::AddRestoredTab(
      window, pages, strip->count(), current, /*extension_app_id=*/{},
      /*group=*/std::nullopt, /*select=*/false, pin, base::TimeTicks::Now(),
      base::Time::Now(), /*session_storage_namespace=*/nullptr,
      sessions::SerializedUserAgentOverride(),
      {{kTabKey, base::WriteJson(record).value()}},
      /*from_session_restore=*/false, /*is_active_browser=*/std::nullopt);
  auto* tab = tabs::TabInterface::GetFromContents(contents);
  // A chosen Space takes it at the top, as it takes a new tab.
  if (!space.empty())
    return tab;

  const auto& data = OpenTabData::From(tab);
  const std::string id = OpenTabData::Id(tab);
  MoveTarget target{.section = data.kind(),
                    .space = data.space(),
                    .folder = data.folder().value_or("")};
  auto beside = [&](const std::string& neighbor, bool before) {
    target.neighbor = neighbor;
    target.before = before;
    return !neighbor.empty() && MoveItems(window, {id}, target).empty();
  };
  if (beside(entry.next, true) || beside(entry.previous, false))
    return tab;
  std::vector<std::string> siblings;
  for (auto* other : SidebarTabs(window)) {
    if (other != tab && SamePlace(data, OpenTabData::From(other)))
      siblings.push_back(OpenTabData::Id(other));
  }
  const size_t place = static_cast<size_t>(entry.position);
  if (place < siblings.size())
    beside(siblings[place], true);
  else if (!siblings.empty())
    beside(siblings.back(), false);
  return tab;
}

std::vector<std::string> Archive::LockedSpaces(BrowserWindowInterface* window) {
  std::vector<std::string> locked;
  const auto& spaces = WindowSpaces::From(window);
  for (const auto& space : spaces.all()) {
    if (spaces.Locked(space.id))
      locked.push_back(space.id);
  }
  return locked;
}

void Archive::Delete(std::vector<std::string> ids, base::OnceClosure done) {
  database_.AsyncCall(&ArchiveDatabase::Remove)
      .WithArgs(std::move(ids))
      .Then(Removing().Then(std::move(done)));
}

void Archive::Clear(BrowserWindowInterface* window,
                    base::Time begin,
                    base::OnceClosure done) {
  // Nobody can see the tabs of a locked Space, so nobody can mean them.
  database_.AsyncCall(&ArchiveDatabase::Clear)
      .WithArgs(begin, base::Time::Max(), LockedSpaces(window))
      .Then(Removing().Then(std::move(done)));
}

void Archive::ForgetSite(const std::string& domain) {
  database_.AsyncCall(&ArchiveDatabase::ForgetSite)
      .WithArgs(domain)
      .Then(Removing());
}

void Archive::ForgetHistory(base::Time begin,
                            base::Time end,
                            base::OnceClosure done) {
  database_.AsyncCall(&ArchiveDatabase::Forget)
      .WithArgs(begin, end, std::nullopt)
      .Then(Removing().Then(std::move(done)));
}

void Archive::OnHistoryDeletions(history::HistoryService*,
                                 const history::DeletionInfo& deletion) {
  // History expires after a few months. The Archive does not.
  if (deletion.is_from_expiration())
    return;
  // The same rules as for the recently closed tabs in
  // navigation_entry_remover.cc.
  base::Time begin = base::Time::Min();
  base::Time end = base::Time::Max();
  std::optional<std::vector<std::string>> urls;
  if (!deletion.IsAllHistory()) {
    if (deletion.time_range().IsValid()) {
      begin = deletion.time_range().begin();
      if (!deletion.time_range().end().is_null())
        end = deletion.time_range().end();
      if (deletion.restrict_urls()) {
        urls.emplace();
        for (const auto& url : *deletion.restrict_urls())
          urls->push_back(url.spec());
      }
    } else {
      urls.emplace();
      for (const auto& row : deletion.deleted_rows())
        urls->push_back(row.url().spec());
    }
  }
  database_.AsyncCall(&ArchiveDatabase::Forget)
      .WithArgs(begin, end, std::move(urls))
      .Then(Removing());
}

base::OnceCallback<void(std::vector<std::string>)> Archive::Removing() {
  // A tab whose entry is on its way to the disk stays open. Its entry can be
  // one of those that go.
  writing_.clear();
  return base::BindOnce(&Archive::Removed, weak_.GetWeakPtr());
}

void Archive::Removed(std::vector<std::string> ids) {
  if (ids.empty())
    return;
  ForgetClosed(ids);
  changed_.Notify();
}

void Archive::ForgetClosed(const std::vector<std::string>& ids) {
  auto* service = TabRestoreServiceFactory::GetForProfile(profile_);
  if (!service || ids.empty())
    return;
  if (!service->IsLoaded()) {
    // The last session can hold them too.
    forget_closed_.insert(ids.begin(), ids.end());
    if (!closed_tabs_.IsObserving())
      closed_tabs_.Observe(service);
    service->LoadTabsFromLastSession();
  }
  // The service cannot remove one tab of a closed window. It can remove every
  // page of it, which are known by their address and time.
  std::set<std::pair<std::string, base::Time>> pages;
  for (const auto& entry : service->entries()) {
    ForEachClosedTab(*entry, [&](const std::string& id, const auto& history) {
      if (!std::ranges::contains(ids, id))
        return;
      for (const auto& page : history)
        pages.emplace(page.virtual_url().spec(), page.timestamp());
    });
  }
  if (pages.empty())
    return;
  service->DeleteNavigationEntries(base::BindRepeating(
      [](const std::set<std::pair<std::string, base::Time>>& gone,
         const sessions::SerializedNavigationEntry& page) {
        return gone.contains({page.virtual_url().spec(), page.timestamp()});
      },
      std::move(pages)));
}

void Archive::ForgetClosedEntry(SessionID id) {
  std::vector<std::string> ids;
  for (const auto& entry :
       TabRestoreServiceFactory::GetForProfile(profile_)->entries()) {
    if (entry->id == id) {
      ForEachClosedTab(*entry, [&](const std::string& tab, const auto&) {
        ids.push_back(tab);
      });
    }
  }
  Delete(std::move(ids), base::DoNothing());
}

void Archive::TabRestoreServiceLoaded(sessions::TabRestoreService*) {
  const auto ids = std::exchange(forget_closed_, {});
  ForgetClosed({ids.begin(), ids.end()});
}

void Archive::TabRestoreServiceDestroyed(sessions::TabRestoreService*) {
  closed_tabs_.Reset();
}

}  // namespace open_desktop
