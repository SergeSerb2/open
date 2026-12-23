#include "open/pane_motion.h"
#include "open/content_card.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tabs/public/tab_interface.h"
#include "components/viz/common/frame_timing_details.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/peek.h"
#include "open/space_theme.h"
#include "open/surfaces.h"
#include "open/tab_data.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_provider_key.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animator.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/insets_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/shadow_value.h"
#include "ui/gfx/skia_paint_util.h"
#include "ui/views/animation/animation_builder.h"
#include "ui/views/background.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace open_desktop {
namespace {

constexpr auto kOpening = base::Milliseconds(200);
constexpr auto kClosing = base::Milliseconds(150);
constexpr auto kReducedFade = base::Milliseconds(100);
constexpr auto kLoadingDelay = base::Milliseconds(150);
// The longest wait for the first picture of a movement to reach the screen.
constexpr auto kFirstPicture = base::Milliseconds(100);
constexpr int kShadowReach = 24;
// The source page behind a Peek.
constexpr float kBackdropScale = .97f;
constexpr float kBackdropOpacity = .3f;
// The smallest width a Peek starts from, as a part of its final width.
constexpr float kSmallestStart = .1f;

bool ReducedMotion() {
  return gfx::Animation::PrefersReducedMotion() ||
         !gfx::Animation::ShouldRenderRichAnimation();
}

float BackdropScale() {
  return ReducedMotion() ? 1.f : kBackdropScale;
}

// Copies of the page surfaces under `layer`. A copy shows the last frame for as
// long as it exists, also when its page goes to another view or closes.
void CopySurfaces(const ui::Layer* layer,
                  const ui::Layer* top,
                  std::vector<std::unique_ptr<ui::Layer>>& copies) {
  if (!layer->visible())
    return;
  if (layer->type() == ui::LAYER_SURFACE) {
    auto copy = layer->Clone();
    gfx::Transform transform;
    layer->GetTargetTransformRelativeTo(top, &transform);
    copy->SetTransform(transform);
    copy->SetBounds(gfx::Rect(layer->size()));
    copies.push_back(std::move(copy));
  }
  for (const ui::Layer* child : layer->children())
    CopySurfaces(child, top, copies);
}

// The motion moves layers only. Layout keeps the pages at their final size.
void EnsureLayer(views::View* view) {
  view->SetProperty(views::kLayerTransformIsVisualOnlyKey, true);
  if (view->layer())
    return;
  view->SetPaintToLayer();
  view->layer()->SetFillsBoundsOpaquely(false);
}

gfx::RectF Scaled(const gfx::RectF& rect,
                  const gfx::Rect& around,
                  float scale) {
  const gfx::PointF center = gfx::RectF(around).CenterPoint();
  return gfx::RectF(center.x() + (rect.x() - center.x()) * scale,
                    center.y() + (rect.y() - center.y()) * scale,
                    rect.width() * scale, rect.height() * scale);
}

// The color of the header that fills the top `height` of a pane.
std::optional<ui::ColorVariant> HeaderColor(const views::View* container,
                                            int height) {
  for (const views::View* child : container->children()) {
    if (height > 0 && child->GetVisible() && child->background() &&
        child->bounds() == gfx::Rect(container->width(), height)) {
      return child->background()->color();
    }
  }
  return std::nullopt;
}

float Between(float a, float b, double progress) {
  return static_cast<float>(a + (b - a) * progress);
}

}  // namespace

// The last frame of a page that has left its view.
class PaneMotion::Ghost : public views::View {
  METADATA_HEADER(Ghost, views::View)
 public:
  explicit Ghost(std::vector<std::unique_ptr<ui::Layer>> picture)
      : picture_(std::move(picture)) {
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetCanProcessEventsWithinSubtree(false);
    SetPaintToLayer(ui::LAYER_NOT_DRAWN);
    layer()->SetFillsBoundsOpaquely(false);
    for (auto& part : picture_)
      layer()->Add(part.get());
  }

 private:
  std::vector<std::unique_ptr<ui::Layer>> picture_;
};
BEGIN_METADATA(PaneMotion, Ghost)
END_METADATA

// The shadow around the Peek card. It leaves the card itself empty: there is
// no page yet when the card appears, and a shadow drawn there is a gray plate.
class PaneMotion::Shadow : public views::View {
  METADATA_HEADER(Shadow, views::View)
 public:
  Shadow() {
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetCanProcessEventsWithinSubtree(false);
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
  }

 private:
  void OnPaint(gfx::Canvas* canvas) override {
    gfx::RectF card(GetLocalBounds());
    card.Inset(kShadowReach);
    if (card.IsEmpty())
      return;
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(SK_ColorTRANSPARENT);
    flags.setLooper(gfx::CreateShadowDrawLooper(
        {gfx::ShadowValue(gfx::Vector2d(0, 3), 8.0,
                          SkColorSetARGB(0x3d, 0x00, 0x00, 0x00))}));
    canvas->Save();
    canvas->sk_canvas()->clipRRect(
        static_cast<SkRRect>(gfx::RRectF(card, kContentCardRadius)),
        SkClipOp::kDifference, true);
    canvas->DrawRoundRect(card, kContentCardRadius, flags);
    canvas->Restore();
  }
};
BEGIN_METADATA(PaneMotion, Shadow)
END_METADATA

