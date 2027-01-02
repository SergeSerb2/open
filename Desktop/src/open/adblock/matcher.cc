// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "open/adblock/matcher.h"

#include <algorithm>
#include <list>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "content/public/browser/browser_thread.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_util.h"

namespace open_desktop::adblock {

namespace {

scoped_refptr<base::SequencedTaskRunner>& MatcherRunner() {
  // Function-local statics are initialized once, thread-safely.
  static base::NoDestructor<scoped_refptr<base::SequencedTaskRunner>> runner(
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::TaskPriority::USER_BLOCKING,
           base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN}));
  return *runner;
}

scoped_refptr<base::SequencedTaskRunner>& CosmeticsRunner() {
  static base::NoDestructor<scoped_refptr<base::SequencedTaskRunner>> runner(
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN}));
  return *runner;
}

}  // namespace

// One queue and one deadline timer for the whole process, on the matcher
// sequence. Pending callbacks retain their matcher, never the UI service.
// Once a request leaves the queue, no delayed task retains its request data.
class Matcher::ColdHoldQueue {
 public:
  void Add(scoped_refptr<Matcher> matcher,
           std::string top_host,
           base::TimeTicks start,
           base::OnceCallback<void(bool)> resume) {
    DCHECK(AdBlockMatcherTaskRunner()->RunsTasksInCurrentSequence());
    const auto now = base::TimeTicks::Now();
    if (pending_.size() >= kMaxColdHolds || now >= start + kColdHoldLimit) {
      VLOG(1) << "AdBlock: cold_hold_skipped="
              << (pending_.size() >= kMaxColdHolds ? "queue_full" : "deadline");
      std::move(resume).Run(true);
      return;
    }
    pending_.push_back({std::move(matcher), std::move(top_host),
                        start + kColdHoldLimit, std::move(resume)});
    VLOG(1) << "AdBlock: cold_hold_queued pending=" << pending_.size()
            << " limit=" << kMaxColdHolds;
    ScheduleNext();
  }

  void FinishReady(Matcher* changed) {
    DCHECK(AdBlockMatcherTaskRunner()->RunsTasksInCurrentSequence());
    const auto now = base::TimeTicks::Now();
    std::list<Pending> completed;
    for (auto it = pending_.begin(); it != pending_.end();) {
      auto current = it++;
      if (now >= current->deadline ||
          (changed && current->matcher.get() == changed &&
           !changed->NeedsFirstEngineHold(current->top_host))) {
        completed.splice(completed.end(), pending_, current);
      }
    }
    // Erase and re-arm before callbacks: one can release a factory or cause
    // another state update. No iterator into pending_ survives a callback.
    ScheduleNext();
    for (auto& request : completed) {
      const auto released = base::TimeTicks::Now();
      const bool fail_open = released >= request.deadline;
      std::move(request.resume).Run(fail_open);
    }
  }

 private:
  struct Pending {
    scoped_refptr<Matcher> matcher;
    std::string top_host;
    base::TimeTicks deadline;
    base::OnceCallback<void(bool)> resume;
  };

  void ScheduleNext() {
    timer_.Stop();
    if (pending_.empty()) {
      return;
    }
    const auto next = std::min_element(pending_.begin(), pending_.end(),
                                       [](const Pending& a, const Pending& b) {
                                         return a.deadline < b.deadline;
                                       });
    timer_.Start(
        FROM_HERE,
        std::max(base::TimeDelta(), next->deadline - base::TimeTicks::Now()),
        base::BindOnce(&ColdHoldQueue::FinishReady, base::Unretained(this),
                       nullptr));
  }

  std::list<Pending> pending_;
  base::OneShotTimer timer_;
};

// static
Matcher::ColdHoldQueue& Matcher::ColdHolds() {
  static base::NoDestructor<ColdHoldQueue> queue;
  return *queue;
}

scoped_refptr<base::SequencedTaskRunner> AdBlockMatcherTaskRunner() {
  return MatcherRunner();
}

scoped_refptr<base::SequencedTaskRunner> AdBlockCosmeticsTaskRunner() {
  return CosmeticsRunner();
}

