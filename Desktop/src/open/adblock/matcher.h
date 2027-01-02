// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef OPEN_ADBLOCK_MATCHER_H_
#define OPEN_ADBLOCK_MATCHER_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "open/adblock/rust/src/lib.rs.h"

class GURL;
namespace url {
class Origin;
}

namespace open_desktop::adblock {

// adblock-fork §7.7: a check matches at most this much of a URL (16 KiB).
inline constexpr uint32_t kMatchCapBytes = 16 * 1024;

// First-load requests share one process-wide queue. A full queue fails open.
inline constexpr size_t kMaxColdHolds = 128;
inline constexpr auto kColdHoldLimit = base::Milliseconds(1500);

// Process-wide sequences (adblock-fork §7.6, D-12). Each is created on first
// use; creating one starts no thread.
//
// The matcher sequence (USER_BLOCKING, SKIP_ON_SHUTDOWN) runs network checks,
// proxies, sockets and the cold-hold queue. The cosmetics sequence
// (USER_VISIBLE, SKIP_ON_SHUTDOWN) runs document and generic cosmetic queries
// concurrently against the Send + Sync Rust engine so cosmetics never serialize
// behind or stall network checks.
scoped_refptr<base::SequencedTaskRunner> AdBlockMatcherTaskRunner();
scoped_refptr<base::SequencedTaskRunner> AdBlockCosmeticsTaskRunner();
// The build runner (MayBlock, USER_VISIBLE, CONTINUE_ON_SHUTDOWN): input
// verification, builds, DAT reads and writes, and engine destruction (§6.6).
// One for all Profiles, so at most one build runs at a time.
scoped_refptr<base::SequencedTaskRunner> AdBlockBuildTaskRunner();

// The engine of one load; immutable once published. Made only through
// MakeEngineHolder(), whose deleter frees it on the build runner wherever
// the last reference drops (§6.6: a free takes 15 to 18 ms).
struct EngineHolder {
  explicit EngineHolder(rust::Box<open_adblock::OpenAdblockEngine> engine);
  ~EngineHolder();
  EngineHolder(const EngineHolder&) = delete;
  EngineHolder& operator=(const EngineHolder&) = delete;
  rust::Box<open_adblock::OpenAdblockEngine> engine;
};
std::shared_ptr<const EngineHolder> MakeEngineHolder(
    rust::Box<open_adblock::OpenAdblockEngine> engine);

// The site of |origin|. An opaque origin (a sandbox, also one from a CSP
// header) keeps the site it was made from as its precursor. Empty if it has
// none. The site switch stores the page URL's host, which is the same.
GURL SiteOf(const url::Origin& origin);

// An excluded domain covers the site and its subdomains.
bool HostIsExcluded(const base::flat_set<std::string>& exclusions,
                    std::string_view host);

// One Profile's matching state (adblock-fork §6.3, §6.7). Thread-safe across
// UI state updates, the matcher sequence (network checks, cold holds) and the
// cosmetics sequence (cosmetic queries). Proxies, loaders and the cosmetics
// host keep a reference, so nothing off the UI thread holds a UI-bound pointer
// (review 100-8).
class Matcher : public base::RefCountedThreadSafe<Matcher> {
 public:
  Matcher();
  Matcher(const Matcher&) = delete;
  Matcher& operator=(const Matcher&) = delete;

  // Thread-safe state updates, called by the UI-thread service/lists so both
  // the matcher and cosmetics sequences observe changes immediately. Any old
  // engine reference drops outside the lock; its deleter frees it on the build
  // runner.
  void SetEngine(std::shared_ptr<const EngineHolder> engine);
  void SetEnabled(bool enabled);
  void SetExclusions(base::flat_set<std::string> normalized_domains);
  // A load error also ends the initial wait.
  void SetFirstLoadPending(bool pending, bool completed = false);

  bool NeedsFirstEngineHold(std::string_view top_host) const;
  // Matcher sequence only. Call only for eligible subresources/subframes,
  // never main-frame navigations. The callback runs once on this sequence;
  // true means this request must fail open (deadline or queue limit).
  void HoldForFirstEngine(std::string top_host,
                          base::TimeTicks request_start,
                          base::OnceCallback<void(bool)> resume);

  // enabled, an engine loaded, and |top_host| not excluded.
  bool IsActiveFor(std::string_view top_host) const;
  // One network check (G-1: never on the UI or IO thread; matcher sequence). A
  // null engine or an invalid URL allows. An empty source counts as third
  // party.
  open_adblock::OpenBlockerResult Check(const GURL& url,
                                        const GURL& source_url,
                                        open_adblock::OpenRequestType type,
                                        uint32_t max_input_bytes) const;
  // Cosmetics sequence only.
  open_adblock::OpenCosmeticResources Cosmetic(const GURL& document_url) const;
  std::vector<std::string> HiddenSelectors(
      const std::vector<std::string>& classes,
      const std::vector<std::string>& ids,
      const std::vector<std::string>& exceptions) const;

 private:
  class ColdHoldQueue;
  static ColdHoldQueue& ColdHolds();
  std::shared_ptr<const EngineHolder> CurrentEngine() const;
  void NotifyColdHolds();
  friend class base::RefCountedThreadSafe<Matcher>;
  ~Matcher();

  mutable base::Lock state_lock_;
  std::shared_ptr<const EngineHolder> engine_ GUARDED_BY(state_lock_);
  bool enabled_ GUARDED_BY(state_lock_) = false;
  bool first_load_pending_ GUARDED_BY(state_lock_) = false;
  bool initial_load_completed_ GUARDED_BY(state_lock_) = false;
  std::shared_ptr<const base::flat_set<std::string>> exclusions_
      GUARDED_BY(state_lock_);
};

}  // namespace open_desktop::adblock

#endif  // OPEN_ADBLOCK_MATCHER_H_