// Covers a Peek until its page has painted: the page's own background color
// when it is known, the theme's before that, and the host after a short wait.
class PaneMotion::Plate : public views::View,
                          public content::WebContentsObserver {
  METADATA_HEADER(Plate, views::View)
 public:
  explicit Plate(content::WebContents* page)
      : content::WebContentsObserver(page) {
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetCanProcessEventsWithinSubtree(false);
    SetPaintToLayer(ui::LAYER_NOT_DRAWN);
    layer()->SetFillsBoundsOpaquely(false);
    layer()->SetRoundedCornerRadius(gfx::RoundedCornersF(kContentCardRadius));
    SetLayoutManager(std::make_unique<views::FillLayout>());
    cover_ = AddChildView(std::make_unique<views::View>());
    cover_->SetPaintToLayer();
    cover_->SetLayoutManager(std::make_unique<views::FillLayout>());
    host_ = cover_->AddChildView(std::make_unique<views::Label>());
    host_->SetAutoColorReadabilityEnabled(false);
    host_->SetSubpixelRenderingEnabled(false);
    host_->SetPaintToLayer();
    host_->layer()->SetFillsBoundsOpaquely(false);
    host_->layer()->SetOpacity(0.f);
    wait_.Start(FROM_HERE, kLoadingDelay, this, &Plate::ShowHost);
    if (!page->IsLoading())
      WaitForFrame();
  }

  bool waiting() const { return web_contents() != nullptr; }

  // The page has a frame. A cover that still fades in with its card first
  // becomes opaque: the page would show through it, vanish and come back.
  void Dissolve() {
    if (!drawn_ || layer()->opacity() < 1.f)
      return;
    drawn_ = false;
    host_->layer()->GetAnimator()->AbortAllAnimations();
    if (ReducedMotion()) {
      SetVisible(false);
      return;
    }
    views::AnimationBuilder()
        .OnEnded(base::BindOnce(
            [](base::WeakPtr<Plate> plate) {
              if (plate)
                plate->SetVisible(false);
            },
            weak_.GetWeakPtr()))
        .Once()
        .SetDuration(base::Milliseconds(80))
        .SetOpacity(cover_->layer(), 0.f, gfx::Tween::LINEAR);
  }

 private:
  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    UpdateColors();
  }
  void OnBackgroundColorChanged() override { UpdateColors(); }
  void UpdateColors() {
    if (!GetWidget())
      return;
    const bool dark =
        GetWidget()->GetColorMode() == ui::ColorProviderKey::ColorMode::kDark;
    SkColor plate = SkColorSetA(
        dark ? space_theme::kSail.dark : space_theme::kSail.light, SK_AlphaOPAQUE);
    if (web_contents()) {
      auto color = web_contents()->GetBackgroundColor();
      if (color && SkColorGetA(*color) == SK_AlphaOPAQUE &&
          *color != SK_ColorWHITE)
        plate = *color;
    }
    cover_->SetBackground(views::CreateSolidBackground(plate));
    host_->SetEnabledColor(color_utils::GetColorWithMaxContrast(plate));
    cover_->SchedulePaint();
  }
  void ShowHost() {
    if (!web_contents())
      return;
    std::string host = web_contents()->GetVisibleURL().GetHost();
    if (host.starts_with("www."))
      host.erase(0, 4);
    host_->SetText(base::UTF8ToUTF16(host));
    if (ReducedMotion()) {
      host_->layer()->SetOpacity(.5f);
      return;
    }
    views::AnimationBuilder()
        .Repeatedly()
        .SetDuration(base::Milliseconds(700))
        .SetOpacity(host_->layer(), .55f, gfx::Tween::EASE_IN_OUT)
        .Then()
        .SetDuration(base::Milliseconds(700))
        .SetOpacity(host_->layer(), .25f, gfx::Tween::EASE_IN_OUT);
  }
  void Uncover() {
    wait_.Stop();
    content::WebContentsObserver::Observe(nullptr);
    drawn_ = true;
    Dissolve();
  }
  // Neither load completion nor Blink's paint notification guarantees a
  // submitted frame. A document with no visible content only sends the former.
  void WaitForFrame() {
    if (web_contents()->GetController().IsInitialNavigation() ||
        weak_.HasWeakPtrs())
      return;
    web_contents()->GetPrimaryMainFrame()->InsertVisualStateCallback(
        base::BindOnce(&Plate::OnFrame, weak_.GetWeakPtr()));
  }
  void OnFrame(bool drawn) {
    if (drawn)
      Uncover();
  }
  void PrimaryPageChanged(content::Page&) override {
    weak_.InvalidateWeakPtrs();
    UpdateColors();
  }
  void DidFirstVisuallyNonEmptyPaint() override { WaitForFrame(); }
  void DidStopLoading() override { WaitForFrame(); }
  void PrimaryMainFrameRenderProcessGone(base::TerminationStatus) override {
    Uncover();
  }

  raw_ptr<views::View> cover_;
  raw_ptr<views::Label> host_;
  bool drawn_ = false;
  base::OneShotTimer wait_;
  base::WeakPtrFactory<Plate> weak_{this};
};
BEGIN_METADATA(PaneMotion, Plate)
END_METADATA

