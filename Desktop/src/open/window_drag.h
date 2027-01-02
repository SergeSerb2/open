#ifndef OPEN_WINDOW_DRAG_H_
#define OPEN_WINDOW_DRAG_H_
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/values.h"
#include "components/prefs/pref_change_registrar.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/geometry/point_f.h"

class BrowserView;
namespace open_desktop {
class WindowDrag : public content::RenderWidgetHost::InputEventObserver,
                   public content::RenderWidgetHostObserver {
 public:
  explicit WindowDrag(BrowserView* owner);
  ~WindowDrag() override;
  void Attach(content::WebContents* web);
  void Simulate(gfx::PointF start,
                gfx::PointF end,
                base::OnceCallback<void(bool)> reply);

 private:
  void OnInputEvent(const content::RenderWidgetHost&,
                    const blink::WebInputEvent& event,
                    InputEventSource) override;
  void OnInputEventAck(const content::RenderWidgetHost&,
                       blink::mojom::InputEventResultSource,
                       blink::mojom::InputEventResultState,
                       const blink::WebInputEvent&) override;
  void RenderWidgetHostDestroyed(content::RenderWidgetHost*) override;
  void OnEnabledChanged();
  void Reset();
  void HitTested(base::Value result);
  void TryMove();
  void Finish(bool started);
  raw_ptr<BrowserView> owner_;
  PrefChangeRegistrar pref_registrar_;
  base::ScopedObservation<content::RenderWidgetHost,
                          content::RenderWidgetHostObserver>
      host_{this};
  gfx::PointF origin_;
  gfx::PointF press_point_;
  gfx::PointF end_;
  base::TimeTicks press_;
  bool tracking_ = false;
  bool moved_ = false;
  std::optional<bool> eligible_;
  base::OnceCallback<void(bool)> simulation_;
  base::WeakPtrFactory<WindowDrag> weak_{this};
};
}  // namespace open_desktop
#endif
