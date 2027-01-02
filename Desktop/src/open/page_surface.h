#ifndef OPEN_PAGE_SURFACE_H_
#define OPEN_PAGE_SURFACE_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "open/floating_view.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/cpp/simple_url_loader_stream_consumer.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/compositor_animation_observer.h"
#include "ui/views/view.h"
#include "url/gurl.h"

namespace open_desktop {

// Lightweight native 3 px loading progress bar positioned at the top-center of
// the active page card. Replaces transient PageSurface WebContents creation on
// normal page loads while preserving zero timers/observers when idle.
class LoadingBar : public views::View, public ui::CompositorAnimationObserver {
  METADATA_HEADER(LoadingBar, views::View)

 public:
  explicit LoadingBar(BrowserView* owner);
  LoadingBar(const LoadingBar&) = delete;
  LoadingBar& operator=(const LoadingBar&) = delete;
  ~LoadingBar() override;

  void SetLoading(bool loading, base::TimeTicks start);
  void Position();
  bool is_loading() const { return loading_; }
  bool is_long_load() const { return long_load_; }

  // views::View:
  void OnPaint(gfx::Canvas* canvas) override;
  void OnThemeChanged() override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;

  // ui::CompositorAnimationObserver:
  void OnAnimationStep(base::TimeTicks timestamp) override;
  void OnCompositingShuttingDown(ui::Compositor* compositor) override;

 private:
  void StartTransition(float target_width,
                       float target_opacity,
                       base::TimeTicks now);
  void EnterLongLoad();
  void SyncAnimation();
  void Remove();

  raw_ptr<BrowserView> owner_;
  bool loading_ = false;
  bool long_load_ = false;

  float width_ = 0.f;
  float width_from_ = 0.f;
  float width_target_ = 0.f;
  float opacity_ = 0.f;
  float opacity_from_ = 0.f;
  float opacity_target_ = 0.f;
  base::TimeTicks transition_start_;
  bool transitioning_ = false;

  base::TimeTicks pulse_start_;
  base::TimeTicks slide_start_;
  base::TimeTicks frame_time_;

  base::OneShotTimer state_timer_;
  base::CallbackListSubscription spaces_sub_;
  base::CallbackListSubscription frame_color_sub_;
  base::ScopedObservation<ui::Compositor, ui::CompositorAnimationObserver>
      frame_{this};
};

using PageBase =
    FloatingPage<mojom::PageSurfaceHandler, mojom::PageSurfacePage>;
class PageSurface : public PageBase,
                    public network::SimpleURLLoaderStreamConsumer {
  METADATA_HEADER(PageSurface, FloatingView)
 public:
  explicit PageSurface(BrowserView* owner);
  ~PageSurface() override;
  void Preview(const base::DictValue& link, const GURL& url);
  void ShowCrashHold(bool can_load);
  void Update() override;
  void Position();
  void AcceptShare() override;
  void LoadHeldTab() override;
  bool ConfirmShare();
  bool HasPreview() const { return preview_rendered_ && !doc_.empty(); }
  bool HasCrashHold() const {
    return crash_hold_rendered_ && model_->crash_hold;
  }
  bool IsCrashHold() const { return model_->crash_hold; }
  bool HasShare() const { return !model_->share_type.empty(); }
  const mojom::PageSurfaceModel& model() const { return *model_; }

 private:
  void SetSolidRects(std::vector<mojom::SolidRectPtr> rects) override;
  bool ImportAndClose();
  bool preview_rendered_ = false;
  bool crash_hold_rendered_ = false;
  void OnDataReceived(std::string_view bytes,
                      base::OnceClosure resume) override;
  void OnComplete(bool success) override;
  void OnRetry(base::OnceClosure retry) override;
  mojom::PageSurfaceModelPtr model_ = mojom::PageSurfaceModel::New();
  GURL url_;
  std::string body_;
  base::DictValue doc_;
  std::unique_ptr<network::SimpleURLLoader> loader_;
};
}  // namespace open_desktop
#endif