PaneMotion::Seen::Seen() = default;
PaneMotion::Seen::Seen(Seen&&) = default;
PaneMotion::Seen& PaneMotion::Seen::operator=(Seen&&) = default;
PaneMotion::Seen::~Seen() = default;
PaneMotion::Item::Item() = default;
PaneMotion::Item::Item(Item&&) = default;
PaneMotion::Item& PaneMotion::Item::operator=(Item&&) = default;
PaneMotion::Item::~Item() = default;

PaneMotion::PaneMotion(BrowserWindowInterface* window, views::View* contents)
    : views::AnimationDelegateViews(this),
      window_(window->GetWeakPtr()),
      contents_(contents),
      animation_(kOpening, gfx::LinearAnimation::kDefaultFrameRate, this) {
  SetID(kPaneMotionId);
  SetProperty(views::kViewIgnoredByLayoutKey, true);
  SetCanProcessEventsWithinSubtree(false);
}

PaneMotion::~PaneMotion() = default;

PaneMotion* PaneMotion::From(const views::View* contents) {
  return static_cast<PaneMotion*>(
      const_cast<views::View*>(contents)->GetViewByID(kPaneMotionId));
}

tabs::TabInterface* PaneMotion::TabOf(const views::View* page) const {
  auto* contents = static_cast<const views::WebView*>(page)->web_contents();
  const auto* strip = window_ ? window_->GetTabStripModel() : nullptr;
  const int index = strip && contents ? strip->GetIndexOfWebContents(contents)
                                      : TabStripModel::kNoTab;
  return index == TabStripModel::kNoTab ? nullptr : strip->GetTabAtIndex(index);
}

std::string PaneMotion::TabIn(const Pane& pane) const {
  auto* tab = TabOf(pane.page);
  return tab ? OpenTabData::Id(tab) : std::string();
}

PaneMotion::Look PaneMotion::At(const Item& item, double progress) const {
  if (progress >= 1.)
    return item.to;
  if (item.grows)
    progress = std::max(0., progress - growth_start_) / (1. - growth_start_);
  const double moved = gfx::Tween::CalculateValue(curve_, progress);
  const double faded =
      std::clamp((progress - item.fade_start) /
                     std::max(item.fade_end - item.fade_start, .001),
                 0., 1.);
  Look look;
  look.rect =
      gfx::RectF(Between(item.from.rect.x(), item.to.rect.x(), moved),
                 Between(item.from.rect.y(), item.to.rect.y(), moved),
                 Between(item.from.rect.width(), item.to.rect.width(), moved),
                 Between(item.from.rect.height(), item.to.rect.height(), moved));
  look.scale = Between(item.from.scale, item.to.scale, moved);
  look.opacity = Between(item.from.opacity, item.to.opacity, faded);
  return look;
}

PaneMotion::Look PaneMotion::LookOf(const views::View* view) const {
  for (const auto& item : items_) {
    if (item.view->view() == view)
      return At(item, animation_.GetCurrentValue());
  }
  return {gfx::RectF(view->bounds()), 1.f, 1.f};
}

void PaneMotion::Show(views::View* view, const Look& look) {
  auto* layer = view->layer();
  gfx::Transform transform;
  transform.Translate(look.rect.x() - view->x(), look.rect.y() - view->y());
  transform.Scale(look.scale, look.scale);
  layer->SetTransform(transform);
  layer->SetOpacity(look.opacity);
  const gfx::Size part(
      std::max(1, base::ClampRound(look.rect.width() / look.scale)),
      std::max(1, base::ClampRound(look.rect.height() / look.scale)));
  // An empty rectangle means no clip.
  layer->SetClipRect(part == view->size() ? gfx::Rect() : gfx::Rect(part));
}

void PaneMotion::Reset(views::View* view) {
  if (auto* layer = view->layer()) {
    layer->SetTransform(gfx::Transform());
    layer->SetOpacity(1.f);
    layer->SetClipRect(gfx::Rect());
  }
}

gfx::Rect PaneMotion::PageRect(const views::View* container,
                               const views::View* page) {
  return page->bounds() + container->bounds().OffsetFromOrigin();
}

void PaneMotion::Remove(views::ViewTracker& view) {
  if (view)
    contents_->RemoveChildViewT(view.view());
}

