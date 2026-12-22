#include "open/surfaces.h"

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state.h"
#include "components/tabs/public/tab_interface.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "open/sidebar_ui.h"
#include "open/tab_actions.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animator.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/shadow_value.h"
#include "ui/gfx/skia_paint_util.h"
#include "ui/views/animation/animation_builder.h"
#include "ui/views/background.h"
#include "ui/views/controls/webview/web_contents_set_background_color.h"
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

// Cover the departing page with its last rendered frame. The source strip
// can select a different tab during detach, but it must not be exposed.
class SyncPreview : public views::View, public views::ViewObserver {
  METADATA_HEADER(SyncPreview, views::View)
 public:
  SyncPreview(BrowserWindowInterface* window, views::View* contents)
      : window_(window->GetWeakPtr()) {
    SetID(kSyncPreviewId);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetVisible(false);
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(true);
    observation_.Observe(contents);
    SetBoundsRect(contents->bounds());
    subscription_ = WindowSpaces::From(window).Observe(
        base::BindRepeating(&SyncPreview::Update, base::Unretained(this)));
  }

  void OnPaint(gfx::Canvas* canvas) override {
    canvas->DrawColor(SK_ColorWHITE);
    if (!image_.isNull()) {
      canvas->SaveLayerAlpha(102);
      canvas->DrawImageInt(image_, 0, 0, image_.width(), image_.height(), 0, 0,
                           width(), height(), true);
      canvas->Restore();
    }
  }

  bool OnMousePressed(const ui::MouseEvent&) override {
    RestorePreview(window_.get());
    return true;
  }

 private:
  void OnViewBoundsChanged(views::View* contents) override {
    SetBoundsRect(contents->bounds());
  }
  void OnViewIsDeleting(views::View*) override {
    subscription_ = {};
    observation_.Reset();
  }
  void Update() {
    if (!window_)
      return;
    const auto& id = WindowSpaces::From(window_.get()).placeholder_tab();
    if (id_ == id)
      return;
    id_ = id;
    weak_.InvalidateWeakPtrs();
    image_ = gfx::ImageSkia();
    if (!id.empty()) {
      auto* page = OpenTabData::Find(window_->GetProfile(), id)->GetContents();
      if (auto* surface = page->GetRenderWidgetHostView()) {
        surface->CopyFromSurface(
            {}, {}, base::Seconds(2),
            base::BindOnce(&SyncPreview::Captured, weak_.GetWeakPtr()));
      } else {
        LOG(ERROR) << "No surface for departing page";
      }
    }
    SetVisible(!id.empty());
    SchedulePaint();
  }
  void Captured(const content::CopyFromSurfaceResult& result) {
    if (!result.has_value()) {
      LOG(ERROR) << "Failed to capture departing page: "
                 << static_cast<int>(result.error());
      return;
    }
    image_ = gfx::ImageSkia::CreateFrom1xBitmap(result->bitmap);
    SchedulePaint();
  }
  std::string id_;
  gfx::ImageSkia image_;
  base::WeakPtr<BrowserWindowInterface> window_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
  base::CallbackListSubscription subscription_;
  base::WeakPtrFactory<SyncPreview> weak_{this};
};
BEGIN_METADATA(SyncPreview)
END_METADATA

class Surface : public views::WebView {
  METADATA_HEADER(Surface, views::WebView)

 public:
  explicit Surface(Profile* profile) : views::WebView(profile) {
    SetAcceleratorHandling(views::WebContentsAcceleratorHandling::kEnabled);
  }

 private:
  // The page's module scripts have run.
  void DOMContentLoaded(content::RenderFrameHost* frame) override {
    if (frame->IsInPrimaryMainFrame())
      RevealSurface(this);
  }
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

// The plate beneath the animated page belongs to the attached Glance. Keep
// it while switching Spaces, without keeping its WebContents mounted twice.
class GlanceFrame : public views::View, public views::ViewObserver {
  METADATA_HEADER(GlanceFrame, views::View)
 public:
  explicit GlanceFrame(BrowserWindowInterface* window) {
    SetID(kGlanceFrameId);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetCanProcessEventsWithinSubtree(false);
    subscription_ = WindowSpaces::From(window).Observe(
        base::BindRepeating(&GlanceFrame::CheckAttachment,
                            base::Unretained(this), window->GetWeakPtr()));
  }

