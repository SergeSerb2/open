#include "open/automation/frame_activity.h"
#include <algorithm>
#include <set>
#include "base/functional/bind.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/open_frame_activity.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_frame_metadata_provider.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/web_contents.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/compositor_observer.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace open_desktop::automation {
namespace {
// Observe actual activated frames. Do not request a frame, which would wake
// an otherwise idle compositor. Include hidden tabs in the sample.
class Sample : public content::RenderFrameMetadataProvider::Observer,
               public content::RenderWidgetHostObserver {
 public:
  explicit Sample(content::RenderWidgetHost* host) : host_(host) {
    host->AddObserver(this);
    content::ReportOpenFrameSubmissions(host, true)->AddObserver(this);
  }
  ~Sample() override {
    if (host_)
      Stop();
  }
  void Stop() {
    content::ReportOpenFrameSubmissions(host_, false)->RemoveObserver(this);
    host_->RemoveObserver(this);
    host_ = nullptr;
  }
  void RenderWidgetHostDestroyed(content::RenderWidgetHost*) override {
    Stop();
  }
  void OnRenderFrameSubmission() override { ++frames; }
  void OnRenderFrameMetadataChangedBeforeActivation(
      const cc::RenderFrameMetadata&) override {}
  void OnRenderFrameMetadataChangedAfterActivation(base::TimeTicks) override {}
  void OnLocalSurfaceIdChanged(const cc::RenderFrameMetadata&) override {}
  int frames = 0;

 private:
  raw_ptr<content::RenderWidgetHost> host_;
};

class WindowSample : public ui::CompositorObserver {
 public:
  explicit WindowSample(ui::Compositor* compositor) {
    observation_.Observe(compositor);
  }
  void OnCompositingStarted(ui::Compositor*, base::TimeTicks) override {
    active = true;
  }
  void OnCompositingShuttingDown(ui::Compositor*) override {
    observation_.Reset();
  }
  bool active = false;

 private:
  base::ScopedObservation<ui::Compositor, ui::CompositorObserver> observation_{
      this};
};

void CollectViews(views::View* root, std::set<content::WebContents*>& pages) {
  if (auto* web = views::AsViewClass<views::WebView>(root);
      web && web->web_contents())
    pages.insert(web->web_contents());
  for (const auto& child : root->children())
    CollectViews(child.get(), pages);
}
}  // namespace
void SampleFrameActivity(BrowserWindowInterface* window, Reply reply) {
  std::vector<std::unique_ptr<Sample>> samples;
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto compositor =
      std::make_unique<WindowSample>(view->GetWidget()->GetCompositor());
  std::set<content::WebContents*> pages;
  CollectViews(view, pages);
  for (auto* tab : *window->GetTabStripModel())
    pages.insert(tab->GetContents());
  std::set<content::RenderWidgetHost*> widgets;
  for (auto* page : pages) {
    page->ForEachRenderFrameHost([&](content::RenderFrameHost* frame) {
      if (frame->IsRenderFrameLive() &&
          widgets.insert(frame->GetRenderWidgetHost()).second)
        samples.push_back(
            std::make_unique<Sample>(frame->GetRenderWidgetHost()));
    });
  }
  if (samples.empty())
    return std::move(reply).Run(
        Error("rejected", "No renderer to sample",
              base::DictValue().Set("reason", "no-renderer")));
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](std::unique_ptr<WindowSample> browser,
             std::vector<std::unique_ptr<Sample>> probes, Reply done) {
            bool active = browser->active ||
                          std::ranges::any_of(
                              probes, [](auto& p) { return p->frames > 0; });
            std::move(done).Run(Success(
                base::Value(base::DictValue().Set("vsync_enabled", active))));
          },
          std::move(compositor), std::move(samples), std::move(reply)),
      base::Milliseconds(250));
}
}  // namespace open_desktop::automation