void PaneMotion::Capture() {
  if (captured_ || !window_ || window_->GetTabStripModel()->closing_all())
    return;
  captured_ = true;
  contents_->InvalidateLayout();
  captured_origin_ = gfx::Point();
  ConvertPointToWidget(contents_, &captured_origin_);
  seen_.clear();

  auto remember = [&](views::View* view, const views::View* page, bool dimmed) {
    auto* tab = TabOf(page);
    if (!tab)
      return;
    EnsureLayer(view);
    Seen seen;
    seen.tab = OpenTabData::Id(tab);
    seen.bounds = view->bounds();
    seen.look = LookOf(view);
    seen.header = page == view ? 0 : page->y();
    seen.header_color = HeaderColor(view, seen.header);
    seen.dimmed = dimmed;
    seen.peek = !dimmed && OpenTabData::From(tab).parent();
    if (const auto* origin = PeekOrigin::Of(tab->GetContents())) {
      seen.source = origin->source;
      seen.link = origin->link;
    }
    CopySurfaces(view->layer(), view->layer(), seen.picture);
    seen_.push_back(std::move(seen));
  };
  for (const auto& [container, page] : panes_) {
    auto* view = container->view();
    if (view && view->GetVisible() && page->view())
      remember(view, page->view(), false);
  }
  if (auto* backdrop = contents_->GetViewByID(kPeekBackdropId)) {
    const Look now = LookOf(backdrop);
    // Outside a movement the backdrop rests at its reduced size.
    for (views::View* child : backdrop->children()) {
      const size_t count = seen_.size();
      remember(child, child, true);
      if (seen_.size() == count)
        continue;
      auto& seen = seen_.back();
      const bool moving = std::ranges::any_of(items_, [&](const Item& item) {
        return item.view->view() == backdrop;
      });
      seen.look.scale = moving ? now.scale : BackdropScale();
      seen.look.opacity = moving ? now.opacity : kBackdropOpacity;
      seen.look.rect = Scaled(gfx::RectF(child->bounds()),
                              contents_->GetLocalBounds(), seen.look.scale);
    }
  }
  // A Peek that is on its way out can come back with Undo.
  for (auto& item : items_) {
    if (!item.peek || !item.view->view() ||
        std::ranges::contains(seen_, item.tab, &Seen::tab))
      continue;
    Seen seen;
    seen.tab = item.tab;
    seen.bounds = item.view->view()->bounds();
    seen.look = LookOf(item.view->view());
    seen.peek = true;
    seen.source = item.source;
    seen.link = item.link;
    CopySurfaces(item.view->view()->layer(), item.view->view()->layer(),
                 seen.picture);
    seen_.push_back(std::move(seen));
  }
}

std::string PaneMotion::TabIn(const views::View* container) const {
  const auto pane = std::ranges::find_if(panes_, [&](const auto& entry) {
    return entry.first->view() == container;
  });
  return pane == panes_.end() || !pane->second->view()
             ? std::string()
             : TabIn({pane->first->view(),
                      static_cast<views::WebView*>(pane->second->view())});
}

bool PaneMotion::Superseded() const {
  return std::ranges::any_of(items_, [this](const Item& item) {
    if (item.ghost || item.tab.empty())
      return false;
    auto* view = item.view->view();
    return !view || !view->GetVisible() ||
           gfx::RectF(view->bounds()) != item.to.rect || TabIn(view) != item.tab;
  });
}

std::optional<gfx::Rect> PaneMotion::PageBounds(const views::View* page) const {
  auto* tab = TabOf(page);
  return tab ? PageBounds(OpenTabData::Id(tab)) : std::nullopt;
}

std::optional<gfx::Rect> PaneMotion::PageBounds(const std::string& tab) const {
  const auto it = pages_.find(tab);
  if (it == pages_.end() || it->second.second != contents_->size())
    return std::nullopt;
  return it->second.first;
}

void PaneMotion::LaidOut(std::vector<Pane> panes) {
  // OnActiveTabChanged lays out once after HideGlance invalidates the host
  // and clears its WebViews, then again with the new page attached. Only
  // the latter has a destination for the captured page and its backdrop.
  if (captured_ && window_) {
    auto* active = window_->GetTabStripModel()->GetActiveTab();
    if (active && std::ranges::none_of(panes, [&](const Pane& pane) {
          return pane.container->GetVisible() &&
                 pane.page->web_contents() == active->GetContents();
        }))
      return;
  }
  panes_.clear();
  std::erase_if(pages_, [this](const auto& entry) {
    return !window_ || !OpenTabData::Find(window_->GetProfile(), entry.first);
  });
  for (const auto& pane : panes) {
    panes_.emplace_back(std::make_unique<views::ViewTracker>(pane.container),
                        std::make_unique<views::ViewTracker>(pane.page));
    const std::string tab = TabIn(pane);
    if (!tab.empty() && pane.container->GetVisible()) {
      pages_[tab] = {PageRect(pane.container, pane.page), contents_->size()};
    }
  }
  UpdatePeekViews();
  WatchPages();
  if (captured_) {
    captured_ = false;
    if (window_ && GetWidget() && GetWidget()->IsVisible())
      Start();
    else
      Finish();
    seen_.clear();
  } else if (Superseded()) {
    Finish();
  }
  if (items_.empty()) {
    if (auto* backdrop = contents_->GetViewByID(kPeekBackdropId)) {
      const gfx::Rect area = contents_->GetLocalBounds();
      Show(backdrop, {Scaled(gfx::RectF(area), area, BackdropScale()),
                      BackdropScale(), kBackdropOpacity});
    }
    if (Foreground()) {
      auto* page = window_->GetTabStripModel()->GetActiveTab()->GetContents();
      if (auto* origin = PeekOrigin::Of(page))
        origin->fresh = false;
    }
  }
}