scoped_refptr<base::SequencedTaskRunner> AdBlockBuildTaskRunner() {
  static base::NoDestructor<scoped_refptr<base::SequencedTaskRunner>> runner(
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN}));
  return *runner;
}

EngineHolder::EngineHolder(rust::Box<open_adblock::OpenAdblockEngine> engine)
    : engine(std::move(engine)) {
  DCHECK(AdBlockBuildTaskRunner()->RunsTasksInCurrentSequence());
}
EngineHolder::~EngineHolder() = default;

std::shared_ptr<const EngineHolder> MakeEngineHolder(
    rust::Box<open_adblock::OpenAdblockEngine> engine) {
  return std::shared_ptr<const EngineHolder>(
      new EngineHolder(std::move(engine)), [](const EngineHolder* holder) {
        // Best effort once ThreadPool shutdown has begun: then the engine
        // leaks at exit (§7.6 shutdown rule 3).
        AdBlockBuildTaskRunner()->DeleteSoon(FROM_HERE, holder);
      });
}

GURL SiteOf(const url::Origin& origin) {
  return origin.GetTupleOrPrecursorTupleIfOpaque().GetURL();
}

bool HostIsExcluded(const base::flat_set<std::string>& exclusions,
                    std::string_view host) {
  if (host.empty() || exclusions.empty()) {
    return false;
  }
  if (url::HostIsIPAddress(host)) {
    return exclusions.contains(host);
  }
  // The host and each parent domain, at label boundaries, down to the
  // registrable domain (or to the last label when there is none, so an
  // entry under a private suffix Chromium does not know still matches).
  const std::string registrable =
      net::registry_controlled_domains::GetDomainAndRegistry(
          host, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  std::string_view candidate = host;
  while (!candidate.empty()) {
    if (exclusions.contains(candidate)) {
      return true;
    }
    if (!registrable.empty() && candidate == registrable) {
      return false;
    }
    const size_t dot = candidate.find('.');
    if (dot == std::string_view::npos) {
      return false;
    }
    candidate.remove_prefix(dot + 1);
  }
  return false;
}

Matcher::Matcher() = default;

Matcher::~Matcher() = default;

std::shared_ptr<const EngineHolder> Matcher::CurrentEngine() const {
  base::AutoLock lock(state_lock_);
  return engine_;
}

void Matcher::NotifyColdHolds() {
  if (AdBlockMatcherTaskRunner()->RunsTasksInCurrentSequence()) {
    ColdHolds().FinishReady(this);
    return;
  }
  AdBlockMatcherTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<Matcher> matcher) {
            ColdHolds().FinishReady(matcher.get());
          },
          base::WrapRefCounted(this)));
}

void Matcher::SetEngine(std::shared_ptr<const EngineHolder> engine) {
  std::shared_ptr<const EngineHolder> old_engine;
  {
    base::AutoLock lock(state_lock_);
    old_engine = std::exchange(engine_, std::move(engine));
    initial_load_completed_ |= !!engine_;
  }
  old_engine.reset();
  NotifyColdHolds();
}

void Matcher::SetEnabled(bool enabled) {
  bool changed = false;
  {
    base::AutoLock lock(state_lock_);
    changed = (enabled_ != enabled);
    enabled_ = enabled;
  }
  if (changed && !enabled) {
    NotifyColdHolds();
  }
}

void Matcher::SetExclusions(base::flat_set<std::string> normalized_domains) {
  std::shared_ptr<const base::flat_set<std::string>> next_exclusions;
  if (!normalized_domains.empty()) {
    next_exclusions = std::make_shared<const base::flat_set<std::string>>(
        std::move(normalized_domains));
  }
  std::shared_ptr<const base::flat_set<std::string>> old_exclusions;
  bool had_or_has = false;
  {
    base::AutoLock lock(state_lock_);
    had_or_has = !!exclusions_ || !!next_exclusions;
    old_exclusions = std::exchange(exclusions_, std::move(next_exclusions));
  }
  old_exclusions.reset();
  if (had_or_has) {
    NotifyColdHolds();
  }
}

void Matcher::SetFirstLoadPending(bool pending, bool completed) {
  {
    base::AutoLock lock(state_lock_);
    first_load_pending_ = pending;
    initial_load_completed_ |= completed;
  }
  if (!pending) {
    NotifyColdHolds();
  }
}

