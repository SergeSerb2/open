#include "open/surfaces.h"

#include "base/functional/bind.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "open/sidebar_ui.h"
#include "open/tab_actions.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/views/animation/animation_builder.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_observer.h"

namespace open_desktop {

namespace {

class Surface : public views::WebView {
  METADATA_HEADER(Surface, views::WebView)

 public:
  explicit Surface(Profile* profile) : views::WebView(profile) {
    SetAcceleratorHandling(views::WebContentsAcceleratorHandling::kEnabled);
  }

 private:
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    // Leave the observer notification before starting the replacement load.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<content::WebContents> contents) {
                         if (contents) {
                           contents->GetController().Reload(
                               content::ReloadType::NORMAL, false);
                         }
                       },
                       web_contents()->GetWeakPtr()));
  }
};

BEGIN_METADATA(Surface)
END_METADATA

// This view sits between the page host background and the active container.
// The parent stays live, but only the controls and the preview accept input.
class Overlay : public views::View, public views::ViewObserver {
  METADATA_HEADER(Overlay, views::View)

 public:
  Overlay(BrowserWindowInterface* window, views::View* contents) {
    SetID(kGlanceViewId);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetLayoutManager(std::make_unique<views::FillLayout>());
    observation_.Observe(contents);
    SetBoundsRect(contents->GetLocalBounds());

    auto* preview = window->GetTabStripModel()->GetActiveTab();
    auto* owner = OpenTabData::From(preview).parent();
    auto* page =
        AddChildView(std::make_unique<views::WebView>(window->GetProfile()));
    page->SetCanProcessEventsWithinSubtree(false);
    page->SetEnabled(false);
    page->SetWebContents(owner->GetContents());
    page->SetPaintToLayer();
    page->layer()->SetOpacity(.3f);
    gfx::Transform scale;
    scale.Translate(width() * .015f, height() * .015f);
    scale.Scale(.97f, .97f);
    page->SetTransform(scale);

    auto* controls =
        AddChildView(std::make_unique<Surface>(window->GetProfile()));
    const bool limit = owner->IsPinned() ||
                       (owner->IsSplit() && SplitPanes(owner).size() == 4);
    const GURL url(limit ? "chrome://open-overlay/#limit"
                         : "chrome://open-overlay/");
    auto* web = controls->GetWebContents(url);
    web->SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
    SidebarUI::Attach(web, window);
    controls->LoadInitialURL(url);

    subscription_ = WindowSpaces::From(window).Observe(base::BindRepeating(
        [](base::WeakPtr<tabs::TabInterface> preview, views::View* host) {
          if (!preview || !OpenTabData::From(preview.get()).parent()) {
            HideGlance(host);
          }
        },
        preview->GetWeakPtr(), base::Unretained(contents)));
  }

 private:
  void OnViewBoundsChanged(views::View* contents) override {
    SetBoundsRect(contents->GetLocalBounds());
  }

  void OnViewIsDeleting(views::View* contents) override {
    observation_.Reset();
  }

  base::CallbackListSubscription subscription_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

BEGIN_METADATA(Overlay)
END_METADATA

}  // namespace

std::unique_ptr<views::View> CreateSidebar(BrowserWindowInterface* window) {
  auto sidebar = std::make_unique<Surface>(window->GetProfile());
  sidebar->SetID(kSidebarViewId);
  // Give FlexLayout a nonzero preferred height of one tab row.
  sidebar->SetPreferredSize(
      gfx::Size(tabs::kVerticalTabStripDefaultUncollapsedWidth, 40));
  const GURL url("chrome://open-sidebar/");
  SidebarUI::Attach(sidebar->GetWebContents(url), window);
  sidebar->LoadInitialURL(url);
  return sidebar;
}

void SetSidebarHovered(views::View* region, bool hovered) {
  auto* sidebar = static_cast<Surface*>(region->GetViewByID(kSidebarViewId));
  if (auto* ui = sidebar->web_contents()->GetWebUI()) {
    ui->GetController()->GetAs<SidebarUI>()->SetImplicitHover(hovered);
  }
}

void HideGlance(views::View* contents) {
  if (auto* view = contents->GetViewByID(kGlanceViewId)) {
    auto removed = contents->RemoveChildViewT(view);
    contents->InvalidateLayout();
  }
}

void ShowGlance(BrowserWindowInterface* window,
                views::View* contents,
                views::View* foreground) {
  contents->AddChildViewAt(std::make_unique<Overlay>(window, contents), 1);
  contents->InvalidateLayout();
  if (gfx::Animation::ShouldRenderRichAnimation()) {
    gfx::Transform start;
    start.Translate(contents->width() * .04f, contents->height() * .05f);
    start.Scale(.9f, .9f);
    foreground->SetTransform(start);
    foreground->layer()->SetOpacity(0.f);
    views::AnimationBuilder()
        .Once()
        .SetDuration(base::Milliseconds(400))
        .SetTransform(foreground->layer(), gfx::Transform(),
                      gfx::Tween::EASE_OUT)
        .SetOpacity(foreground->layer(), 1.f, gfx::Tween::EASE_OUT);
  }
}

}  // namespace open_desktop