  void Track(views::View* foreground) {
    observation_.Reset();
    observation_.Observe(foreground);
    SetBoundsRect(foreground->bounds());
    SetVisible(true);
  }

 private:
  void OnViewBoundsChanged(views::View* foreground) override {
    if (GetVisible())
      SetBoundsRect(foreground->bounds());
  }
  void OnViewIsDeleting(views::View*) override { observation_.Reset(); }
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};

  void CheckAttachment(base::WeakPtr<BrowserWindowInterface> window) {
    if (!window)
      return;
    for (auto* tab : *window->GetTabStripModel()) {
      if (OpenTabData::From(tab).parent())
        return;
    }
    auto removed = parent()->RemoveChildViewT(this);
  }
  base::CallbackListSubscription subscription_;
};
BEGIN_METADATA(GlanceFrame)
END_METADATA

// Paints the Glance card drop shadow above MultiContentsBackgroundView and the
// dimmed parent backdrop, directly underneath the Glance foreground card.
class GlanceShadow : public views::View, public views::ViewObserver {
  METADATA_HEADER(GlanceShadow, views::View)
 public:
  explicit GlanceShadow(views::View* foreground) {
    SetCanProcessEventsWithinSubtree(false);
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    foreground_.SetView(foreground);
    if (foreground) {
      observation_.Observe(foreground);
    }
  }

  void OnPaint(gfx::Canvas* canvas) override {
    auto* fg = foreground_.view();
    if (!fg || fg->bounds().IsEmpty()) {
      return;
    }
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kFill_Style);
    flags.setColor(SK_ColorTRANSPARENT);
    flags.setLooper(gfx::CreateShadowDrawLooper(
        {gfx::ShadowValue(gfx::Vector2d(0, 3), 8.0,
                          SkColorSetARGB(0x3d, 0x00, 0x00, 0x00))}));
    canvas->DrawRoundRect(gfx::RectF(fg->bounds()), 5.0f, flags);
  }

 private:
  void OnViewBoundsChanged(views::View*) override { SchedulePaint(); }
  void OnViewIsDeleting(views::View*) override { observation_.Reset(); }

  views::ViewTracker foreground_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};
BEGIN_METADATA(GlanceShadow)
END_METADATA

// This view sits between the page host background and the active container.
// The parent stays live, but only the controls and the preview accept input.
class Overlay : public views::View, public views::ViewObserver {
  METADATA_HEADER(Overlay, views::View)

 public:
  Overlay(BrowserWindowInterface* window,
          views::View* contents,
          views::View* foreground)
      : window_(window->GetWeakPtr()) {
    foreground_.SetView(foreground);
    SetID(kGlanceViewId);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    observation_.Observe(contents);
    SetBoundsRect(contents->GetLocalBounds());

    auto* preview = window->GetTabStripModel()->GetActiveTab();
    auto* owner = OpenTabData::From(preview).parent();
    owner_ = owner->GetWeakPtr();
    backdrop_ = AddChildView(std::make_unique<views::View>());
    backdrop_->SetCanProcessEventsWithinSubtree(false);
    backdrop_->SetEnabled(false);
    backdrop_->SetPaintToLayer();
    backdrop_->layer()->SetFillsBoundsOpaquely(false);
    backdrop_->layer()->SetOpacity(.3f);
    backdrop_->layer()->SetRoundedCornerRadius(gfx::RoundedCornersF(5.f));
    auto panes = owner->IsSplit() ? SplitPanes(owner) : Panes{owner};
    for (auto* pane : panes) {
      auto* page = backdrop_->AddChildView(
          std::make_unique<views::WebView>(window->GetProfile()));
      page->SetWebContents(pane->GetContents());
    }

    controls_ =
        AddChildView(std::make_unique<Surface>(window->GetProfile()));
    ConcealSurface(controls_);
    const bool limit = OpenTabData::From(owner).kind() == TabKind::kEssential ||
                       (owner->IsSplit() && SplitPanes(owner).size() == 4);
    const GURL url(limit ? "chrome://open-overlay/#limit"
                         : "chrome://open-overlay/");
    auto* web = controls_->GetWebContents(url);
    SetTransparentBackground(web);
    SidebarUI::Attach(web, window);
    controls_->LoadInitialURL(url);
    shadow_ = AddChildView(std::make_unique<GlanceShadow>(foreground));
    LayoutChildren();

    subscription_ = WindowSpaces::From(window).Observe(base::BindRepeating(
        [](Profile* profile, const std::string& id, views::View* host) {
          auto* preview = OpenTabData::Find(profile, id);
          if (!preview || !OpenTabData::From(preview).parent()) {
            HideGlance(host);
          }
        },
        base::Unretained(window->GetProfile()), OpenTabData::Id(preview),
        base::Unretained(contents)));
  }

