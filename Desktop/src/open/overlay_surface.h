#ifndef OPEN_OVERLAY_SURFACE_H_
#define OPEN_OVERLAY_SURFACE_H_

#include <optional>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/process/kill.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/controls/webview/webview.h"

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace open_desktop {

// Input outside `rects` passes through the native view of `contents`. No value
// gives it all of its input again.
void SetInputRects(content::WebContents* contents,
                   std::optional<std::vector<gfx::RectF>> rects);
// Call when the primary main frame's process is gone. A process that ended
// normally is not a crash and gets no new document.
void ReloadAfterCrash(content::WebContents* contents,
                      base::TerminationStatus status);

// The one rule for every web page above the browser's own: it is concealed, or
// it is drawn and takes input and focus. A document paints before its scripts
// run, and that first paint can fill the whole window. So a surface stays
// concealed until its renderer has a frame with the surface's own content. A
// crash conceals it again, and the reloaded document reveals it as the first
// one did.
class OverlaySurface : public views::WebView {
  METADATA_HEADER(OverlaySurface, views::WebView)

 public:
  explicit OverlaySurface(content::BrowserContext* context);
  ~OverlaySurface() override;

  bool concealed() const;

  // A concealed surface takes the focus when it is revealed.
  void RequestFocus() override;
  FocusBehavior GetFocusBehavior() const override;

 protected:
  // Call between the creation of the WebContents and its first load.
  void Conceal();
  // Call from each document once it has its own content.
  void Reveal();
  // Call when InputRects() changes.
  void SyncInput();
  // Where a revealed surface takes input. No value stands for all of it.
  virtual std::optional<std::vector<gfx::RectF>> InputRects() const;
  virtual void OnRevealed() {}
  virtual void OnConcealed() {}

  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

 private:
  void OnVisualState(bool drawn);

  bool focus_on_reveal_ = false;
  // Holds the visual state request of the current document.
  base::WeakPtrFactory<OverlaySurface> request_{this};
};

}  // namespace open_desktop

#endif  // OPEN_OVERLAY_SURFACE_H_
