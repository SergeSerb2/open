#ifndef OPEN_PAGE_SURFACE_H_
#define OPEN_PAGE_SURFACE_H_
#include "base/timer/timer.h"
#include "base/values.h"
#include "open/floating_view.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/cpp/simple_url_loader_stream_consumer.h"

namespace open_desktop {
using PageBase =
    FloatingPage<mojom::PageSurfaceHandler, mojom::PageSurfacePage>;
class PageSurface : public PageBase,
                    public network::SimpleURLLoaderStreamConsumer {
  METADATA_HEADER(PageSurface, FloatingView)
 public:
  explicit PageSurface(BrowserView* owner);
  ~PageSurface() override;
  void SetLoading(bool loading, base::TimeTicks start);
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
  bool LoadingVisible() const { return page_.is_bound() && model_->loading; }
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
  base::OneShotTimer timer_;
  GURL url_;
  std::string body_;
  base::DictValue doc_;
  std::unique_ptr<network::SimpleURLLoader> loader_;
};
}  // namespace open_desktop
#endif
