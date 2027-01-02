/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 * Reveal and hide motion adapted from Zen a9b6d24f,
 * src/zen/compact-mode/sidebar.inc.css:167-278, and the toggle motion from
 * src/zen/compact-mode/ZenCompactMode.mjs:427-556. */

#include "open/sidebar_reveal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <utility>

#include "base/functional/bind.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "content/public/browser/web_contents.h"
#include "open/chrome_views.h"
#include "open/overlay_surface.h"
#include "open/sidebar_ui.h"
#include "open/surfaces.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/geometry/cubic_bezier.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget_delegate.h"

namespace open_desktop {
namespace {

constexpr base::TimeDelta kLeaveDelay = base::Milliseconds(150);
constexpr base::TimeDelta kPollInterval = base::Milliseconds(75);
constexpr base::TimeDelta kMaxPollInterval = base::Seconds(1);
constexpr int kFastStationaryPolls = 4;
constexpr int kEdge = 6;
constexpr size_t kMaxFrames = 600;

// Progress of the 250 ms reveal at each percent of its time. It overshoots to
// 1.010904 at 73%.
constexpr std::array kSpring = {
    0.f, 0.002748f, 0.010544f, 0.022757f, 0.038804f, 0.058151f, 0.080308f,
    0.104828f, 0.131301f, 0.159358f, 0.188662f, 0.21891f, 0.249828f, 0.281172f,
    0.312724f, 0.344288f, 0.375693f, 0.40679f, 0.437447f, 0.467549f, 0.497f,
    0.525718f, 0.553633f, 0.580688f, 0.60684f, 0.632052f, 0.656298f, 0.679562f,
    0.701831f, 0.723104f, 0.743381f, 0.76267f, 0.780983f, 0.798335f, 0.814744f,
    0.830233f, 0.844826f, 0.858549f, 0.87143f, 0.883498f, 0.894782f, 0.905314f,
    0.915125f, 0.924247f, 0.93271f, 0.940547f, 0.947787f, 0.954463f, 0.960603f,
    0.966239f, 0.971397f, 0.976106f, 0.980394f, 0.984286f, 0.987808f, 0.990984f,
    0.993837f, 0.99639f, 0.998664f, 1.000679f, 1.002456f, 1.004011f, 1.005363f,
    1.006528f, 1.007522f, 1.008359f, 1.009054f, 1.009618f, 1.010065f, 1.010405f,
    1.010649f, 1.010808f, 1.01089f, 1.010904f, 1.010857f, 1.010757f, 1.010611f,
    1.010425f, 1.010205f, 1.009955f, 1.009681f, 1.009387f, 1.009077f, 1.008754f,
    1.008422f, 1.008083f, 1.00774f, 1.007396f, 1.007052f, 1.00671f, 1.006372f,
    1.00604f, 1.005713f, 1.005394f, 1.005083f, 1.004782f, 1.004489f, 1.004207f,
    1.003935f, 1.003674f, 1.003423f,
};
static_assert(std::size(kSpring) == 101);

float Spring(double t) {
  const double step = t * (std::size(kSpring) - 1);
  const size_t i =
      std::min(static_cast<size_t>(step), std::size(kSpring) - 2);
  return std::lerp(kSpring[i], kSpring[i + 1], static_cast<float>(step - i));
}

// A critically damped spring that settles to 0.1% in one unit of time. Zen
// asks its motion library for a spring with no bounce.
float Settle(double t) {
  constexpr double kFrequency = 9.2334;
  return 1 - (1 + kFrequency * t) * std::exp(-kFrequency * t);
}

constexpr std::array kHoldNames = {
    "hover",    "user-show", "popup",   "flash",  "renaming",
    "dragging", "empty-tab", "editing", "bubble", "menu"};

float LayerOffset(const views::View* view) {
  return view->layer() ? view->layer()->transform().To2dTranslation().x() : 0;
}

}  // namespace

SidebarReveal::SidebarReveal(BrowserView* view, bool compact)
    : view_(view),
      compact_(compact),
      card_(compact),
      phase_(compact ? Phase::kHidden : Phase::kDocked) {
  strip()->SetProperty(views::kLayerTransformIsVisualOnlyKey, true);
  view_->top_container()->SetProperty(views::kLayerTransformIsVisualOnlyKey,
                                      true);
  widgets_.AddObservation(view_->GetWidget());
#if BUILDFLAG(IS_MAC)
  menu_tracking_ = ObserveMenuTracking(base::BindRepeating(
      &SidebarReveal::NativeMenuTracking, base::Unretained(this)));
#endif
}

SidebarReveal::~SidebarReveal() = default;

VerticalTabStripRegionView* SidebarReveal::strip() const {
  return view_->vertical_tab_strip_region_view_for_testing();
}

SidebarPlacement SidebarReveal::placement() const {
  return {.card = card_, .over_page = phase_ != Phase::kDocked};
}

bool SidebarReveal::takes_input() const {
  if (!UsesSidebarLayout(view_))
    return !BUILDFLAG(IS_MAC);
  return phase_ != Phase::kHidden && phase_ != Phase::kHiding;
}

float SidebarReveal::HiddenOffset() const {
  // Zen moves the card by its width and float, less one pixel.
  const int distance = strip()->width() + (card_ ? 7 : 0);
  return GetFrameMode(view_).right ? distance : -distance;
}

void SidebarReveal::SetCompact(bool compact) {
  if (compact_ == compact)
    return;
  leave_.Stop();
  for (auto hold : {Hold::kHover, Hold::kUserShow, Hold::kFlash})
    holds_.erase(hold);
  if (!hovered_)
    poll_.Stop();
  compact_ = compact;
  if (phase_ == Phase::kHidden) {
    // Off-screen, the card can turn into the docked strip unseen.
    card_ = false;
  } else if (revealed()) {
    // The sidebar is on screen and stays there.
    if (!moving())
      Finish();
    if (phase_ != Phase::kHiding)
      return;
  }
  Slide(revealed(), Curve::kToggle);
}

void SidebarReveal::SetHold(Hold hold, bool enabled) {
  if (holds_.contains(hold) == enabled)
    return;
  if (enabled)
    holds_.insert(hold);
  else
    holds_.erase(hold);
  if (hold == Hold::kHover && !enabled) {
    leave_.Stop();
    if (!hovered_)
      poll_.Stop();
  }
  const bool shown = phase_ != Phase::kHidden && phase_ != Phase::kHiding;
  if (revealed() != shown)
    Slide(!shown, shown ? Curve::kHide : Curve::kReveal);
}

void SidebarReveal::Slide(bool shown, Curve curve) {
  // Views lose the focus and popovers close while the window goes away.
  if (!widgets_.IsObservingAnySource())
    return;
  const bool from_hidden = phase_ == Phase::kHidden;
  const SidebarPlacement before = placement();
  phase_ = shown ? Phase::kRevealing : Phase::kHiding;
  curve_ = curve;
  start_.reset();
  if (!UsesSidebarLayout(view_))
    return Finish();
  // A page that gains width gets it here, before the sidebar leaves.
  reflowed_ = placement().over_page != before.over_page;
  if (from_hidden || placement() != before)
    Relayout(reflowed_);
  if (from_hidden)
    offset_ = HiddenOffset();
  from_ = offset_;
  auto* compositor = view_->GetWidget()->GetCompositor();
  if (!compositor || !view_->GetWidget()->IsVisible() ||
      gfx::Animation::PrefersReducedMotion() ||
      !gfx::Animation::ShouldRenderRichAnimation()) {
    return Finish();
  }
  Apply();
  SyncInput();
  if (!frame_.IsObserving())
    frame_.Observe(compositor);
}

void SidebarReveal::Resolve() {
  frame_.Reset();
  start_.reset();
  phase_ = !revealed() ? Phase::kHidden
           : compact_  ? Phase::kShown
                       : Phase::kDocked;
  card_ = compact_;
}

void SidebarReveal::Finish() {
  const SidebarPlacement before = placement();
  Resolve();
  // A page that loses width loses it here, after the sidebar has arrived.
  if (placement() != before)
    Relayout(placement().over_page != before.over_page);
  offset_ = phase_ == Phase::kHidden ? HiddenOffset() : 0;
  Apply();
  SyncInput();
  SyncFrameGeometry();
}

void SidebarReveal::Relayout(bool reflow) {
  // The page moves and changes its size. The browser's frame waits for the
  // page's new frame, so the old picture never shows at the new place.
  if (reflow)
    view_->multi_contents_view()->SyncNextResize();
  strip()->InvalidateLayout();
  strip()->SchedulePaint();
  view_->InvalidateLayout();
  view_->GetWidget()->LayoutRootViewIfNecessary();
}

void SidebarReveal::Layout() {
#if BUILDFLAG(IS_MAC)
  if (!view_->browser_widget() || view_->browser_widget()->IsClosed())
    return;
#endif
  if (moving() && !UsesSidebarLayout(view_))
    Resolve();
  if (!moving())
    offset_ = phase_ == Phase::kHidden ? HiddenOffset() : 0;
  Apply();
  SyncInput();
  SyncFrameGeometry();
}

void SidebarReveal::Apply() {
#if BUILDFLAG(IS_MAC)
  PositionWindowButtons();
#endif
  // Both layers need the same transform, including in browser fullscreen.
  if (auto* header = view_->top_container(); !header->layer()) {
    header->SetPaintToLayer();
    header->layer()->SetFillsBoundsOpaquely(false);
  }
  const auto transform = gfx::Transform::MakeTranslation(
      UsesSidebarLayout(view_) ? offset_ : 0, 0);
  for (views::View* view :
       {static_cast<views::View*>(strip()),
        static_cast<views::View*>(view_->top_container())}) {
    if (view->layer() && view->layer()->transform() != transform)
      view->layer()->SetTransform(transform);
  }
}

void SidebarReveal::SyncInput() {
  const bool on = takes_input();
  auto* region = strip();
  auto* sidebar =
      static_cast<views::WebView*>(region->GetViewByID(kSidebarViewId));
  if (region->GetCanProcessEventsWithinSubtree() != on) {
    region->SetCanProcessEventsWithinSubtree(on);
    view_->top_container()->SetCanProcessEventsWithinSubtree(on);
    if (!on) {
      auto* page =
          view_->browser()->GetTabStripModel()->GetActiveWebContents();
      if (page && region->Contains(view_->GetFocusManager()->GetFocusedView()))
        page->Focus();
    }
    sidebar->SetFocusBehavior(on ? views::View::FocusBehavior::ALWAYS
                                 : views::View::FocusBehavior::NEVER);
  }
  // The page is a native child that stays at its final bounds, so Views hit
  // tests do not reach it. The resize handle needs its own part of it.
  std::vector<gfx::RectF> rects;
  if (on) {
    gfx::Rect rect = sidebar->GetLocalBounds();
    rect.Subtract(views::View::ConvertRectToTarget(region, sidebar,
                                                   region->GetResizeBounds()));
    if (!rect.IsEmpty())
      rects.emplace_back(rect);
  }
  if (input_ != rects) {
    SetInputRects(sidebar->web_contents(), rects);
    input_ = std::move(rects);
  }
  SetSidebarCardVisible(region, card_ && phase_ != Phase::kHidden &&
                                    UsesSidebarLayout(view_));
  SyncPresentation();
}

void SidebarReveal::OnAnimationStep(base::TimeTicks timestamp) {
  // The slide starts after the frame that waits for the page.
  if (std::exchange(reflowed_, false))
    return;
  if (!start_)
    start_ = timestamp;
  const base::TimeDelta length =
      curve_ == Curve::kReveal ? base::Milliseconds(250)
      : curve_ == Curve::kHide ? base::Milliseconds(150)
                               : base::Milliseconds(100);
  const double t = std::max(0.0, (timestamp - *start_) / length);
  if (t >= 1) {
    Finish();
  } else {
    float progress =
        curve_ == Curve::kReveal ? Spring(t)
        : curve_ == Curve::kHide
            ? static_cast<float>(gfx::CubicBezier(.25, .1, .25, 1).Solve(t))
            : Settle(t);
    // The docked strip touches the window edge and has no room to overshoot.
    if (!card_)
      progress = std::min(progress, 1.f);
    const float to = phase_ == Phase::kHiding ? HiddenOffset() : 0;
    offset_ = std::lerp(from_, to, progress);
    Apply();
  }
  frames_.push_back(
      base::DictValue()
          .Set("time_ms", timestamp.since_origin().InMillisecondsF())
          .Set("header", LayerOffset(view_->top_container()))
          .Set("card", LayerOffset(strip()))
          .Set("moving", moving()));
  if (frames_.size() > kMaxFrames)
    frames_.pop_front();
}

void SidebarReveal::OnCompositingShuttingDown(ui::Compositor*) {
  Resolve();
}

void SidebarReveal::Pointer(gfx::Point point) {
  pointer_ = point;
  cursor_ = display::Screen::Get()->GetCursorScreenPoint();
  stationary_polls_ = 0;
  poll_interval_ = kPollInterval;
  Track();
}

void SidebarReveal::PointerLost() {
  poll_.Stop();
  stationary_polls_ = 0;
  poll_interval_ = kPollInterval;
  SetHovered(false);
  Leave();
}

void SidebarReveal::SchedulePoll(base::TimeDelta delay) {
  poll_.Start(FROM_HERE, delay, this, &SidebarReveal::Poll);
}

void SidebarReveal::Poll() {
  if (!hovered_ && !Holds(Hold::kHover))
    return;
  const gfx::Point cursor = display::Screen::Get()->GetCursorScreenPoint();
  if (cursor_ == cursor) {
    // A cursor that rests in the window sends an event when it moves again,
    // also when it leaves. Outside the window only this timer sees it, so
    // back off while stationary to avoid 13 Hz idle wakeups.
    if (view_->GetBoundsInScreen().Contains(cursor))
      return;
    if (++stationary_polls_ > kFastStationaryPolls)
      poll_interval_ = std::min(poll_interval_ * 2, kMaxPollInterval);
    SchedulePoll(poll_interval_);
    return;
  }
  cursor_ = cursor;
  stationary_polls_ = 0;
  poll_interval_ = kPollInterval;
  gfx::Point point = cursor;
  views::View::ConvertPointFromScreen(view_, &point);
  pointer_ = point;
  Track();
}

void SidebarReveal::Track() {
  auto* region = strip();
  // The fixed final rectangle, never the moving layer.
  auto inside = [&] {
    return takes_input() && region->IsDrawn() &&
           region->bounds().Contains(*pointer_);
  };
  if (compact_ && UsesSidebarLayout(view_)) {
    const int x = GetFrameMode(view_).right
                      ? view_->width() - 1 - pointer_->x()
                      : pointer_->x();
    const int y = pointer_->y();
    const bool edge = x >= 0 && x < kEdge && y >= 0 && y < view_->height();
    const bool near = Holds(Hold::kHover) && x >= -200 &&
                      x <= region->width() + 12 && y >= -7 &&
                      y <= view_->height() + 7;
    if (edge || near || inside()) {
      leave_.Stop();
      SetHold(Hold::kHover, true);
    } else {
      Leave();
    }
  }
  SetHovered(inside());
  if (hovered_ || Holds(Hold::kHover)) {
    if (!poll_.IsRunning()) {
      stationary_polls_ = 0;
      poll_interval_ = kPollInterval;
      SchedulePoll(poll_interval_);
    }
  } else {
    poll_.Stop();
  }
}

void SidebarReveal::Leave() {
  if (Holds(Hold::kHover) && !leave_.IsRunning()) {
    leave_.Start(FROM_HERE, kLeaveDelay,
                 base::BindOnce(&SidebarReveal::SetHold, base::Unretained(this),
                                Hold::kHover, false));
  }
}

void SidebarReveal::SetHovered(bool hovered) {
  if (hovered || hovered_)
    strip()->SetHovered(hovered);
  if (hovered_ == hovered)
    return;
  hovered_ = hovered;
  SetSidebarHovered(strip(), hovered);
}

void SidebarReveal::SyncPresentation() {
  const bool concealed = phase_ == Phase::kHidden && UsesSidebarLayout(view_);
  if (concealed_ == concealed && page_card_ == card_)
    return;
  concealed_ = concealed;
  page_card_ = card_;
  SetSidebarPresentation(strip(), card_, concealed_);
  if (concealed)
    SetHovered(false);
}

void SidebarReveal::SyncFrameGeometry() {
  auto* region = strip();
  auto* sidebar = region ? region->GetViewByID(kSidebarViewId) : nullptr;
  if (!sidebar)
    return;
  gfx::Point origin;
  views::View::ConvertPointToTarget(sidebar, view_, &origin);
  const int top = origin.y();
  const int height = view_->height();
  if (frame_top_ == top && frame_height_ == height)
    return;
  frame_top_ = top;
  frame_height_ = height;
  SetSidebarFrameGeometry(region, top, height);
}

void SidebarReveal::PageAttached() {
  SetSidebarHovered(strip(), hovered_);
  SetSidebarPresentation(strip(), page_card_, concealed_);
  frame_top_ = -1;
  frame_height_ = -1;
  SyncFrameGeometry();
}

bool SidebarReveal::PointerOrFocusInside() const {
  if (!takes_input())
    return false;
  if (pointer_ && strip()->bounds().Contains(*pointer_))
    return true;
  const auto* focused = view_->GetFocusManager()->GetFocusedView();
  return focused && view_->GetWidget()->IsActive() &&
         (strip()->Contains(focused) ||
          view_->top_container()->Contains(focused));
}

void SidebarReveal::OnWidgetChildAdded(views::Widget*, views::Widget* child) {
  if (widgets_.IsObservingSource(child))
    return;
  if (child->widget_delegate() &&
      child->widget_delegate()->AsBubbleDialogDelegate()) {
    widgets_.AddObservation(child);
    if (child->IsVisible()) {
      bubbles_.insert(child);
      UpdateBubbles();
    }
  } else if (child->GetName() == "MenuHost" && PointerOrFocusInside()) {
    widgets_.AddObservation(child);
    menus_.insert(child);
    UpdateMenus();
  }
}

void SidebarReveal::OnWidgetVisibilityChanged(views::Widget* widget,
                                              bool visible) {
  if (widget == view_->GetWidget())
    return;
  if (visible) {
    if (widget->widget_delegate() &&
        widget->widget_delegate()->AsBubbleDialogDelegate()) {
      bubbles_.insert(widget);
      UpdateBubbles();
    }
    return;
  }
  // The owner of a bubble can delete its delegate before the widget.
  if (bubbles_.erase(widget))
    UpdateBubbles();
  if (menus_.erase(widget))
    UpdateMenus();
}

void SidebarReveal::OnWidgetDestroying(views::Widget* widget) {
  if (widget == view_->GetWidget()) {
    poll_.Stop();
    leave_.Stop();
    frame_.Reset();
    menu_tracking_.RunAndReset();
    bubbles_.clear();
    menus_.clear();
    widgets_.RemoveAllObservations();
    return;
  }
  widgets_.RemoveObservation(widget);
  if (bubbles_.erase(widget))
    UpdateBubbles();
  if (menus_.erase(widget))
    UpdateMenus();
}

void SidebarReveal::UpdateBubbles() {
  // The sidebar is the anchor of every bubble below it or its header.
  SetHold(Hold::kBubble,
          std::ranges::any_of(bubbles_, [&](views::Widget* widget) {
            auto* delegate = widget->widget_delegate();
            const auto* anchor =
                delegate ? delegate->AsBubbleDialogDelegate()->GetAnchorView()
                         : nullptr;
            return anchor && (strip()->Contains(anchor) ||
                              view_->top_container()->Contains(anchor));
          }));
}

void SidebarReveal::UpdateMenus() {
  SetHold(Hold::kMenu, native_menu_ || !menus_.empty());
}

void SidebarReveal::NativeMenuTracking(bool open) {
  native_menu_ = open && PointerOrFocusInside();
  UpdateMenus();
}

base::DictValue SidebarReveal::State() const {
  constexpr std::array kPhases = {"docked", "hidden", "revealing", "shown",
                                  "hiding"};
  base::ListValue holds;
  for (auto hold : holds_)
    holds.Append(kHoldNames[static_cast<size_t>(hold)]);
  return base::DictValue()
      .Set("state", kPhases[static_cast<size_t>(phase_)])
      .Set("holds", std::move(holds))
      .Set("card", card_)
      .Set("over_page", placement().over_page)
      .Set("takes_input", takes_input())
      .Set("hovered", hovered_)
      .Set("hidden_offset", HiddenOffset())
      .Set("header_offset", LayerOffset(view_->top_container()))
      .Set("card_offset", LayerOffset(strip()));
}

base::ListValue SidebarReveal::TakeFrames() {
  base::ListValue frames;
  for (auto& frame : frames_)
    frames.Append(std::move(frame));
  frames_.clear();
  return frames;
}

}  // namespace open_desktop