void PaneMotion::WatchPages() {
  leaving_.clear();
  auto watch = [this](const views::View* page) {
    if (auto* tab = TabOf(page)) {
      leaving_.push_back(tab->RegisterWillDetach(base::BindRepeating(
          [](PaneMotion* motion, tabs::TabInterface*,
             tabs::TabInterface::DetachReason) { motion->Capture(); },
          base::Unretained(this))));
    }
  };
  for (const auto& [container, page] : panes_) {
    if (container->view() && container->view()->GetVisible() && page->view())
      watch(page->view());
  }
  if (const auto* backdrop = contents_->GetViewByID(kPeekBackdropId)) {
    for (const views::View* child : backdrop->children())
      watch(child);
  }
}

views::View* PaneMotion::Foreground() const {
  auto* active = window_ ? window_->GetTabStripModel()->GetActiveTab() : nullptr;
  if (!active || !contents_->GetViewByID(kGlanceViewId))
    return nullptr;
  for (const auto& [container, page] : panes_) {
    if (page->view() &&
        static_cast<views::WebView*>(page->view())->web_contents() ==
            active->GetContents())
      return container->view();
  }
  return nullptr;
}

void PaneMotion::UpdatePeekViews() {
  auto* foreground = Foreground();
  if (!foreground)
    return;
  auto place = [&](views::View* view, bool above) {
    const size_t from = contents_->GetIndexOf(view).value();
    const size_t at = contents_->GetIndexOf(foreground).value();
    const size_t to = from < at ? at - (above ? 0 : 1) : at + (above ? 1 : 0);
    if (from != to)
      contents_->ReorderChildView(view, to);
  };
  if (!shadow_)
    shadow_.SetView(contents_->AddChildView(std::make_unique<Shadow>()));
  place(shadow_.view(), false);
  gfx::Rect around = foreground->bounds();
  around.Outset(kShadowReach);
  shadow_.view()->SetBoundsRect(around);

  auto* tab = window_->GetTabStripModel()->GetActiveTab();
  auto* page = tab->GetContents();
  if (const std::string id = OpenTabData::Id(tab); plate_tab_ != id) {
    Remove(plate_);
    plate_tab_ = id;
    // The load of a new Peek can start after its tab is added.
    const auto* origin = PeekOrigin::Of(page);
    if (!page->CompletedFirstVisuallyNonEmptyPaint() &&
        (page->IsLoading() || (origin && origin->fresh))) {
      plate_.SetView(contents_->AddChildView(std::make_unique<Plate>(page)));
    }
  }
  if (plate_) {
    place(plate_.view(), true);
    plate_.view()->SetBoundsRect(foreground->bounds());
  }
}

PaneMotion::Look PaneMotion::FromLink(const gfx::Rect& link,
                                      const std::string& source,
                                      const gfx::Rect& bounds) const {
  // The link in the page area: its source page is behind the Peek, back in its
  // pane, or the page below in the stack.
  std::optional<gfx::RectF> at;
  auto inside = [&](const gfx::Rect& page, float scale) {
    gfx::RectF spot(link);
    spot.Offset(page.x(), page.y());
    if (gfx::RectF(page).Contains(spot.CenterPoint()))
      at = Scaled(spot, contents_->GetLocalBounds(), scale);
  };
  if (!link.IsEmpty()) {
    for (const auto& [container, page] : panes_) {
      if (!page->view() || !container->view()->GetVisible())
        continue;
      if (TabIn({container->view(),
                 static_cast<views::WebView*>(page->view())}) == source) {
        inside(PageRect(container->view(), page->view()), 1.f);
      }
    }
    if (!at) {
      const auto seen = std::ranges::find(seen_, source, &Seen::tab);
      if (const auto page = PageBounds(source))
        inside(*page, seen != seen_.end() && seen->dimmed ? BackdropScale() : 1.f);
    }
  }
  if (!at)
    at = Scaled(gfx::RectF(bounds), bounds, .3f);
  Look look;
  look.scale = std::clamp(at->width() / bounds.width(), kSmallestStart, 1.f);
  const float width = bounds.width() * look.scale;
  const float height = std::min(std::max(at->height(), 8.f),
                                bounds.height() * look.scale);
  look.rect = gfx::RectF(at->CenterPoint().x() - width / 2,
                         at->CenterPoint().y() - height / 2, width, height);
  look.opacity = 0.f;
  return look;
}