  void AddedToWidget() override {
    LayoutChildren();
    ShowBackdropContents();
  }

  bool OnMousePressed(const ui::MouseEvent&) override {
    if (window_) {
      RunGlance(window_.get(), GlanceCommand::kClose);
    }
    return true;
  }

  bool interactive() const { return backdrop_->GetEnabled(); }

  void ResetAnimation() {
    auto* foreground = foreground_.view();
    if (foreground && foreground->layer()) {
      foreground->layer()->GetAnimator()->StopAnimating();
      foreground->layer()->SetTransform(gfx::Transform());
      foreground->layer()->SetOpacity(1.f);
    }
  }

 private:
  void ShowBackdropContents() {
    for (const auto& child : backdrop_->children()) {
      auto* page = static_cast<views::WebView*>(child.get());
      if (auto* web = page->web_contents()) {
        web->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
      }
    }
  }

  void LayoutChildren() {
    const int inset_x = std::round(width() * .015f);
    const int inset_y = std::round(height() * .015f);
    const int bw = std::max(0, width() - 2 * inset_x);
    const int bh = std::max(0, height() - 2 * inset_y);
    backdrop_->SetBounds(inset_x, inset_y, bw, bh);
    const int count = backdrop_->children().size();
    int i = 0;
    for (const auto& page : backdrop_->children()) {
      page->SetBoundsRect(
          count > 1 && owner_ && owner_->IsSplit()
              ? PaneBounds(owner_.get(), i++, count, bw, bh)
              : gfx::Rect(bw, bh));
    }
    // Cover the full dimmed area with the transparent WebUI controls layer so
    // clicks in the left, top, bottom or right margins close Glance instead of
    // reaching the native parent WebContents underneath.
    controls_->SetBounds(0, 0, width(), height());
    shadow_->SetBounds(0, 0, width(), height());
  }

  void OnViewBoundsChanged(views::View* contents) override {
    SetBoundsRect(contents->GetLocalBounds());
    LayoutChildren();
  }

  void OnViewIsDeleting(views::View* contents) override {
    observation_.Reset();
  }

  base::WeakPtr<BrowserWindowInterface> window_;
  base::WeakPtr<tabs::TabInterface> owner_;
  raw_ptr<views::View> backdrop_;
  raw_ptr<Surface> controls_;
  raw_ptr<GlanceShadow> shadow_;
  views::ViewTracker foreground_;
  base::CallbackListSubscription subscription_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

BEGIN_METADATA(Overlay)
END_METADATA

}  // namespace

void InstallSyncPreview(BrowserWindowInterface* window, views::View* contents) {
  contents->parent()->AddChildView(
      std::make_unique<SyncPreview>(window, contents));
}

void SetTransparentBackground(content::WebContents* contents) {
  views::WebContentsSetBackgroundColor::CreateForWebContentsWithColor(
      contents, SK_ColorTRANSPARENT);
  contents->SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
}

void ConcealSurface(views::View* surface) {
  if (!surface->layer()) {
    surface->SetPaintToLayer();
    surface->layer()->SetFillsBoundsOpaquely(false);
  }
  // Less than one color step. At zero, viz takes the frames for undrawn and
  // slows the renderer down after three of them.
  surface->layer()->SetOpacity(1.f / 1024);
}

