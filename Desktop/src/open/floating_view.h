#ifndef OPEN_FLOATING_VIEW_H_
#define OPEN_FLOATING_VIEW_H_

#include "open/sidebar_ui.h"
#include "open/surfaces.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view_targeter_delegate.h"

class BrowserView;
class Profile;

namespace open_desktop {

class FloatingView : public views::WebView, public views::ViewTargeterDelegate {
  METADATA_HEADER(FloatingView, views::WebView)

 public:
  explicit FloatingView(BrowserView* owner);
  FloatingView(Profile* profile, BrowserView* owner);
  ~FloatingView() override;
  BrowserView* owner() const { return owner_; }
  BrowserWindowInterface* window() const;
  bool DoesIntersectRect(const views::View* target,
                         const gfx::Rect& rect) const override;

 protected:
  // The page's report of its solid areas. The first one also reveals it.
  void UpdateRects(const std::vector<mojom::SolidRectPtr>& rects);
  void Conceal();
  void Remove();
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

 private:
  raw_ptr<BrowserView> owner_;
  std::vector<gfx::RectF> rects_;
};

// Bound to this exact WebContents even across a renderer restart.
template <typename Handler, typename Page>
class FloatingPage : public FloatingView, public Handler {
 public:
  void Load(const GURL& url) {
    auto* web = GetWebContents(url);
    SetTransparentBackground(web);
    OverlayPipe<Handler>::Attach(web, this);
    Conceal();
    LoadInitialURL(url);
  }

 protected:
  explicit FloatingPage(BrowserView* owner) : FloatingView(owner) {}
  FloatingPage(Profile* profile, BrowserView* owner)
      : FloatingView(profile, owner) {}
  void Observe(mojo::PendingRemote<Page> page) override {
    page_.reset();
    page_.Bind(std::move(page));
    Update();
  }
  void SetSolidRects(std::vector<mojom::SolidRectPtr> rects) override {
    UpdateRects(rects);
  }
  virtual void Update() = 0;
  mojo::Remote<Page> page_;
};

}  // namespace open_desktop
#endif
