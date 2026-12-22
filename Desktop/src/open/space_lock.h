#ifndef OPEN_SPACE_LOCK_H_
#define OPEN_SPACE_LOCK_H_

#include <set>
#include <string>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/power_monitor/power_observer.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "base/timer/timer.h"

class BrowserWindowInterface;
class Profile;

namespace open_desktop {

enum class SpaceAuthResult { kVerified, kCanceled, kError };

// The native implementation owns the prompt. Only its result crosses back
// onto the browser UI sequence.
void AuthenticateSpaces(base::OnceCallback<void(SpaceAuthResult)> done);

struct WindowLockState {
  std::string fallback;
  std::string waiting_for;
  base::OneShotTimer settle;
};

// Profile data owns one pending OS request. Only the opt-in IDs are durable.
class SpaceLock final : public base::SupportsUserData::Data,
                        public base::PowerSuspendObserver {
 public:
  static base::WeakPtr<SpaceLock> Attach(BrowserWindowInterface* window);
  ~SpaceLock() override;

  bool Enabled(const std::string& id) const;
  bool Locked(const std::string& id) const;
  bool can_lock() const { return !unlocked_.empty(); }
  bool pending() const { return pending_; }
  bool auth_error() const { return auth_error_; }
  int requests() const { return requests_; }

  void Toggle(BrowserWindowInterface* window, const std::string& id);
  void LockNow();
  void Forget(const std::string& id);
  void Enter(BrowserWindowInterface* window,
             const std::string& id,
             bool cycling);
  void Retry(BrowserWindowInterface* window);

 private:
  explicit SpaceLock(Profile* profile);
  void SetEnabled(const std::string& id, bool enabled);
  void OnSuspend() override;
  void OnResume() override;
  void OnScreenLock(bool locked);
  void Poll();
  void LockAll(bool ask_on_return);
  void Refresh(bool relocking = false);
  void Settle(base::WeakPtr<BrowserWindowInterface> window, std::string id);
  void Ask(BrowserWindowInterface* window, std::string id, bool disable);
  void Complete(base::WeakPtr<BrowserWindowInterface> window,
                std::string id,
                bool disable,
                int generation,
                SpaceAuthResult result);

  base::WeakPtr<Profile> profile_;
  // The value of the preference that only SetEnabled() writes. Each row of the
  // sidebar asks for it.
  std::set<std::string> protected_;
  std::set<std::string> unlocked_;
  int generation_ = 0;
  int requests_ = 0;
  bool pending_ = false;
  bool auth_error_ = false;
  bool suspended_ = false;
  bool screen_locked_ = false;
  bool idle_ = false;
  bool ask_on_return_ = false;
  base::CallbackListSubscription screen_subscription_;
  base::RepeatingTimer poll_;
  base::WeakPtrFactory<SpaceLock> weak_{this};
};

}  // namespace open_desktop
#endif  // OPEN_SPACE_LOCK_H_