void RevealSurface(views::WebView* surface) {
  if (!surface->layer() || surface->layer()->opacity() == 1.f)
    return;
  surface->web_contents()->GetPrimaryMainFrame()->InsertVisualStateCallback(
      base::BindOnce(
          [](std::unique_ptr<views::ViewTracker> tracker, bool drawn) {
            if (drawn && tracker->view())
              tracker->view()->layer()->SetOpacity(1.f);
          },
          std::make_unique<views::ViewTracker>(surface)));
}

std::unique_ptr<views::View> CreateSidebar(BrowserWindowInterface* window) {
  auto sidebar = std::make_unique<Surface>(window->GetProfile());
  sidebar->SetID(kSidebarViewId);
  // Give FlexLayout a nonzero preferred height of one tab row.
  sidebar->SetPreferredSize(
      gfx::Size(tabs::kVerticalTabStripDefaultUncollapsedWidth, 40));
  const GURL url("chrome://open-sidebar/");
  auto* web = sidebar->GetWebContents(url);
  // The strip region behind the page paints the fill.
  SetTransparentBackground(web);
  SidebarUI::Attach(web, window);
  sidebar->LoadInitialURL(url);
  return sidebar;
}

void SetSidebarHovered(views::View* region, bool hovered) {
  auto* sidebar = static_cast<Surface*>(region->GetViewByID(kSidebarViewId));
  if (auto* ui = SidebarUI::ForContents(sidebar->web_contents())) {
    ui->SetImplicitHover(hovered);
  }
}

void SetSidebarPresentation(views::View* region, bool card, bool concealed) {
  auto* sidebar = static_cast<Surface*>(region->GetViewByID(kSidebarViewId));
  if (auto* ui = SidebarUI::ForContents(sidebar->web_contents())) {
    ui->SetPresentation(card, concealed);
  }
}

bool GlanceParentInteractive(views::View* contents) {
  auto* overlay = static_cast<Overlay*>(contents->GetViewByID(kGlanceViewId));
  return !overlay || overlay->interactive();
}

void HideGlance(views::View* contents) {
  if (auto* view = contents->GetViewByID(kGlanceViewId)) {
    static_cast<Overlay*>(view)->ResetAnimation();
    if (auto* frame = contents->GetViewByID(kGlanceFrameId))
      frame->SetVisible(false);
    auto removed = contents->RemoveChildViewT(view);
    contents->InvalidateLayout();
  }
}

void ShowGlance(BrowserWindowInterface* window,
                views::View* contents,
                views::View* foreground) {
  auto* frame = contents->GetViewByID(kGlanceFrameId);
  if (!frame)
    frame = contents->AddChildView(std::make_unique<GlanceFrame>(window));
  static_cast<GlanceFrame*>(frame)->Track(foreground);
  contents->AddChildViewAt(
      std::make_unique<Overlay>(window, contents, foreground),
      contents->GetIndexOf(foreground).value());
  contents->ReorderChildView(
      frame, contents->GetIndexOf(foreground).value() -
                 (contents->GetIndexOf(frame).value() <
                          contents->GetIndexOf(foreground).value()
                      ? 1
                      : 0));
  contents->InvalidateLayout();
  if (!gfx::Animation::PrefersReducedMotion() &&
      gfx::Animation::ShouldRenderRichAnimation()) {
    if (!foreground->layer()) {
      foreground->SetPaintToLayer();
    }
    gfx::Transform start;
    start.Translate(contents->width() * .04f, contents->height() * .05f);
    start.Scale(.9f, .9f);
    foreground->layer()->SetTransform(start);
    foreground->layer()->SetOpacity(0.f);
    views::AnimationBuilder()
        .Once()
        .SetDuration(base::Milliseconds(400))
        .SetTransform(foreground->layer(), gfx::Transform(),
                      gfx::Tween::EASE_OUT)
        .SetOpacity(foreground->layer(), 1.f, gfx::Tween::EASE_OUT);
  } else if (foreground->layer()) {
    foreground->layer()->SetTransform(gfx::Transform());
    foreground->layer()->SetOpacity(1.f);
  }
}

}  // namespace open_desktop