bool Matcher::NeedsFirstEngineHold(std::string_view top_host) const {
  std::shared_ptr<const base::flat_set<std::string>> exclusions;
  {
    base::AutoLock lock(state_lock_);
    if (!enabled_ || initial_load_completed_ || engine_ ||
        !first_load_pending_) {
      return false;
    }
    if (exclusions_ && !exclusions_->empty()) {
      exclusions = exclusions_;
    }
  }
  return !exclusions || !HostIsExcluded(*exclusions, top_host);
}

void Matcher::HoldForFirstEngine(std::string top_host,
                                 base::TimeTicks request_start,
                                 base::OnceCallback<void(bool)> resume) {
  DCHECK(AdBlockMatcherTaskRunner()->RunsTasksInCurrentSequence());
  if (!NeedsFirstEngineHold(top_host)) {
    std::move(resume).Run(false);
    return;
  }
  ColdHolds().Add(base::WrapRefCounted(this), std::move(top_host),
                  request_start, std::move(resume));
}

bool Matcher::IsActiveFor(std::string_view top_host) const {
  std::shared_ptr<const base::flat_set<std::string>> exclusions;
  {
    base::AutoLock lock(state_lock_);
    if (!enabled_ || !engine_) {
      return false;
    }
    if (exclusions_ && !exclusions_->empty()) {
      exclusions = exclusions_;
    }
  }
  return !exclusions || !HostIsExcluded(*exclusions, top_host);
}

open_adblock::OpenBlockerResult Matcher::Check(
    const GURL& url,
    const GURL& source_url,
    open_adblock::OpenRequestType type,
    uint32_t max_input_bytes) const {
  DCHECK(AdBlockMatcherTaskRunner()->RunsTasksInCurrentSequence());
  if (!url.is_valid()) {
    return {};
  }
  const auto engine = CurrentEngine();
  if (!engine) {
    return {};
  }
  return open_adblock::open_adblock_check(*engine->engine, url.spec(),
                                          source_url.spec(), type,
                                          max_input_bytes);
}

open_adblock::OpenCosmeticResources Matcher::Cosmetic(
    const GURL& document_url) const {
  DCHECK(AdBlockCosmeticsTaskRunner()->RunsTasksInCurrentSequence());
  if (!document_url.is_valid()) {
    return {};
  }
  const auto engine = CurrentEngine();
  if (!engine) {
    return {};
  }
  return open_adblock::open_adblock_cosmetic(*engine->engine,
                                             document_url.spec());
}

std::vector<std::string> Matcher::HiddenSelectors(
    const std::vector<std::string>& classes,
    const std::vector<std::string>& ids,
    const std::vector<std::string>& exceptions) const {
  DCHECK(AdBlockCosmeticsTaskRunner()->RunsTasksInCurrentSequence());
  const auto engine = CurrentEngine();
  if (!engine) {
    return {};
  }
  // Tokens come from pages: invalid UTF-8 becomes U+FFFD.
  auto to_rust = [](const std::vector<std::string>& values) {
    rust::Vec<rust::String> out;
    for (const std::string& value : values) {
      out.push_back(rust::String::lossy(value));
    }
    return out;
  };
  const rust::Vec<rust::String> rust_classes = to_rust(classes);
  const rust::Vec<rust::String> rust_ids = to_rust(ids);
  const rust::Vec<rust::String> rust_exceptions = to_rust(exceptions);
  open_adblock::OpenHiddenSelectors hidden =
      open_adblock::open_adblock_hidden_selectors(
          *engine->engine,
          rust::Slice<const rust::String>(rust_classes.data(),
                                          rust_classes.size()),
          rust::Slice<const rust::String>(rust_ids.data(), rust_ids.size()),
          rust::Slice<const rust::String>(rust_exceptions.data(),
                                          rust_exceptions.size()));
  std::vector<std::string> out;
  out.reserve(hidden.selectors.size());
  for (const rust::String& selector : hidden.selectors) {
    out.emplace_back(selector);
  }
  return out;
}

}  // namespace open_desktop::adblock
