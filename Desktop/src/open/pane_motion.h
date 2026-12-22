#ifndef OPEN_PANE_MOTION_H_
#define OPEN_PANE_MOTION_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/color/color_variant.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"

class BrowserWindowInterface;
namespace content {
class WebContents;
}
namespace tabs {
class TabInterface;
}
namespace ui {
class Layer;
}
namespace views {
class WebView;
}  // namespace views

namespace open_desktop {

inline constexpr int kPaneMotionId = 819522;
inline constexpr int kPeekBackdropId = 819523;
inline constexpr int kPeekControlsId = 819524;

// A page on screen: the view that the layout places, and its page.
struct Pane {
  raw_ptr<views::View> container;
  raw_ptr<views::WebView> page;
};

// Moves the pages of one window from the picture before a change to the picture
// after it. The change itself is applied at once: tabs, focus and layout are
// final before the first frame. Only layers move, all in the same tick, so a
// new change can start from the picture that is on screen.
//
// Each page is laid out once at its final size. A growing page is uncovered.
// A shrinking page keeps its previous picture over it as the clip closes.
class PaneMotion : public views::View, public views::AnimationDelegateViews {
  METADATA_HEADER(PaneMotion, views::View)

 public:
  PaneMotion(BrowserWindowInterface* window, views::View* contents);
  ~PaneMotion() override;

  static PaneMotion* From(const views::View* contents);

  // Remember the picture on screen. The first call before a layout counts.
  void Capture();
  // The final layout is applied: start to move, or stay on it.
  void LaidOut(std::vector<Pane> panes);
  // Where the tab of this page view was laid out when it was last on screen.
  std::optional<gfx::Rect> PageBounds(const views::View* page) const;

 private:
  // A rectangle of the page area and what it shows: a page at `scale`, from the
  // page's top left corner.
  struct Look {
    gfx::RectF rect;
    float scale = 1.f;
    float opacity = 1.f;
    bool operator==(const Look&) const = default;
  };
  // A page that was on screen when the change began.
  struct Seen {
    Seen();
    Seen(Seen&&);
    Seen& operator=(Seen&&);
    ~Seen();
    std::string tab;
    Look look;
    gfx::Rect bounds;
    // The height of the header above the page.
    int header = 0;
    std::optional<ui::ColorVariant> header_color;
    // The source page behind a Peek.
    bool dimmed = false;
    bool peek = false;
    std::string source;
    gfx::Rect link;
    std::vector<std::unique_ptr<ui::Layer>> picture;
  };
  struct Item {
    Item();
    Item(Item&&);
    Item& operator=(Item&&);
    ~Item();
    std::unique_ptr<views::ViewTracker> view;
    // Of a pane or a ghost.
    std::string tab;
    Look from;
    Look to;
    // The part of the movement in which the opacity changes.
    double fade_start = 0;
    double fade_end = 1;
    bool grows = false;
    bool ghost = false;
    // A ghost of a Peek can come back with Undo.
    bool peek = false;
    std::string source;
    gfx::Rect link;
  };
  class Ghost;
  class Shadow;
  class Plate;

  // gfx::AnimationDelegate:
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;

  void Start();
  // The clock of a movement runs from the moment its first picture is on
  // screen, or from kFirstPicture later in a window that shows no frames.
  void StartClock();
  void StopClock();
  void Finish();
  // The panes that move got another tab or another place.
  bool Superseded() const;
  void UpdatePeekViews();
  // Capture before a page on screen leaves: its tab still has its data then, and
  // its renderer, which draws the picture, still runs.
  void WatchPages();
  void Remove(views::ViewTracker& view);
  Look At(const Item& item, double progress) const;
  Look LookOf(const views::View* view) const;
  static void Show(views::View* view, const Look& look);
  static void Reset(views::View* view);
  static gfx::Rect PageRect(const views::View* container,
                            const views::View* page);
  Look FromLink(const gfx::Rect& link,
                const std::string& source,
                const gfx::Rect& bounds) const;
  Look BesideEdge(const gfx::Rect& bounds) const;
  Item& Add(views::View* view, Look from, Look to);
  // The lowest place among the views of the page area that is below its panes.
  size_t BelowPanes() const;
  // The place of the header of `pane`, in the color of that header.
  void AddBand(gfx::Rect pane, int header, ui::ColorVariant color);
  views::View* AddGhost(Seen& seen, bool above);
  views::View* Foreground() const;
  // The tab of a page view. A closed tab has left the window and lost its data,
  // but its page stays in the view until the browser view shows the next one.
  tabs::TabInterface* TabOf(const views::View* page) const;
  std::string TabIn(const Pane& pane) const;
  std::optional<gfx::Rect> PageBounds(const std::string& tab) const;
  std::string TabIn(const views::View* container) const;

  base::WeakPtr<BrowserWindowInterface> window_;
  raw_ptr<views::View> contents_;
  std::vector<std::pair<std::unique_ptr<views::ViewTracker>,
                        std::unique_ptr<views::ViewTracker>>>
      panes_;
  // Page rectangles by tab, with the size of the page area they belong to.
  std::map<std::string, std::pair<gfx::Rect, gfx::Size>> pages_;

  bool captured_ = false;
  gfx::Point captured_origin_;
  std::vector<Seen> seen_;

  // The pages on screen, after the last layout.
  std::vector<base::CallbackListSubscription> leaving_;

  std::vector<Item> items_;
  double growth_start_ = 0;
  gfx::Tween::Type curve_ = gfx::Tween::LINEAR;
  gfx::LinearAnimation animation_;
  base::OneShotTimer first_picture_;
  // The page area owns these, and can destroy them first.
  views::ViewTracker shadow_;
  views::ViewTracker plate_;
  std::string plate_tab_;
  base::WeakPtrFactory<PaneMotion> presented_{this};
};

// For the page area of any window: without a PaneMotion these do nothing.
void CapturePanes(views::View* contents);
void PanesLaidOut(views::View* contents, std::vector<Pane> panes);

}  // namespace open_desktop

#endif  // OPEN_PANE_MOTION_H_
