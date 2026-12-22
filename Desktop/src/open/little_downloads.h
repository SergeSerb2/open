#ifndef OPEN_LITTLE_DOWNLOADS_H_
#define OPEN_LITTLE_DOWNLOADS_H_

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/download/public/common/download_item.h"
#include "content/public/browser/download_manager.h"
#include "open/sidebar.mojom.h"

class Profile;

namespace open_desktop {

class Panel;

struct DownloadSnapshot {
  DownloadSnapshot();
  DownloadSnapshot(const DownloadSnapshot&);
  DownloadSnapshot(DownloadSnapshot&&);
  DownloadSnapshot& operator=(const DownloadSnapshot&);
  DownloadSnapshot& operator=(DownloadSnapshot&&);
  ~DownloadSnapshot();

  mojom::DownloadRing ring = mojom::DownloadRing::kNone;
  mojom::DownloadBadge badge = mojom::DownloadBadge::kNone;
  double progress = -1.0;
  uint32_t active_count = 0;
  int32_t remaining_seconds = -1;
  std::string filename;
  bool needs_answer = false;
  std::string attention_guid;
  uint32_t complete_seq = 0;
  bool just_completed = false;
  uint32_t event_seq = 0;
  mojom::DownloadEventKind event_kind = mojom::DownloadEventKind::kNone;
  std::string event_filename;

  bool operator==(const DownloadSnapshot&) const = default;
};

// Single profile-scoped download observer shared by every sidebar of the
// profile and by LittleDownloads. Attached directly to `Profile` (never
// GetOriginalProfile), so Private windows see only their own downloads.
class DownloadTracker : public base::SupportsUserData::Data,
                        public content::DownloadManager::Observer,
                        public download::DownloadItem::Observer {
 public:
  enum class ItemEvent { kCreated, kUpdated, kRemoved, kCleared };
  using ItemCallback =
      base::RepeatingCallback<void(ItemEvent, download::DownloadItem*)>;

  static DownloadTracker* For(Profile* profile);

  explicit DownloadTracker(Profile* profile);
  DownloadTracker(const DownloadTracker&) = delete;
  DownloadTracker& operator=(const DownloadTracker&) = delete;
  ~DownloadTracker() override;

  base::CallbackListSubscription Observe(base::RepeatingClosure callback);
  base::CallbackListSubscription ObserveItems(ItemCallback callback);

  DownloadSnapshot Snapshot() const;
  bool HasIndicator() const;
  void MarkSeen();
  void AcknowledgeItem(const std::string& guid);
  void SetDownloadsViewVisible(const void* viewer, bool visible);
  void FlushPendingAutoPrompts();

 private:
  using Item = download::DownloadItem;

  struct TrackedState {
    Item::DownloadState state = Item::IN_PROGRESS;
    bool paused = false;
    bool needs_answer = false;
  };

  struct NoticeEntry {
    std::string guid;
    std::string filename;
  };

  void OnDownloadCreated(content::DownloadManager*, Item* item) override;
  void ManagerGoingDown(content::DownloadManager*) override;
  void OnDownloadUpdated(Item* item) override;
  void OnDownloadDestroyed(Item* item) override;
  void OnDownloadRemoved(Item* item) override;

  void QueueAutoPrompt(const std::string& guid);
  void EraseAutoPrompt(const std::string& guid);
  void RecordEvent(mojom::DownloadEventKind kind, const std::string& filename);
  void Notify(bool immediate);
  void Emit();

  static void UpsertNotice(std::vector<NoticeEntry>& list,
                           const std::string& guid,
                           const std::string& filename);
  static bool EraseNotice(std::vector<NoticeEntry>& list,
                          const std::string& guid);

  raw_ptr<Profile> profile_;
  base::ScopedObservation<content::DownloadManager,
                          content::DownloadManager::Observer>
      manager_{this};
  base::ScopedMultiSourceObservation<Item, Item::Observer> items_{this};
  std::map<std::string, TrackedState> tracked_;
  // Resumable downloads restored from history; stay silent until resumed.
  std::set<std::string> dormant_restored_;
  // Downloads started in a Little window; observed for LittleDownloads cards
  // (and per-item warning auto-prompt tracking) but excluded from sidebar state.
  std::map<std::string, bool> little_needs_answer_;
  // GUIDs that transitioned into an unresolved warning and wait for a visible,
  // non-minimized window to auto-open the bubble once.
  std::vector<std::string> pending_auto_prompts_;
  // Ordered per-download notices (newest at back) so removals fall back to the
  // next remaining file name accurately.
  std::vector<NoticeEntry> unseen_done_;
  std::vector<NoticeEntry> unseen_failed_;
  std::vector<NoticeEntry> active_attention_;
  std::set<const void*> downloads_viewers_;
  uint32_t complete_seq_ = 0;
  base::TimeTicks last_complete_time_;
  uint32_t event_seq_ = 0;
  mojom::DownloadEventKind event_kind_ = mojom::DownloadEventKind::kNone;
  std::string event_filename_;

  base::TimeTicks last_emit_;
  DownloadSnapshot last_emitted_;
  base::OneShotTimer throttle_timer_;
  base::RepeatingClosureList changed_;
  base::RepeatingCallbackList<void(ItemEvent, Item*)> item_events_;
};

class LittleDownloads {
 public:
  explicit LittleDownloads(Panel* panel);
  ~LittleDownloads();
  const std::vector<raw_ptr<download::DownloadItem>>& items() const {
    return items_;
  }
  void Activate(const std::string& action);

 private:
  using Item = download::DownloadItem;
  void OnItemEvent(DownloadTracker::ItemEvent event, Item* item);

  raw_ptr<Panel> panel_;
  std::vector<raw_ptr<Item>> items_;
  base::CallbackListSubscription subscription_;
};

}  // namespace open_desktop

#endif  // OPEN_LITTLE_DOWNLOADS_H_