PaneMotion::Look PaneMotion::BesideEdge(const gfx::Rect& bounds) const {
  constexpr int kNear = 16;
  const gfx::Size area = contents_->size();
  // A sliver at the edge, not a page beyond it: the sidebar is next to the
  // page area.
  Look look{gfx::RectF(bounds), 1.f, 1.f};
  if (bounds.x() > kNear && bounds.right() >= area.width() - kNear) {
    look.rect.set_x(bounds.right() - 1);
    look.rect.set_width(1);
  } else if (bounds.right() < area.width() - kNear && bounds.x() <= kNear) {
    look.rect.set_width(1);
  } else if (bounds.y() > kNear) {
    look.rect.set_y(bounds.bottom() - 1);
    look.rect.set_height(1);
  } else if (bounds.bottom() < area.height() - kNear) {
    look.rect.set_height(1);
  } else {
    look.opacity = 0.f;
  }
  return look;
}

PaneMotion::Item& PaneMotion::Add(views::View* view, Look from, Look to) {
  EnsureLayer(view);
  Item item;
  item.view = std::make_unique<views::ViewTracker>(view);
  item.from = from;
  item.to = to;
  return items_.emplace_back(std::move(item));
}

size_t PaneMotion::BelowPanes() const {
  size_t index = contents_->children().size();
  for (const auto& [container, page] : panes_) {
    if (container->view() && container->view()->GetVisible())
      index =
          std::min(index, contents_->GetIndexOf(container->view()).value());
  }
  // The shadow of the Peek above stays on top of the page below it.
  if (shadow_)
    index = std::min(index, contents_->GetIndexOf(shadow_.view()).value());
  return index;
}

void PaneMotion::AddBand(gfx::Rect pane, int header, ui::ColorVariant color) {
  auto band = std::make_unique<views::View>();
  band->SetProperty(views::kViewIgnoredByLayoutKey, true);
  band->SetCanProcessEventsWithinSubtree(false);
  band->SetBackground(views::CreateSolidBackground(color));
  auto* view = contents_->AddChildViewAt(std::move(band), BelowPanes());
  pane.set_height(header);
  view->SetBoundsRect(pane);
  const Look rest{gfx::RectF(pane), 1.f, 1.f};
  Add(view, rest, rest).ghost = true;
  view->layer()->SetRoundedCornerRadius(
      gfx::RoundedCornersF(kContentCardRadius, kContentCardRadius, 0, 0));
}

views::View* PaneMotion::AddGhost(Seen& seen, bool above) {
  auto ghost = std::make_unique<Ghost>(std::move(seen.picture));
  ghost->layer()->SetRoundedCornerRadius(gfx::RoundedCornersF(kContentCardRadius));
  auto* view = contents_->AddChildViewAt(
      std::move(ghost), above ? contents_->children().size() : BelowPanes());
  view->SetBoundsRect(seen.bounds);
  // A close during loading takes the painted cover back to the link too.
  if (seen.peek && plate_ && plate_tab_ == seen.tab) {
    auto* cover = view->AddChildView(contents_->RemoveChildViewT(plate_.view()));
    plate_.SetView(nullptr);
    cover->SetBoundsRect(view->GetLocalBounds());
  }
  return view;
}

