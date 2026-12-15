#include "open/space_lock.h"

#import <LocalAuthentication/LocalAuthentication.h>

#include <utility>

#include "base/functional/bind.h"
#include "base/task/bind_post_task.h"
#include "device/fido/mac/touch_id_context.h"

namespace open_desktop {

void AuthenticateSpaces(base::OnceCallback<void(SpaceAuthResult)> done) {
  // Use Chromium's native prompt context. Its bool-only PromptTouchId wrapper
  // discards LAError, which we need to distinguish Cancel from a failed prompt.
  auto prompt = device::fido::mac::TouchIdContext::Create();
  LAContext* context = prompt->authentication_context();
  if (![context canEvaluatePolicy:LAPolicyDeviceOwnerAuthentication
                            error:nil]) {
    std::move(done).Run(SpaceAuthResult::kError);
    return;
  }
  // LocalAuthentication calls back on a private queue. Keep the context
  // alive until completion, and invalidate it on its creating UI sequence.
  __block base::OnceCallback<void(SpaceAuthResult)> finish =
      base::BindPostTaskToCurrentDefault(base::BindOnce(
          [](std::unique_ptr<device::fido::mac::TouchIdContext> prompt,
             base::OnceCallback<void(SpaceAuthResult)> callback,
             SpaceAuthResult result) { std::move(callback).Run(result); },
          std::move(prompt), std::move(done)));
  [context evaluatePolicy:LAPolicyDeviceOwnerAuthentication
          localizedReason:@"unlock your locked Spaces"
                    reply:^(BOOL ok, NSError* error) {
                      std::move(finish).Run(ok ? SpaceAuthResult::kVerified
                                            : error.code == LAErrorUserCancel
                                                ? SpaceAuthResult::kCanceled
                                                : SpaceAuthResult::kError);
                    }];
}

}  // namespace open_desktop
