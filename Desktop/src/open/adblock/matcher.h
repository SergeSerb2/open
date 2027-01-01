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
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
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
// The matcher sequence (USER_BLOCKING, SKIP_ON_SHUTDOWN) runs every engine
// call: proxies, loaders, checks, cosmetic queries and matcher state updates.
// The two accessors return that one runner until the priority lane exists
// (§7.6 lane rule 2): the cosmetics host and the service's state updates use
// AdBlockCosmeticsTaskRunner(); proxies and sockets use
// AdBlockMatcherTaskRunner().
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

// One Profile's matching state (adblock-fork §6.3, §6.7). Construction and
// the reference count are thread-safe; everything else runs on the matcher
// sequence. Proxies, loaders and the cosmetics host keep a reference, so
// nothing off the UI thread holds a UI-bound pointer (review 100-8).
class Matcher : public base::RefCountedThreadSafe<Matcher> {
 public:
  Matcher();
  Matcher(const Matcher&) = delete;
  Matcher& operator=(const Matcher&) = delete;

  // State updates, posted by the UI-thread service. The old engine
  // reference drops here; its deleter frees it on the build runner.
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
  // One network check (G-1: never on the UI or IO thread). A null engine
  // or an invalid URL allows. An empty source counts as a third party.
  open_adblock::OpenBlockerResult Check(const GURL& url,
                                        const GURL& source_url,
                                        open_adblock::OpenRequestType type,
                                        uint32_t max_input_bytes) const;
  open_adblock::OpenCosmeticResources Cosmetic(const GURL& document_url) const;
  std::vector<std::string> HiddenSelectors(
      const std::vector<std::string>& classes,
      const std::vector<std::string>& ids,
      const std::vector<std::string>& exceptions) const;

 private:
  class ColdHoldQueue;
  static ColdHoldQueue& ColdHolds();
  friend class base::RefCountedThreadSafe<Matcher>;
  ~Matcher();

  SEQUENCE_CHECKER(sequence_checker_);
  std::shared_ptr<const EngineHolder> engine_;
  bool enabled_ = false;
  bool first_load_pending_ = false;
  bool initial_load_completed_ = false;
  base::flat_set<std::string> exclusions_;
};

}  // namespace open_desktop::adblock

#endif  // OPEN_ADBLOCK_MATCHER_H_
