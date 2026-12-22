#include "open/overlay_surface.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/task/single_thread_task_runner.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/focus/focus_manager.h"

#if defined(USE_AURA)
#include "ui/aura/window.h"
#include "ui/aura/window_targeter.h"
#include "ui/gfx/geometry/rect_conversions.h"
#endif

namespace open_desktop {

#if defined(USE_AURA)
namespace {
// A transparent overlay still owns a full-window Aura child. Restrict that
// child to the same interactive regions as the Views hit test so clicks
// elsewhere reach the page or sidebar underneath.
class OverlayTargeter : public aura::WindowTargeter {
 public:
  explicit OverlayTargeter(const std::vector<gfx::RectF>& regions) {
    for (const auto& region : regions)
      regions_.push_back(gfx::ToEnclosingRect(region));
  }

  std::unique_ptr<HitTestRects> GetExtraHitTestShapeRects(
      aura::Window* target) const override {
    return target == window() ? std::make_unique<HitTestRects>(regions_)
                              : nullptr;
  }

 private:
  HitTestRects regions_;
};
}  // namespace

void SetInputRects(content::WebContents* contents,
                   std::optional<std::vector<gfx::RectF>> rects) {
  contents->GetNativeView()->SetEventTargeter(
      rects ? std::make_unique<OverlayTargeter>(*rects) : nullptr);
}
#endif

void ReloadAfterCrash(content::WebContents* contents,
                      base::TerminationStatus status) {
  // Chromium itself ends the processes at quit. The native window is already
  // gone then, so a new document would have nothing to draw in.
  if (status == base::TERMINATION_STATUS_NORMAL_TERMINATION)
    return;
  // Leave the observer notification before starting the replacement load.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<content::WebContents> contents) {
                       if (contents) {
                         contents->GetController().Reload(
                             content::ReloadType::NORMAL, false);
                       }
                     },
                     contents->GetWeakPtr()));
}

OverlaySurface::OverlaySurface(content::BrowserContext* context)
    : views::WebView(context) {
  SetAcceleratorHandling(views::WebContentsAcceleratorHandling::kEnabled);
}

OverlaySurface::~OverlaySurface() = default;

bool OverlaySurface::concealed() const {
  return layer() && layer()->opacity() != 1.f;
}

void OverlaySurface::RequestFocus() {
  if (concealed())
    focus_on_reveal_ = true;
  else
    views::WebView::RequestFocus();
}

views::View::FocusBehavior OverlaySurface::GetFocusBehavior() const {
  return concealed() ? FocusBehavior::NEVER
                     : views::WebView::GetFocusBehavior();
}

void OverlaySurface::Conceal() {
  request_.InvalidateWeakPtrs();
  if (!layer()) {
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
  }
  // Less than one color step. At zero, viz takes the frames for undrawn and
  // slows the renderer down after three of them.
  layer()->SetOpacity(1.f / 1024);
  SyncInput();
  if (HasFocus()) {
    focus_on_reveal_ = true;
    GetFocusManager()->ClearFocus();
  }
  OnConcealed();
}

void OverlaySurface::Reveal() {
  if (!concealed() || request_.HasWeakPtrs())
    return;
  web_contents()->GetPrimaryMainFrame()->InsertVisualStateCallback(
      base::BindOnce(&OverlaySurface::OnVisualState, request_.GetWeakPtr()));
}

void OverlaySurface::OnVisualState(bool drawn) {
  // Without a frame the renderer is gone, and its document with it. The next
  // document reveals the surface.
  if (!drawn)
    return;
  layer()->SetOpacity(1.f);
  SyncInput();
  if (std::exchange(focus_on_reveal_, false))
    RequestFocus();
  OnRevealed();
}

void OverlaySurface::SyncInput() {
  SetCanProcessEventsWithinSubtree(!concealed());
  GetViewAccessibility().UpdateFocusableState();
  SetInputRects(web_contents(),
                concealed() ? std::vector<gfx::RectF>() : InputRects());
}

std::optional<std::vector<gfx::RectF>> OverlaySurface::InputRects() const {
  return std::nullopt;
}

void OverlaySurface::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  Conceal();
  ReloadAfterCrash(web_contents(), status);
}

BEGIN_METADATA(OverlaySurface)
END_METADATA

}  // namespace open_desktop
