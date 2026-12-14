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
#include "ui/compositor/layer_animator.h"
#include "ui/gfx/animation/animation.h"
#include "ui/views/animation/animation_builder.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_tracker.h"

namespace open_desktop {

gfx::Rect PaneBounds(tabs::TabInterface* tab,
                     int index,
                     int count,
                     int width,
                     int height) {
  const auto& data = OpenTabData::From(tab);
  const bool grid = data.grid() && count > 2;
  const bool vertical = SplitLayout(tab) == "hsep";
  const int columns = grid ? 2 : vertical ? 1 : count;
  const int left_count = data.single_left() ? 1 : 2;
  const int column = grid ? (index >= left_count) : vertical ? 0 : index;
  const int row = grid ? index - column * left_count : vertical ? index : 0;
  const int rows = grid       ? (column ? count - left_count : left_count)
                   : vertical ? count
                              : 1;
  const int left = column * (width + 1) / columns;
  const int right = (column + 1) * (width + 1) / columns - 8;
  const int top = 9 + row * height / rows;
  const int bottom = (row + 1) * height / rows;
  return gfx::Rect(left, top, right - left, bottom - top);
}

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
  Overlay(BrowserWindowInterface* window,
          views::View* contents,
          views::View* foreground) {
    foreground_.SetView(foreground);
    SetID(kGlanceViewId);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetLayoutManager(std::make_unique<views::FillLayout>());
    observation_.Observe(contents);
    SetBoundsRect(contents->GetLocalBounds());

    auto* preview = window->GetTabStripModel()->GetActiveTab();
    auto* owner = OpenTabData::From(preview).parent();
    owner_ = owner->GetWeakPtr();
    backdrop_ = AddChildView(std::make_unique<views::View>());
    backdrop_->SetCanProcessEventsWithinSubtree(false);
    backdrop_->SetEnabled(false);
    backdrop_->SetPaintToLayer();
    backdrop_->layer()->SetOpacity(.3f);
    auto panes = owner->IsSplit() ? SplitPanes(owner) : Panes{owner};
    for (auto* pane : panes) {
      auto* page = backdrop_->AddChildView(
          std::make_unique<views::WebView>(window->GetProfile()));
      page->SetWebContents(pane->GetContents());
    }
    LayoutBackdrop();

    auto* controls =
        AddChildView(std::make_unique<Surface>(window->GetProfile()));
    const bool limit = OpenTabData::From(owner).kind() == TabKind::kEssential ||
                       (owner->IsSplit() && SplitPanes(owner).size() == 4);
    const GURL url(limit ? "chrome://open-overlay/#limit"
                         : "chrome://open-overlay/");
    auto* web = controls->GetWebContents(url);
    web->SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
    SidebarUI::Attach(web, window);
    controls->LoadInitialURL(url);

    subscription_ = WindowSpaces::From(window).Observe(base::BindRepeating(
        [](const std::string& id, views::View* host) {
          auto* preview = OpenTabData::Find(id);
          if (!preview || !OpenTabData::From(preview).parent()) {
            HideGlance(host);
          }
        },
        OpenTabData::Id(preview), base::Unretained(contents)));
  }

  bool interactive() const { return backdrop_->GetEnabled(); }

  void ResetAnimation() {
    auto* foreground = foreground_.view();
    if (foreground && foreground->layer()) {
      foreground->layer()->GetAnimator()->StopAnimating();
      foreground->SetTransform(gfx::Transform());
      foreground->layer()->SetOpacity(1.f);
    }
  }

 private:
  void LayoutBackdrop() {
    const int count = backdrop_->children().size();
    int i = 0;
    for (const auto& page : backdrop_->children()) {
      page->SetBoundsRect(
          count > 1 && owner_ && owner_->IsSplit()
              ? PaneBounds(owner_.get(), i++, count, width(), height())
              : GetLocalBounds());
    }
    gfx::Transform scale;
    scale.Translate(width() * .015f, height() * .015f);
    scale.Scale(.97f, .97f);
    backdrop_->SetTransform(scale);
  }

  void OnViewBoundsChanged(views::View* contents) override {
    SetBoundsRect(contents->GetLocalBounds());
    LayoutBackdrop();
  }

  void OnViewIsDeleting(views::View* contents) override {
    observation_.Reset();
  }

  base::WeakPtr<tabs::TabInterface> owner_;
  raw_ptr<views::View> backdrop_;
  views::ViewTracker foreground_;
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
  if (auto* ui = SidebarUI::ForContents(sidebar->web_contents())) {
    ui->SetImplicitHover(hovered);
  }
}

bool GlanceParentInteractive(views::View* contents) {
  auto* overlay = static_cast<Overlay*>(contents->GetViewByID(kGlanceViewId));
  return !overlay || overlay->interactive();
}

void HideGlance(views::View* contents) {
  if (auto* view = contents->GetViewByID(kGlanceViewId)) {
    static_cast<Overlay*>(view)->ResetAnimation();
    auto removed = contents->RemoveChildViewT(view);
    contents->InvalidateLayout();
  }
}

void ShowGlance(BrowserWindowInterface* window,
                views::View* contents,
                views::View* foreground) {
  contents->AddChildViewAt(
      std::make_unique<Overlay>(window, contents, foreground),
      contents->GetIndexOf(foreground).value());
  contents->InvalidateLayout();
  if (gfx::Animation::ShouldRenderRichAnimation()) {
    if (!foreground->layer()) {
      foreground->SetPaintToLayer();
    }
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