void PaneMotion::Start() {
  const Look shadow_start = shadow_ ? LookOf(shadow_.view()) : Look();
  // The pictures of the movement before this one are in `seen_`.
  for (auto& item : items_) {
    auto* view = item.view->view();
    if (!view)
      continue;
    if (item.ghost)
      contents_->RemoveChildViewT(view);
    else
      Reset(view);
  }
  items_.clear();
  StopClock();

  // Split mode moves and resizes the host itself. Rebase the old picture
  // into the new host, including when the active pane changes sides.
  gfx::Point origin_in_widget;
  ConvertPointToWidget(contents_, &origin_in_widget);
  const auto offset = captured_origin_ - origin_in_widget;
  for (auto& seen : seen_) {
    seen.bounds.Offset(offset);
    seen.look.rect.Offset(offset.x(), offset.y());
  }

  const bool reduced = ReducedMotion();
  auto* active = window_->GetTabStripModel()->GetActiveTab();
  auto* root = active ? OpenTabData::From(active).parent() : nullptr;
  const std::string shown = active ? OpenTabData::Id(active) : std::string();
  auto* origin = active ? PeekOrigin::Of(active->GetContents()) : nullptr;
  growth_start_ = 0;
  const bool opens = root && origin && std::exchange(origin->fresh, false);
  bool survives = false;
  bool arrives = false;
  bool uncovered = false;
  std::vector<std::string> present;

  for (const auto& [container, page] : panes_) {
    auto* view = container->view();
    if (!view || !view->GetVisible() || !page->view())
      continue;
    const std::string tab =
        TabIn({view, static_cast<views::WebView*>(page->view())});
    if (tab.empty())
      continue;
    present.push_back(tab);
    const gfx::Rect bounds = view->bounds();
    const Look rest{gfx::RectF(bounds), 1.f, 1.f};
    const auto seen = std::ranges::find(seen_, tab, &Seen::tab);
    if (seen != seen_.end()) {
      survives = true;
      Look before = seen->look;
      // The source page goes from behind the Peek back to its own pane, which
      // can have a header above the page.
      if (seen->dimmed) {
        before.rect = Scaled(gfx::RectF(bounds), contents_->GetLocalBounds(),
                             before.scale);
      }
      // The page stays where it is on screen when its header comes or goes, and
      // moves to its new place with the pane.
      const float header = page->view()->y() - seen->header;
      Look start = before;
      if (!seen->dimmed && header < 0) {
        start.rect.Inset(gfx::InsetsF::TLBR(-header, 0, 0, 0));
        uncovered = true;
      }
      // The page slides down from under the top of the window. The new header
      // still moves to its place: keep that place in its color.
      if (auto color = HeaderColor(view, page->view()->y());
          color && !reduced && !seen->dimmed && header > 0) {
        AddBand(bounds, page->view()->y(), *color);
      }
      if (start != rest)
        Add(view, start, rest).tab = tab;
      // The new page is already at its final size. Carry the old surface
      // over it until the clip fits, then dissolve the last few pixels.
      if (!seen->dimmed && !seen->peek &&
          (before.rect.width() > bounds.width() ||
           before.rect.height() > bounds.height())) {
        Look gone = reduced ? before : rest;
        gone.opacity = 0.f;
        // The picture slides down with the page and uncovers the new header.
        if (header > 0)
          gone.rect.Inset(gfx::InsetsF::TLBR(header, 0, 0, 0));
        auto& picture = Add(AddGhost(*seen, true), before, gone);
        picture.ghost = true;
        picture.fade_start = .8;
      }
    } else if (root) {
      if (opens && tab == shown) {
        arrives = true;
        auto& item =
            Add(view, FromLink(origin->link, origin->source, bounds), rest);
        item.tab = tab;
        item.grows = !reduced;
        item.fade_end = .2;
      }
    } else {
      arrives = true;
      Add(view, BesideEdge(bounds), rest).tab = tab;
    }
  }

  if (auto* backdrop = contents_->GetViewByID(kPeekBackdropId)) {
    const gfx::Rect area = contents_->GetLocalBounds();
    const Look rest{Scaled(gfx::RectF(area), area, BackdropScale()),
                    BackdropScale(), kBackdropOpacity};
    std::optional<Look> before;
    for (views::View* child : backdrop->children()) {
      auto* tab = TabOf(child);
      if (!tab)
        continue;
      present.push_back(OpenTabData::Id(tab));
      const auto seen =
          std::ranges::find(seen_, present.back(), &Seen::tab);
      if (seen != seen_.end() && !before) {
        survives = true;
        before = Look{Scaled(gfx::RectF(area), area, seen->look.scale),
                      seen->look.scale, seen->look.opacity};
      }
    }
    Show(backdrop, rest);
    if (before && *before != rest)
      Add(backdrop, *before, rest);
    // The buttons belong to the card and come with it.
    if (auto* controls = contents_->GetViewByID(kPeekControlsId);
        controls && opens && before && before->opacity != rest.opacity) {
      Look hidden{gfx::RectF(controls->bounds()), 1.f, 0.f};
      Look visible = hidden;
      visible.opacity = 1.f;
      Add(controls, hidden, visible).fade_start = .4;
    }
  }

  // Pages that left.
  bool leaves = false;
  std::optional<std::pair<Look, Look>> closing;
  gfx::Rect closing_bounds;
  for (auto& seen : seen_) {
    if (!survives || std::ranges::contains(present, seen.tab))
      continue;
    Look to = seen.look;
    bool above = false;
    double fade_start = 0;
    if (seen.dimmed) {
      to.opacity = 0.f;
    } else if (seen.peek) {
      auto* tab = OpenTabData::Find(window_->GetProfile(), seen.tab);
      const bool below =
          tab && root && std::ranges::contains(OpenTabData::From(root).peeks(),
                                               tab);
      if (!below) {
        leaves = true;
        above = true;
        to = FromLink(seen.link, seen.source, seen.bounds);
        fade_start = .6;
        closing = {seen.look, to};
        closing_bounds = seen.bounds;
      }
    } else {
      leaves = true;
      to = BesideEdge(seen.bounds);
    }
    if (reduced) {
      to.opacity = 0.f;
      above = true;
      to.rect = seen.look.rect;
      to.scale = seen.look.scale;
      fade_start = 0;
    }
    auto* ghost = AddGhost(seen, above);
    auto& item = Add(ghost, seen.look, to);
    item.fade_start = fade_start;
    item.ghost = true;
    item.peek = seen.peek;
    item.tab = seen.tab;
    item.source = seen.source;
    item.link = seen.link;
  }

  // The headers of a split that ends leave at once. Their color stays until the
  // page that remains has risen over it.
  for (const auto& seen : seen_) {
    if (survives && uncovered && !reduced && !seen.dimmed && seen.header_color)
      AddBand(seen.bounds, seen.header, *seen.header_color);
  }

  if (!Foreground()) {
    Remove(plate_);
    plate_tab_.clear();
  }
  if (!survives) {
    Finish();
    return;
  }

  // The shadow and the cover follow their card. The shadow shows only while the
  // card has nearly its final shape.
  auto around = [](const Look& card) {
    Look look = card;
    const float reach = kShadowReach * card.scale;
    look.rect.Outset(reach);
    return look;
  };
  if (auto* foreground = Foreground()) {
    const auto card = std::ranges::find_if(items_, [&](const Item& item) {
      return item.view->view() == foreground;
    });
    if (card != items_.end()) {
      const Look from = card->from, to = card->to;
      const double fade_end = card->fade_end;
      const bool grows = card->grows;
      Look shadow = around(from);
      shadow.rect.set_height((foreground->height() + 2 * kShadowReach) *
                             from.scale);
      shadow.opacity = 0.f;
      auto& item = Add(shadow_.view(), shadow, around(to));
      item.fade_start = .5;
      item.grows = grows;
      if (plate_) {
        auto& cover = Add(plate_.view(), from, to);
        cover.grows = grows;
        cover.fade_end = fade_end;
      }
    }
  } else if (shadow_) {
    Look here = shadow_start;
    Look gone = here;
    if (closing && !reduced) {
      gone = around(closing->second);
      gone.rect.set_height((closing_bounds.height() + 2 * kShadowReach) *
                           closing->second.scale);
    }
    gone.opacity = 0.f;
    Add(shadow_.view(), here, gone).fade_end = .4;
  }

  if (reduced) {
    if (!arrives && !leaves) {
      Finish();
      return;
    }
    // Nothing moves. New and departing pictures crossfade.
    std::erase_if(items_, [](const Item& item) {
      return !item.ghost && item.from.opacity == item.to.opacity;
    });
    for (auto& item : items_) {
      item.from.rect = item.to.rect;
      item.from.scale = item.to.scale;
      item.fade_start = 0;
      item.fade_end = 1;
    }
  }
  if (items_.empty()) {
    Finish();
    return;
  }
  for (const auto& [container, page] : panes_) {
    if (!reduced && container->view() && container->view()->layer()) {
      container->view()->layer()->SetRoundedCornerRadius(
          gfx::RoundedCornersF(kContentCardRadius));
    }
  }
  const bool peek = opens || closing;
  curve_ = !peek   ? gfx::Tween::FAST_OUT_SLOW_IN
           : opens ? gfx::Tween::LINEAR_OUT_SLOW_IN
                   : gfx::Tween::EASE_OUT;
  animation_.SetDuration(reduced                ? kReducedFade
                         : leaves && !arrives ? kClosing
                                              : kOpening);
  // The first picture can wait for the surfaces of pages that changed places.
  // A clock that already runs then skips the start of the movement.
  animation_.SetCurrentValue(0);
  AnimationProgressed(&animation_);
  first_picture_.Start(FROM_HERE, kFirstPicture, this, &PaneMotion::StartClock);
  GetWidget()->GetCompositor()->RequestSuccessfulPresentationTimeForNextFrame(
      base::BindOnce(
          [](base::WeakPtr<PaneMotion> motion, const viz::FrameTimingDetails&) {
            if (motion)
              motion->StartClock();
          },
          presented_.GetWeakPtr()));
}

