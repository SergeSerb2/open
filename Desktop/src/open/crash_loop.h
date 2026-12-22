#ifndef OPEN_CRASH_LOOP_H_
#define OPEN_CRASH_LOOP_H_

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/supports_user_data.h"
#include "base/timer/timer.h"

namespace base {
class SequencedTaskRunner;
}

namespace open_desktop {

// Counts consecutive quick crashes (< 60 s without a clean exit) per regular
// profile. Persists the next count synchronously on disk during profile start,
// before any page can load, and clears it on a clean exit or after 60 seconds.
class CrashLoop : public base::SupportsUserData::Data {
 public:
  static constexpr char kFileName[] = "Open Crash Count";

  // Must run while blocking is allowed (ProfileImpl constructor).
  static void Attach(base::SupportsUserData* profile,
                     const base::FilePath& directory);
  static CrashLoop* Get(base::SupportsUserData* profile);
  static bool HoldLoads(base::SupportsUserData* profile);
  static void ConsumeHold(base::SupportsUserData* profile);
  static void MarkClean(base::SupportsUserData* profile);
  static void OnTabActivated(base::SupportsUserData* profile);

  CrashLoop(const CrashLoop&) = delete;
  CrashLoop& operator=(const CrashLoop&) = delete;
  ~CrashLoop() override;

  int quick_crashes() const { return quick_crashes_; }
  bool hold_loads() const { return hold_loads_; }
  base::CallbackListSubscription ObserveTabActivated(
      base::RepeatingClosure callback);

 private:
  CrashLoop(base::FilePath path, int quick_crashes);
  void ResetCount();

  const base::FilePath path_;
  const int quick_crashes_;
  bool hold_loads_;
  bool cleared_ = false;
  scoped_refptr<base::SequencedTaskRunner> runner_;
  base::OneShotTimer healthy_timer_;
  base::RepeatingClosureList tab_activated_;
};

}  // namespace open_desktop

#endif  // OPEN_CRASH_LOOP_H_
