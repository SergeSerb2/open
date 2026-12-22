#include "open/little_downloads.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include "base/functional/bind.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/download_item_utils.h"
#include "open/download_bubble.h"
#include "open/panels.h"
#include "open/tab_actions.h"

namespace open_desktop {
namespace {

constexpr base::TimeDelta kMinUpdateInterval = base::Milliseconds(250);
constexpr base::TimeDelta kCheckDuration = base::Milliseconds(900);

std::string ItemFilename(const download::DownloadItem* item) {
  std::string name =
      item->GetFileNameToReportUser().BaseName().AsUTF8Unsafe();
  if (name.empty()) {
    name = item->GetTargetFilePath().BaseName().AsUTF8Unsafe();
  }
  return name;
}

bool NeedsAnswer(const download::DownloadItem* item) {
  if (item->GetState() == download::DownloadItem::CANCELLED) {
    return false;
  }
  if (item->IsDangerous()) {
    return true;
  }
  const auto insecure = item->GetInsecureDownloadStatus();
  return insecure == download::DownloadItem::InsecureDownloadStatus::WARN ||
         insecure == download::DownloadItem::InsecureDownloadStatus::BLOCK;
}

bool IsLittleWindowDownload(download::DownloadItem* item) {
  auto* contents = content::DownloadItemUtils::GetWebContents(item);
  auto* tab =
      contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
  auto* browser = tab ? tab->GetBrowserWindowInterface() : nullptr;
  return browser && WindowSpaces::From(browser).little();
}

bool IsResumableHistoryItem(const download::DownloadItem* item) {
  return item->CanResume() ||
         item->GetState() == download::DownloadItem::IN_PROGRESS ||
         item->GetState() == download::DownloadItem::INTERRUPTED;
}

// Quantize progress to 0.5% steps so byte-by-byte noise does not schedule
// redundant repaints.
double QuantizeProgress(int64_t received, int64_t total) {
  if (total <= 0) {
    return -1.0;
  }
  const double raw = std::clamp(
      static_cast<double>(received) / static_cast<double>(total), 0.0, 1.0);
  return std::round(raw * 200.0) / 200.0;
}

}  // namespace

DownloadSnapshot::DownloadSnapshot() = default;
DownloadSnapshot::DownloadSnapshot(const DownloadSnapshot&) = default;
DownloadSnapshot::DownloadSnapshot(DownloadSnapshot&&) = default;
DownloadSnapshot& DownloadSnapshot::operator=(const DownloadSnapshot&) =
    default;
DownloadSnapshot& DownloadSnapshot::operator=(DownloadSnapshot&&) = default;
DownloadSnapshot::~DownloadSnapshot() = default;

// static
void DownloadTracker::UpsertNotice(std::vector<NoticeEntry>& list,
                                   const std::string& guid,
                                   const std::string& filename) {
  std::erase_if(list, [&](const NoticeEntry& e) { return e.guid == guid; });
  list.push_back({.guid = guid, .filename = filename});
}

// static
bool DownloadTracker::EraseNotice(std::vector<NoticeEntry>& list,
                                  const std::string& guid) {
  return std::erase_if(list,
                       [&](const NoticeEntry& e) { return e.guid == guid; }) >
         0;
}

// static
DownloadTracker* DownloadTracker::For(Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  static int key = 0;
  if (auto* existing =
          static_cast<DownloadTracker*>(profile->GetUserData(&key))) {
    return existing;
  }
  auto tracker = std::make_unique<DownloadTracker>(profile);
  auto* raw = tracker.get();
  profile->SetUserData(&key, std::move(tracker));
  return raw;
}

DownloadTracker::DownloadTracker(Profile* profile) : profile_(profile) {
  if (auto* manager = profile->GetDownloadManager()) {
    manager_.Observe(manager);
    content::DownloadManager::DownloadVector existing;
    manager->GetAllDownloads(&existing);
    for (Item* item : existing) {
      if (item->IsTransient()) {
        continue;
      }
      const std::string guid = item->GetGuid();
      if (IsLittleWindowDownload(item)) {
        if (!items_.IsObservingSource(item)) {
          items_.AddObservation(item);
        }
        little_needs_answer_[guid] = NeedsAnswer(item);
        continue;
      }
      if (item->GetDownloadCreationType() == Item::TYPE_HISTORY_IMPORT) {
        if (IsResumableHistoryItem(item)) {
          items_.AddObservation(item);
          dormant_restored_.insert(guid);
        }
        continue;
      }
      const bool needs_answer = NeedsAnswer(item);
      const bool active = item->GetState() == Item::IN_PROGRESS || needs_answer;
      if (!active) {
        continue;
      }
      items_.AddObservation(item);
      tracked_[guid] = {
          .state = item->GetState(),
          .paused = item->IsPaused(),
          .needs_answer = needs_answer,
      };
      if (needs_answer) {
        UpsertNotice(active_attention_, guid, ItemFilename(item));
      }
    }
  }
}

DownloadTracker::~DownloadTracker() {
  throttle_timer_.Stop();
}

base::CallbackListSubscription DownloadTracker::Observe(
    base::RepeatingClosure callback) {
  return changed_.Add(std::move(callback));
}

base::CallbackListSubscription DownloadTracker::ObserveItems(
    ItemCallback callback) {
  return item_events_.Add(std::move(callback));
}

void DownloadTracker::QueueAutoPrompt(const std::string& guid) {
  if (!std::ranges::contains(pending_auto_prompts_, guid)) {
    pending_auto_prompts_.push_back(guid);
  }
  FlushPendingAutoPrompts();
}

void DownloadTracker::EraseAutoPrompt(const std::string& guid) {
  std::erase(pending_auto_prompts_, guid);
}

void DownloadTracker::FlushPendingAutoPrompts() {
  if (pending_auto_prompts_.empty() || !profile_) {
    return;
  }
  auto* manager = profile_->GetDownloadManager();
  if (!manager) {
    pending_auto_prompts_.clear();
    return;
  }
  std::vector<std::string> remaining;
  for (const std::string& guid : pending_auto_prompts_) {
    Item* item = manager->GetDownloadByGuid(guid);
    if (!item || !NeedsAnswer(item)) {
      continue;
    }
    if (!TryAutoOpenDownloadWarning(profile_.get(), item)) {
      remaining.push_back(guid);
    }
  }
  pending_auto_prompts_ = std::move(remaining);
}

void DownloadTracker::RecordEvent(mojom::DownloadEventKind kind,
                                  const std::string& filename) {
  ++event_seq_;
  event_kind_ = kind;
  event_filename_ = filename;
}

void DownloadTracker::OnDownloadCreated(content::DownloadManager*, Item* item) {
  if (item->IsTransient()) {
    return;
  }
  const std::string guid = item->GetGuid();
  if (IsLittleWindowDownload(item)) {
    // Observe every item a Little card may hold so progress updates and
    // removal/destruction notifications always reach LittleDownloads.
    if (!items_.IsObservingSource(item)) {
      items_.AddObservation(item);
    }
    const bool needs_answer = NeedsAnswer(item);
    little_needs_answer_[guid] = needs_answer;
    item_events_.Notify(ItemEvent::kCreated, item);
    if (needs_answer) {
      QueueAutoPrompt(guid);
    }
    return;
  }
  item_events_.Notify(ItemEvent::kCreated, item);
  if (item->GetDownloadCreationType() == Item::TYPE_HISTORY_IMPORT) {
    if (IsResumableHistoryItem(item)) {
      if (!items_.IsObservingSource(item)) {
        items_.AddObservation(item);
      }
      dormant_restored_.insert(guid);
    }
    return;
  }
  if (!items_.IsObservingSource(item)) {
    items_.AddObservation(item);
  }
  const TrackedState curr{
      .state = item->GetState(),
      .paused = item->IsPaused(),
      .needs_answer = NeedsAnswer(item),
  };
  tracked_[guid] = curr;
  const std::string filename = ItemFilename(item);
  const bool downloads_open = !downloads_viewers_.empty();
  if (curr.needs_answer) {
    UpsertNotice(active_attention_, guid, filename);
    RecordEvent(mojom::DownloadEventKind::kNeedsAnswer, filename);
    QueueAutoPrompt(guid);
  } else if (curr.state == Item::IN_PROGRESS) {
    RecordEvent(mojom::DownloadEventKind::kStarted, filename);
  } else if (curr.state == Item::COMPLETE) {
    if (!downloads_open) {
      UpsertNotice(unseen_done_, guid, filename);
      ++complete_seq_;
      last_complete_time_ = base::TimeTicks::Now();
    }
    RecordEvent(mojom::DownloadEventKind::kFinished, filename);
  } else if (curr.state == Item::INTERRUPTED) {
    if (!downloads_open) {
      UpsertNotice(unseen_failed_, guid, filename);
    }
    RecordEvent(mojom::DownloadEventKind::kFailed, filename);
  }
  Notify(/*immediate=*/true);
}

void DownloadTracker::ManagerGoingDown(content::DownloadManager*) {
  throttle_timer_.Stop();
  items_.RemoveAllObservations();
  manager_.Reset();
  tracked_.clear();
  dormant_restored_.clear();
  little_needs_answer_.clear();
  pending_auto_prompts_.clear();
  unseen_done_.clear();
  unseen_failed_.clear();
  active_attention_.clear();
  item_events_.Notify(ItemEvent::kCleared, nullptr);
  changed_.Notify();
}

void DownloadTracker::OnDownloadUpdated(Item* item) {
  item_events_.Notify(ItemEvent::kUpdated, item);
  const std::string guid = item->GetGuid();
  if (auto little_it = little_needs_answer_.find(guid);
      little_it != little_needs_answer_.end()) {
    const bool prev_needs_answer = little_it->second;
    const bool curr_needs_answer = NeedsAnswer(item);
    little_it->second = curr_needs_answer;
    if (!prev_needs_answer && curr_needs_answer) {
      QueueAutoPrompt(guid);
    } else if (prev_needs_answer && !curr_needs_answer) {
      EraseAutoPrompt(guid);
    }
    return;
  }

  // Restored history downloads stay silent until the user resumes them.
  if (dormant_restored_.contains(guid)) {
    if (item->GetState() == Item::CANCELLED) {
      dormant_restored_.erase(guid);
      return;
    }
    if (item->GetState() == Item::IN_PROGRESS && !item->IsPaused()) {
      dormant_restored_.erase(guid);
      const TrackedState curr{
          .state = item->GetState(),
          .paused = false,
          .needs_answer = NeedsAnswer(item),
      };
      tracked_[guid] = curr;
      const std::string filename = ItemFilename(item);
      if (curr.needs_answer) {
        UpsertNotice(active_attention_, guid, filename);
        RecordEvent(mojom::DownloadEventKind::kNeedsAnswer, filename);
        QueueAutoPrompt(guid);
      } else {
        RecordEvent(mojom::DownloadEventKind::kStarted, filename);
      }
      Notify(/*immediate=*/true);
    }
    return;
  }

  auto it = tracked_.find(guid);
  if (it == tracked_.end()) {
    return;
  }
  const TrackedState prev = it->second;
  const TrackedState curr{
      .state = item->GetState(),
      .paused = item->IsPaused(),
      .needs_answer = NeedsAnswer(item),
  };
  const bool state_changed = prev.state != curr.state ||
                             prev.paused != curr.paused ||
                             prev.needs_answer != curr.needs_answer;
  it->second = curr;

  const std::string filename = ItemFilename(item);
  const bool downloads_open = !downloads_viewers_.empty();
  if (!prev.needs_answer && curr.needs_answer) {
    UpsertNotice(active_attention_, guid, filename);
    RecordEvent(mojom::DownloadEventKind::kNeedsAnswer, filename);
    QueueAutoPrompt(guid);
  } else if (prev.needs_answer && !curr.needs_answer) {
    EraseNotice(active_attention_, guid);
    EraseAutoPrompt(guid);
  } else if (curr.needs_answer) {
    // Keep the filename up to date if it resolves after creation.
    for (auto& entry : active_attention_) {
      if (entry.guid == guid) {
        entry.filename = filename;
        break;
      }
    }
  }

  if (prev.state != Item::COMPLETE && curr.state == Item::COMPLETE) {
    EraseNotice(unseen_failed_, guid);
    if (!downloads_open) {
      UpsertNotice(unseen_done_, guid, filename);
      ++complete_seq_;
      last_complete_time_ = base::TimeTicks::Now();
    }
    RecordEvent(mojom::DownloadEventKind::kFinished, filename);
  } else if (prev.state != Item::INTERRUPTED &&
             curr.state == Item::INTERRUPTED) {
    if (!downloads_open && !curr.needs_answer) {
      UpsertNotice(unseen_failed_, guid, filename);
    }
    RecordEvent(mojom::DownloadEventKind::kFailed, filename);
  } else if (prev.state != Item::CANCELLED && curr.state == Item::CANCELLED) {
    EraseNotice(unseen_failed_, guid);
    EraseNotice(active_attention_, guid);
    EraseAutoPrompt(guid);
  } else if (prev.state == Item::INTERRUPTED &&
             curr.state == Item::IN_PROGRESS && !curr.needs_answer) {
    EraseNotice(unseen_failed_, guid);
    RecordEvent(mojom::DownloadEventKind::kStarted, filename);
  }

  Notify(/*immediate=*/state_changed);
}

void DownloadTracker::OnDownloadRemoved(Item* item) {
  OnDownloadDestroyed(item);
}

void DownloadTracker::OnDownloadDestroyed(Item* item) {
  item_events_.Notify(ItemEvent::kRemoved, item);
  if (items_.IsObservingSource(item)) {
    items_.RemoveObservation(item);
  }
  const std::string guid = item->GetGuid();
  little_needs_answer_.erase(guid);
  dormant_restored_.erase(guid);
  EraseAutoPrompt(guid);
  const bool had = tracked_.erase(guid) > 0;
  const bool removed_done = EraseNotice(unseen_done_, guid);
  const bool removed_failed = EraseNotice(unseen_failed_, guid);
  const bool removed_attention = EraseNotice(active_attention_, guid);
  if (had || removed_done || removed_failed || removed_attention) {
    Notify(/*immediate=*/true);
  }
}

void DownloadTracker::MarkSeen() {
  bool modified = false;
  if (!unseen_done_.empty()) {
    unseen_done_.clear();
    modified = true;
  }
  if (!unseen_failed_.empty()) {
    unseen_failed_.clear();
    modified = true;
  }
  if (!last_complete_time_.is_null()) {
    last_complete_time_ = base::TimeTicks();
    modified = true;
  }
  // Unresolved dangerous/insecure warnings stay until Keep/Discard or removal.
  if (modified) {
    Notify(/*immediate=*/true);
  }
}

void DownloadTracker::AcknowledgeItem(const std::string& guid) {
  const bool removed_failed = EraseNotice(unseen_failed_, guid);
  const bool removed_done = EraseNotice(unseen_done_, guid);
  if (removed_failed || removed_done) {
    Notify(/*immediate=*/true);
  }
}

void DownloadTracker::SetDownloadsViewVisible(const void* viewer,
                                              bool visible) {
  if (visible) {
    downloads_viewers_.insert(viewer);
    MarkSeen();
  } else {
    downloads_viewers_.erase(viewer);
  }
}

DownloadSnapshot DownloadTracker::Snapshot() const {
  DownloadSnapshot snap;
  uint32_t running_count = 0;
  bool running_unknown = false;
  int64_t running_received = 0;
  int64_t running_total = 0;
  bool has_remaining = false;
  base::TimeDelta max_remaining;

  uint32_t paused_count = 0;
  bool paused_unknown = false;
  int64_t paused_received = 0;
  int64_t paused_total = 0;

  for (const auto& source : items_.sources()) {
    const Item* item = source.get();
    const std::string guid = item->GetGuid();
    if (!tracked_.contains(guid)) {
      continue;
    }
    if (NeedsAnswer(item)) {
      continue;
    }
    if (item->GetState() != Item::IN_PROGRESS) {
      continue;
    }
    const int64_t total = item->GetTotalBytes();
    const int64_t received = std::max<int64_t>(0, item->GetReceivedBytes());
    const bool unknown = total <= 0 || item->PercentComplete() < 0;
    if (!item->IsPaused()) {
      ++running_count;
      if (unknown) {
        running_unknown = true;
      } else {
        running_received += received;
        running_total += total;
      }
      base::TimeDelta rem;
      if (item->TimeRemaining(&rem) && !rem.is_negative()) {
        if (!has_remaining || rem > max_remaining) {
          max_remaining = rem;
          has_remaining = true;
        }
      }
    } else {
      ++paused_count;
      if (unknown) {
        paused_unknown = true;
      } else {
        paused_received += received;
        paused_total += total;
      }
    }
  }

  if (running_count > 0) {
    snap.ring = mojom::DownloadRing::kRunning;
    snap.active_count = running_count;
    snap.progress =
        running_unknown ? -1.0
                        : QuantizeProgress(running_received, running_total);
    if (has_remaining && !running_unknown) {
      snap.remaining_seconds = static_cast<int32_t>(
          std::clamp<int64_t>(max_remaining.InSeconds(), 0, 86400 * 30));
    }
  } else if (paused_count > 0) {
    snap.ring = mojom::DownloadRing::kPaused;
    snap.active_count = paused_count;
    snap.progress =
        paused_unknown ? -1.0 : QuantizeProgress(paused_received, paused_total);
  }

  if (!active_attention_.empty()) {
    snap.badge = mojom::DownloadBadge::kWarning;
    snap.needs_answer = true;
    snap.attention_guid = active_attention_.back().guid;
    snap.filename = active_attention_.back().filename;
  } else if (!unseen_failed_.empty()) {
    snap.badge = mojom::DownloadBadge::kWarning;
    snap.needs_answer = false;
    snap.filename = unseen_failed_.back().filename;
  } else if (!unseen_done_.empty()) {
    snap.badge = mojom::DownloadBadge::kDone;
    snap.filename = unseen_done_.back().filename;
  }

  snap.complete_seq = complete_seq_;
  snap.just_completed =
      snap.ring == mojom::DownloadRing::kNone &&
      snap.badge == mojom::DownloadBadge::kDone &&
      !last_complete_time_.is_null() &&
      (base::TimeTicks::Now() - last_complete_time_) < kCheckDuration;
  snap.event_seq = event_seq_;
  snap.event_kind = event_kind_;
  snap.event_filename = event_filename_;
  return snap;
}

bool DownloadTracker::HasIndicator() const {
  const DownloadSnapshot snap = Snapshot();
  return snap.ring != mojom::DownloadRing::kNone ||
         snap.badge != mojom::DownloadBadge::kNone;
}

void DownloadTracker::Notify(bool immediate) {
  if (immediate) {
    throttle_timer_.Stop();
    Emit();
    return;
  }
  const DownloadSnapshot snap = Snapshot();
  if (snap == last_emitted_) {
    return;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  const base::TimeDelta elapsed = now - last_emit_;
  if (last_emit_.is_null() || elapsed >= kMinUpdateInterval) {
    throttle_timer_.Stop();
    Emit();
    return;
  }
  if (!throttle_timer_.IsRunning()) {
    throttle_timer_.Start(
        FROM_HERE, kMinUpdateInterval - elapsed,
        base::BindOnce(&DownloadTracker::Emit, base::Unretained(this)));
  }
}

void DownloadTracker::Emit() {
  last_emit_ = base::TimeTicks::Now();
  last_emitted_ = Snapshot();
  changed_.Notify();
}

LittleDownloads::LittleDownloads(Panel* panel) : panel_(panel) {
  if (auto* tracker = DownloadTracker::For(panel->window()->GetProfile())) {
    subscription_ = tracker->ObserveItems(base::BindRepeating(
        &LittleDownloads::OnItemEvent, base::Unretained(this)));
  }
}

LittleDownloads::~LittleDownloads() = default;

void LittleDownloads::OnItemEvent(DownloadTracker::ItemEvent event,
                                  Item* item) {
  if (event == DownloadTracker::ItemEvent::kCleared) {
    items_.clear();
    panel_->Update();
    return;
  }
  if (event == DownloadTracker::ItemEvent::kCreated) {
    auto* contents = content::DownloadItemUtils::GetWebContents(item);
    auto* tab =
        contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
    if (tab && tab->GetBrowserWindowInterface() == panel_->window()) {
      items_.push_back(item);
      panel_->Update();
    }
    return;
  }
  auto it = std::ranges::find(items_, item);
  if (it == items_.end()) {
    return;
  }
  if (event == DownloadTracker::ItemEvent::kRemoved) {
    items_.erase(it);
  }
  panel_->Update();
}

void LittleDownloads::Activate(const std::string& action) {
  for (auto it = items_.begin(); it != items_.end(); ++it) {
    Item* item = it->get();
    if (action == "reveal:" + item->GetGuid() &&
        item->GetState() == Item::COMPLETE) {
      item->ShowDownloadInShell();
      return;
    }
    if (action == "dismiss:" + item->GetGuid()) {
      items_.erase(it);
      if (!item->IsDone()) {
        item->Cancel(true);
      }
      panel_->Update();
      return;
    }
  }
}

}  // namespace open_desktop
