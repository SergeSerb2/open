#ifndef OPEN_SIDEBAR_REVEAL_H_
#define OPEN_SIDEBAR_REVEAL_H_

#include <array>
#include <deque>
#include <optional>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "open/overlays.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/compositor_animation_observer.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

class BrowserView;
class VerticalTabStripRegionView;

namespace open_desktop {

// The only owner of the sidebar's position. Layout gives the strip region and
// the header their final bounds. This class moves both layers with the same
// transform in the same compositor frame, and decides which of the page and
// the sidebar takes input.
class SidebarReveal : public ui::CompositorAnimationObserver,
                      public views::WidgetObserver {
 public:
  // Reasons that keep the Compact Mode sidebar open. They are tracked in every
  // mode, so a bubble that is open when Compact Mode starts keeps its anchor.
  enum class Hold {
    kHover,
    kUserShow,
    kPopup,
    kFlash,
    kRenaming,
    kDragging,
    kEmptyTab,
    kEditing,
    kBubble,
    kMenu,
  };

  SidebarReveal(BrowserView* view, bool compact);
  SidebarReveal(const SidebarReveal&) = delete;
  SidebarReveal& operator=(const SidebarReveal&) = delete;
  ~SidebarReveal() override;

  void SetCompact(bool compact);
  void SetHold(Hold hold, bool enabled);
  bool Holds(Hold hold) const { return holds_.contains(hold); }
  // What the sidebar moves to, without waiting for the motion.
  bool revealed() const { return !compact_ || !holds_.empty(); }
  SidebarPlacement placement() const;

  // `point` is in BrowserView coordinates, also when it has left the window.
  void Pointer(gfx::Point point);
  // An inactive app gets no pointer events.
  void PointerLost();
  // Follows each BrowserView layout.
  void Layout();
  // A new document knows nothing of the state and holds of the previous one.
  void PageAttached();

  base::DictValue State() const;
  // The offsets that were applied to the two layers, one entry per frame.
  base::ListValue TakeFrames();

 private:
  enum class Phase { kDocked, kHidden, kRevealing, kShown, kHiding };
  enum class Curve { kReveal, kHide, kToggle };

  // ui::CompositorAnimationObserver:
  void OnAnimationStep(base::TimeTicks timestamp) override;
  void OnCompositingShuttingDown(ui::Compositor* compositor) override;

  // views::WidgetObserver:
  void OnWidgetChildAdded(views::Widget* parent, views::Widget* child) override;
  void OnWidgetVisibilityChanged(views::Widget* widget, bool visible) override;
  void OnWidgetDestroying(views::Widget* widget) override;

  VerticalTabStripRegionView* strip() const;
  bool moving() const {
    return phase_ == Phase::kRevealing || phase_ == Phase::kHiding;
  }
  bool takes_input() const;
  float HiddenOffset() const;
  void Slide(bool shown, Curve curve);
  void Finish();
  void Resolve();
  void Relayout(bool reflow);
  void Apply();
#if BUILDFLAG(IS_MAC)
  void PositionWindowButtons();
  std::optional<std::array<double, 3>> button_origins_;
#endif
  void SyncInput();
  void Track();
  void SchedulePoll(base::TimeDelta delay);
  void Poll();
  void Leave();
  void SetHovered(bool hovered);
  void SyncPresentation();
  void SyncFrameGeometry();
  bool PointerOrFocusInside() const;
  void UpdateBubbles();
  void UpdateMenus();
  void NativeMenuTracking(bool open);

  const raw_ptr<BrowserView> view_;
  bool compact_;
  // The geometry of the floating card. It changes only while the sidebar is
  // hidden or at rest, never during a motion.
  bool card_;
  Phase phase_;
  base::flat_set<Hold> holds_;

  float offset_ = 0;
  float from_ = 0;
  Curve curve_ = Curve::kReveal;
  std::optional<base::TimeTicks> start_;
  bool reflowed_ = false;
  std::deque<base::DictValue> frames_;

  std::optional<gfx::Point> pointer_;
  std::optional<gfx::Point> cursor_;
  bool hovered_ = false;
  // The page's last presentation.
  bool page_card_ = false;
  bool concealed_ = false;
  int frame_top_ = -1;
  int frame_height_ = -1;
  std::optional<std::vector<gfx::RectF>> input_;
  base::OneShotTimer poll_;
  base::TimeDelta poll_interval_ = base::Milliseconds(75);
  int stationary_polls_ = 0;
  base::OneShotTimer leave_;

  base::flat_set<raw_ptr<views::Widget>> bubbles_;
  base::flat_set<raw_ptr<views::Widget>> menus_;
  bool native_menu_ = false;
  base::ScopedClosureRunner menu_tracking_;
  base::ScopedMultiSourceObservation<views::Widget, views::WidgetObserver>
      widgets_{this};
  base::ScopedObservation<ui::Compositor, ui::CompositorAnimationObserver>
      frame_{this};
};

}  // namespace open_desktop
#endif
