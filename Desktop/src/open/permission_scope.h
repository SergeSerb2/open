#ifndef OPEN_PERMISSION_SCOPE_H_
#define OPEN_PERMISSION_SCOPE_H_

#include <utility>

#include "base/auto_reset.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"

namespace open_desktop::container_permissions {

// These synchronous Chromium delegate APIs omit the caller. Carry it only
// across the call, restoring the outer caller on re-entry. Never retain it
// across a posted task or a chooser callback.
inline thread_local content::RenderFrameHost* current_frame = nullptr;
inline thread_local content::RenderProcessHost* current_worker = nullptr;

[[nodiscard]] inline auto ScopePermissionCaller(
    content::RenderFrameHost* frame,
    content::RenderProcessHost* worker = nullptr) {
  return std::pair(
      base::AutoReset<content::RenderFrameHost*>(&current_frame, frame),
      base::AutoReset<content::RenderProcessHost*>(&current_worker, worker));
}

}  // namespace open_desktop::container_permissions

#endif  // OPEN_PERMISSION_SCOPE_H_