void PaneMotion::StartClock() {
  StopClock();
  animation_.Start();
}

void PaneMotion::StopClock() {
  first_picture_.Stop();
  presented_.InvalidateWeakPtrs();
  animation_.Stop();
}

void PaneMotion::AnimationProgressed(const gfx::Animation* animation) {
  // Dim immediately. Give the page the first 40 ms of the opening to
  // submit its frame, then grow the painted card on the same timeline.
  if (plate_ && static_cast<Plate*>(plate_.view())->waiting())
    growth_start_ = std::min(.2, animation->GetCurrentValue());
  for (const auto& item : items_) {
    if (auto* view = item.view->view())
      Show(view, At(item, animation->GetCurrentValue()));
  }
  if (plate_) {
    auto* page = Foreground();
    if (page && plate_.view()->layer()->opacity() < 1.f)
      page->layer()->SetOpacity(0.f);
    static_cast<Plate*>(plate_.view())->Dissolve();
  }
}

void PaneMotion::AnimationEnded(const gfx::Animation* animation) {
  Finish();
}

void PaneMotion::Finish() {
  auto items = std::exchange(items_, {});
  StopClock();
  for (auto& item : items) {
    auto* view = item.view->view();
    if (!view)
      continue;
    if (item.ghost)
      contents_->RemoveChildViewT(view);
    else if (view->GetID() == kPeekBackdropId)
      Show(view, item.to);
    else
      Reset(view);
  }
  if (plate_)
    static_cast<Plate*>(plate_.view())->Dissolve();
  for (const auto& [container, page] : panes_) {
    if (container->view() && container->view()->layer())
      container->view()->layer()->SetRoundedCornerRadius({});
  }
  if (!Foreground()) {
    Remove(shadow_);
    Remove(plate_);
    plate_tab_.clear();
  }
}

BEGIN_METADATA(PaneMotion)
END_METADATA

void CapturePanes(views::View* contents) {
  if (auto* motion = PaneMotion::From(contents))
    motion->Capture();
}

void PanesLaidOut(views::View* contents, std::vector<Pane> panes) {
  if (auto* motion = PaneMotion::From(contents))
    motion->LaidOut(std::move(panes));
}

}  // namespace open_desktop
