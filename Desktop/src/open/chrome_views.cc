// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Developer toolbar adapted from src/zen/browser-toolbar/ at a9b6d24f:
// ZenBrowserToolbar.sys.mjs, zen-browser-toolbar.css,
// zen-browser-toolbar.inc.xhtml and ZenPortraitCapture.sys.mjs.

#include "open/chrome_views.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "cc/paint/paint_shader.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/url_formatter.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/overlays.h"
#include "open/site_control.h"
#include "open/space_colors.h"
#include "open/surfaces.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "open/tab_drag.h"
#include "open/translate/bar_entry.h"
#include "open/translate/config.h"
#include "open/translate/controller.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/color/color_provider_key.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_conversions.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/canvas_image_source.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/shadow_value.h"
#include "ui/gfx/skia_paint_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/animation_builder.h"
#include "ui/views/background.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/slider.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace open_desktop {
namespace {

enum class IconKind {
  kDeveloper,
  kPortrait,
  kScreenshot,
  kConsole,
  kNetwork,
  kInspector,
  kDots,
  kSidebar,
  kBack,
  kForward,
  kReload,
  kLink,
  kSliders,
  kSplitLayout,
  kClose,
  kTranslate,
};

void PaintGlyph(gfx::Canvas* canvas,
                IconKind kind,
                const gfx::RectF& box,
                SkColor color) {
  const float s = std::min(box.width(), box.height());
  const float ox = box.x() + (box.width() - s) / 2.f;
  const float oy = box.y() + (box.height() - s) / 2.f;
  auto pt = [&](float x, float y) {
    return SkPoint::Make(ox + x * s / 16.f, oy + y * s / 16.f);
  };
  auto sc = [&](float v) { return v * s / 16.f; };

  cc::PaintFlags stroke;
  stroke.setAntiAlias(true);
  stroke.setStyle(cc::PaintFlags::kStroke_Style);
  stroke.setStrokeWidth(sc(1.4f));
  stroke.setStrokeCap(cc::PaintFlags::kRound_Cap);
  stroke.setStrokeJoin(cc::PaintFlags::kRound_Join);
  stroke.setColor(color);

  cc::PaintFlags fill;
  fill.setAntiAlias(true);
  fill.setStyle(cc::PaintFlags::kFill_Style);
  fill.setColor(color);

  switch (kind) {
    case IconKind::kDeveloper: {
      SkPathBuilder p;
      p.moveTo(pt(5, 4)).lineTo(pt(1, 8)).lineTo(pt(5, 12));
      p.moveTo(pt(11, 4)).lineTo(pt(15, 8)).lineTo(pt(11, 12));
      p.moveTo(pt(9, 2)).lineTo(pt(7, 14));
      canvas->DrawPath(p.detach(), stroke);
      break;
    }
    case IconKind::kPortrait: {
      canvas->DrawRoundRect(gfx::RectF(ox + sc(2), oy + sc(2), sc(12), sc(12)),
                            sc(2), stroke);
      SkPathBuilder p;
      p.moveTo(pt(2, 11)).lineTo(pt(6, 7)).lineTo(pt(10, 11)).lineTo(pt(14, 8));
      canvas->DrawPath(p.detach(), stroke);
      canvas->DrawCircle(gfx::PointF(ox + sc(11), oy + sc(5)), sc(1.3f), fill);
      break;
    }
    case IconKind::kScreenshot: {
      SkPathBuilder p;
      p.moveTo(pt(1, 5))
          .lineTo(pt(5, 5))
          .lineTo(pt(6, 3))
          .lineTo(pt(10, 3))
          .lineTo(pt(11, 5))
          .lineTo(pt(15, 5))
          .lineTo(pt(15, 14))
          .lineTo(pt(1, 14))
          .close();
      canvas->DrawPath(p.detach(), stroke);
      canvas->DrawCircle(gfx::PointF(ox + sc(8), oy + sc(9)), sc(2.5f), stroke);
      break;
    }
    case IconKind::kConsole: {
      SkPathBuilder p;
      p.moveTo(pt(2, 4)).lineTo(pt(6, 8)).lineTo(pt(2, 12));
      p.moveTo(pt(8, 12)).lineTo(pt(14, 12));
      canvas->DrawPath(p.detach(), stroke);
      break;
    }
    case IconKind::kNetwork: {
      SkPathBuilder p;
      p.moveTo(pt(1, 8))
          .lineTo(pt(4, 8))
          .lineTo(pt(6, 2))
          .lineTo(pt(9, 14))
          .lineTo(pt(12, 8))
          .lineTo(pt(15, 8));
      canvas->DrawPath(p.detach(), stroke);
      break;
    }
    case IconKind::kInspector: {
      SkPathBuilder p;
      p.moveTo(pt(3, 1))
          .lineTo(pt(14, 8))
          .lineTo(pt(9, 9))
          .lineTo(pt(12, 14))
          .lineTo(pt(9, 15))
          .lineTo(pt(6, 10))
          .lineTo(pt(3, 13))
          .close();
      canvas->DrawPath(p.detach(), stroke);
      break;
    }
    case IconKind::kDots: {
      const float r = sc(1.15f);
      for (float cx : {3.f, 8.f, 13.f}) {
        canvas->DrawCircle(gfx::PointF(ox + sc(cx), oy + sc(8.f)), r, fill);
      }
      break;
    }
    case IconKind::kSidebar: {
      gfx::RectF rect(ox + sc(2.f), oy + sc(2.75f), sc(12.f), sc(10.5f));
      canvas->DrawRoundRect(rect, sc(2.f), stroke);
      canvas->DrawLine(gfx::PointF(ox + sc(6.25f), oy + sc(2.75f)),
                       gfx::PointF(ox + sc(6.25f), oy + sc(13.25f)), stroke);
      stroke.setStrokeWidth(sc(1.1f));
      canvas->DrawLine(gfx::PointF(ox + sc(3.6f), oy + sc(5.5f)),
                       gfx::PointF(ox + sc(4.7f), oy + sc(5.5f)), stroke);
      canvas->DrawLine(gfx::PointF(ox + sc(3.6f), oy + sc(8.f)),
                       gfx::PointF(ox + sc(4.7f), oy + sc(8.f)), stroke);
      break;
    }
    case IconKind::kBack: {
      SkPathBuilder p;
      p.moveTo(pt(13.f, 8.f));
      p.lineTo(pt(3.5f, 8.f));
      p.moveTo(pt(7.5f, 4.f));
      p.lineTo(pt(3.5f, 8.f));
      p.lineTo(pt(7.5f, 12.f));
      canvas->DrawPath(p.detach(), stroke);
      break;
    }
    case IconKind::kForward: {
      SkPathBuilder p;
      p.moveTo(pt(3.f, 8.f));
      p.lineTo(pt(12.5f, 8.f));
      p.moveTo(pt(8.5f, 4.f));
      p.lineTo(pt(12.5f, 8.f));
      p.lineTo(pt(8.5f, 12.f));
      canvas->DrawPath(p.detach(), stroke);
      break;
    }
    case IconKind::kReload: {
      SkPathBuilder p;
      SkRect oval = SkRect::MakeXYWH(ox + sc(3.f), oy + sc(3.f), sc(10.f), sc(10.f));
      p.addArc(oval, -50.f, 290.f);
      canvas->DrawPath(p.detach(), stroke);
      SkPathBuilder head;
      head.moveTo(pt(10.2f, 2.5f));
      head.lineTo(pt(12.6f, 4.5f));
      head.lineTo(pt(9.8f, 5.7f));
      canvas->DrawPath(head.detach(), stroke);
      break;
    }
    case IconKind::kLink: {
      // Diagonal two-link chain.
      SkPathBuilder p;
      p.moveTo(pt(6.5f, 9.5f));
      p.lineTo(pt(9.5f, 6.5f));
      canvas->DrawPath(p.detach(), stroke);
      canvas->Save();
      canvas->sk_canvas()->translate(ox + sc(8.f), oy + sc(8.f));
      canvas->sk_canvas()->rotate(-45.f);
      gfx::RectF left(sc(-6.f), sc(-2.2f), sc(5.2f), sc(4.4f));
      gfx::RectF right(sc(0.8f), sc(-2.2f), sc(5.2f), sc(4.4f));
      canvas->DrawRoundRect(left, sc(2.2f), stroke);
      canvas->DrawRoundRect(right, sc(2.2f), stroke);
      canvas->Restore();
      break;
    }
    case IconKind::kSliders: {
      stroke.setStrokeWidth(sc(1.3f));
      canvas->DrawLine(gfx::PointF(ox + sc(2.5f), oy + sc(5.5f)),
                       gfx::PointF(ox + sc(13.5f), oy + sc(5.5f)), stroke);
      canvas->DrawLine(gfx::PointF(ox + sc(2.5f), oy + sc(10.5f)),
                       gfx::PointF(ox + sc(13.5f), oy + sc(10.5f)), stroke);
      canvas->DrawCircle(gfx::PointF(ox + sc(5.8f), oy + sc(5.5f)), sc(1.7f),
                         fill);
      canvas->DrawCircle(gfx::PointF(ox + sc(10.2f), oy + sc(10.5f)), sc(1.7f),
                         fill);
      break;
    }
    case IconKind::kSplitLayout: {
      gfx::RectF rect(ox + sc(2.f), oy + sc(2.75f), sc(12.f), sc(10.5f));
      canvas->DrawRoundRect(rect, sc(2.f), stroke);
      canvas->DrawLine(gfx::PointF(ox + sc(8.f), oy + sc(2.75f)),
                       gfx::PointF(ox + sc(8.f), oy + sc(13.25f)), stroke);
      break;
    }
    case IconKind::kClose: {
      SkPathBuilder p;
      p.moveTo(pt(4.f, 4.f));
      p.lineTo(pt(12.f, 12.f));
      p.moveTo(pt(12.f, 4.f));
      p.lineTo(pt(4.f, 12.f));
      canvas->DrawPath(p.detach(), stroke);
      break;
    }
    case IconKind::kTranslate: {
      // Same 18x18 glyph as overlays/translate/render.ts.
      auto tp = [&](float x, float y) {
        return SkPoint::Make(ox + x * s / 18.f, oy + y * s / 18.f);
      };
      stroke.setStrokeWidth(s * 1.5f / 18.f);
      SkPathBuilder p;
      p.moveTo(tp(2.5f, 4.5f)).lineTo(tp(9.5f, 4.5f));
      p.moveTo(tp(6.f, 2.75f)).lineTo(tp(6.f, 4.5f));
      p.moveTo(tp(8.4f, 4.5f))
          .cubicTo(tp(7.7f, 7.6f), tp(5.6f, 9.9f), tp(2.9f, 11.f));
      p.moveTo(tp(3.9f, 6.7f))
          .cubicTo(tp(4.7f, 8.4f), tp(6.2f, 9.7f), tp(8.1f, 10.5f));
      p.moveTo(tp(9.f, 15.25f))
          .lineTo(tp(12.25f, 7.75f))
          .lineTo(tp(15.5f, 15.25f));
      p.moveTo(tp(10.1f, 12.75f)).lineTo(tp(14.4f, 12.75f));
      canvas->DrawPath(p.detach(), stroke);
      break;
    }
  }
}

class GlyphImageSource : public gfx::CanvasImageSource {
 public:
  GlyphImageSource(IconKind kind, SkColor color, int size)
      : gfx::CanvasImageSource(gfx::Size(size, size)),
        kind_(kind),
        color_(color) {}

  void Draw(gfx::Canvas* canvas) override {
    PaintGlyph(canvas, kind_, gfx::RectF(gfx::SizeF(size())), color_);
  }

 private:
  IconKind kind_;
  SkColor color_;
};

class IconButton : public views::Button {
  METADATA_HEADER(IconButton, views::Button)
 public:
  IconButton(PressedCallback callback,
             IconKind kind,
             std::u16string name,
             int box_size = 28,
             int icon_size = 16)
      : views::Button(std::move(callback)),
        kind_(kind),
        icon_size_(icon_size) {
    SetPreferredSize(gfx::Size(box_size, box_size));
    SetTooltipText(name);
    GetViewAccessibility().SetName(std::move(name));
    SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
  }

  void SetIconColor(SkColor color) {
    if (custom_color_ != color) {
      custom_color_ = color;
      SchedulePaint();
    }
  }

  void OnThemeChanged() override {
    views::Button::OnThemeChanged();
    SchedulePaint();
  }

  gfx::Rect GetAnchorBoundsInScreen() const override {
    if (GetID() == kSiteButtonId && (!IsDrawn() || size().IsEmpty())) {
      if (const views::View* bar = parent() ? parent()->parent() : nullptr) {
        const gfx::Rect bounds = bar->GetBoundsInScreen();
        return gfx::Rect(bounds.right() - 32, bounds.CenterPoint().y() - 13, 26,
                         26);
      }
    }
    return views::Button::GetAnchorBoundsInScreen();
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const SkColor fg = custom_color_.value_or(
        QuietInkColor(IsDarkTheme(this)));
    if (GetEnabled() &&
        (GetState() == STATE_HOVERED || GetState() == STATE_PRESSED)) {
      cc::PaintFlags bg;
      bg.setAntiAlias(true);
      const U8CPU alpha = GetState() == STATE_PRESSED ? 0x1e : 0x12;
      bg.setColor(SkColorSetA(fg, alpha));
      canvas->DrawRoundRect(gfx::RectF(GetLocalBounds()), 6.f, bg);
    }
    const SkColor draw_color =
        GetEnabled() ? fg : SkColorSetA(fg, static_cast<U8CPU>(SkColorGetA(fg) * 0.4f));
    const float inset = (width() - icon_size_) / 2.f;
    PaintGlyph(canvas, kind_,
               gfx::RectF(inset, (height() - icon_size_) / 2.f, icon_size_,
                          icon_size_),
               draw_color);
  }

 private:
  IconKind kind_;
  int icon_size_;
  std::optional<SkColor> custom_color_;
};
BEGIN_METADATA(IconButton)
END_METADATA

double RelativeLuminance(SkColor c) {
  auto chan = [](U8CPU v) {
    double s = v / 255.0;
    return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * chan(SkColorGetR(c)) + 0.7152 * chan(SkColorGetG(c)) +
         0.0722 * chan(SkColorGetB(c));
}

void PaintSoftCardShadow(gfx::Canvas* canvas,
                         const gfx::Rect& bounds,
                         float radius,
                         SkColor color,
                         float dy,
                         float blur_radius) {
  if (bounds.IsEmpty())
    return;
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kFill_Style);
  flags.setColor(SK_ColorTRANSPARENT);
  // gfx::ShadowValue::blur is 2x Gaussian blur radius (same as CSS blur * 2).
  flags.setLooper(gfx::CreateShadowDrawLooper(
      {gfx::ShadowValue(gfx::Vector2d(0, static_cast<int>(dy)),
                        blur_radius * 2.0, color)}));
  // Only around the card: a page that moves or fades shows what is behind it.
  canvas->Save();
  canvas->sk_canvas()->clipRRect(
      static_cast<SkRRect>(gfx::RRectF(gfx::RectF(bounds), radius)),
      SkClipOp::kDifference, true);
  canvas->DrawRoundRect(gfx::RectF(bounds), radius, flags);
  canvas->Restore();
}

// Fills the view with the frame gradient/color and repaints it on change.
class FrameBackground : public views::Background {
 public:
  explicit FrameBackground(BrowserView* browser_view)
      : browser_view_(browser_view) {}

  void Paint(gfx::Canvas* canvas, views::View* view) const override {
    auto* window = browser_view_->browser();
    // The view owns this background, so it outlives the subscription.
    if (!subscription_) {
      subscription_ = ObserveFrameColor(
          window, base::BindRepeating(&views::View::SchedulePaint,
                                      base::Unretained(view)));
    }
    PaintFrameBackground(canvas, view, browser_view_);
  }

  void OnViewThemeChanged(views::View* view) override { view->SchedulePaint(); }

 protected:
  raw_ptr<BrowserView> browser_view_;

 private:
  mutable base::CallbackListSubscription subscription_;
};

// The docked sidebar's fill. The Compact Mode card paints its own.
class SidebarHeaderBackground : public FrameBackground {
 public:
  using FrameBackground::FrameBackground;

  void Paint(gfx::Canvas* canvas, views::View* view) const override {
    if (!GetSidebarPlacement(view->parent()).card)
      FrameBackground::Paint(canvas, view);
  }
};

constexpr int kSidebarCardId = 819522;

// Fill, border and shadow adapted from Zen a9b6d24f,
// src/zen/compact-mode/zen-compact-mode.css:8-40, zen-tokens.css:249-253 and
// ZenGradientGenerator.mjs:1478-1486.
class SidebarCard : public views::View {
  METADATA_HEADER(SidebarCard, views::View)
 public:
  explicit SidebarCard(BrowserView* browser_view)
      : browser_view_(browser_view) {
    SetID(kSidebarCardId);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetCanProcessEventsWithinSubtree(false);
    SetVisible(false);
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
  }
  void OnPaint(gfx::Canvas* canvas) override {
    if (!subscription_ && browser_view_) {
      subscription_ = ObserveFrameColor(
          browser_view_->browser(),
          base::BindRepeating(&views::View::SchedulePaint,
                              base::Unretained(this)));
    }
    gfx::Rect card = GetLocalBounds();
    card.Inset(kSidebarCardOutset);
    PaintSoftCardShadow(canvas, card, kContentCardRadius,
                        SkColorSetARGB(0x3d, 0x00, 0x00, 0x00), 3.f, 8.f);
    if (browser_view_) {
      PaintFrameBackground(canvas, this, browser_view_, gfx::RectF(card),
                           kContentCardRadius);
    } else {
      cc::PaintFlags fill;
      fill.setAntiAlias(true);
      fill.setColor(WindowBgColor(IsDarkTheme(this)));
      canvas->DrawRoundRect(gfx::RectF(card), kContentCardRadius, fill);
    }
    gfx::RectF border(card);
    border.Inset(.5f);
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kStroke_Style);
    flags.setStrokeWidth(1);
    flags.setColor(SkColorSetARGB(0x26, 0xff, 0xff, 0xff));
    canvas->DrawRoundRect(border, kContentCardRadius - .5f, flags);
  }
  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    SchedulePaint();
  }

 private:
  raw_ptr<BrowserView> browser_view_;
  base::CallbackListSubscription subscription_;
};
BEGIN_METADATA(SidebarCard)
END_METADATA

class WindowFrameBackground : public FrameBackground {
 public:
  using FrameBackground::FrameBackground;

  void Paint(gfx::Canvas* canvas, views::View* view) const override {
    FrameBackground::Paint(canvas, view);
    const bool dark = IsDarkTheme(view);

    auto* multi = browser_view_->multi_contents_view();
    if (!multi || !multi->GetVisible() || !UsesSidebarLayout(browser_view_))
      return;

    const SkColor shadow = SkColorSetARGB(0x3d, 0x00, 0x00, 0x00);
    if (auto* glance = multi->GetViewByID(kGlanceFrameId);
        glance && glance->GetVisible()) {
      // PaneMotion paints the shadow of the Peek card.
      return;
    }

    if (multi->IsInSplitView()) {
      auto* active = multi->GetActiveContentsContainerView();
      if (active && active->GetVisible()) {
        gfx::Rect bounds = active->bounds();
        bounds.Offset(multi->bounds().OffsetFromOrigin());
        PaintSoftCardShadow(canvas, bounds, kContentCardRadius, shadow, 3.f,
                            8.f);
        if (dark) {
          PaintSoftCardShadow(canvas, bounds, kContentCardRadius,
                              SkColorSetARGB(0x33, 0xff, 0xff, 0xff), 0.f, 8.f);
        }
      }
      return;
    }

    if (GetFrameMode(browser_view_).start_page)
      return;
    PaintSoftCardShadow(canvas, multi->bounds(), kContentCardRadius, shadow,
                        3.f, 8.f);
  }
};

class UrlbarTrailingControls
    : public views::View,
      public TabStripModelObserver,
      public content::WebContentsObserver,
      public translate::TranslateController::Observer {
  METADATA_HEADER(UrlbarTrailingControls, views::View)
 public:
  explicit UrlbarTrailingControls(BrowserWindowInterface* browser)
      : browser_(browser) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 2));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);

    if (translate::IsFeatureAvailable()) {
      translate_button_ = AddChildView(std::make_unique<IconButton>(
          base::BindRepeating(&UrlbarTrailingControls::OnTranslate,
                              base::Unretained(this)),
          IconKind::kTranslate, u"Translate", 26, 15));
      translate_button_->SetID(kTranslateButtonId);
      translate_button_->SetVisible(false);
      browser_->GetTabStripModel()->AddObserver(this);
      ObserveActiveTab();
    }

    copy_button_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&UrlbarTrailingControls::OnCopyUrl,
                            base::Unretained(this)),
        IconKind::kLink, u"Copy URL", 26, 15));
    site_button_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&UrlbarTrailingControls::OnSiteSettings,
                            base::Unretained(this)),
        IconKind::kSliders, u"Site Control", 26, 15));
    site_button_->SetID(kSiteButtonId);
    SetVisible(false);
  }

  ~UrlbarTrailingControls() override {
    translate_observation_.Reset();
    Observe(nullptr);
    if (translate_button_ && browser_) {
      browser_->GetTabStripModel()->RemoveObserver(this);
    }
  }

  void SetState(bool hovered, bool floating, bool invalidate) {
    hovered_ = hovered;
    floating_ = floating;
    if (translate_button_) {
      ObserveActiveTab();
    }
    SyncVisibility(invalidate);
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    UpdateColors();
  }

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (!translate_button_) {
      return;
    }
    if (selection.active_tab_changed() ||
        change.type() == TabStripModelChange::kReplaced) {
      ObserveActiveTab();
      SyncVisibility(/*invalidate=*/true);
    }
  }

  // content::WebContentsObserver:
  void WebContentsDestroyed() override {
    translate_observation_.Reset();
    Observe(nullptr);
    translate_state_ = mojom::TranslateState::kNone;
    SyncVisibility(/*invalidate=*/true);
  }

  // translate::TranslateController::Observer:
  void OnTranslateStateChanged(
      content::WebContents* contents,
      const mojom::TranslateBarModel& model) override {
    if (contents != web_contents()) {
      return;
    }
    translate_state_ = model.state;
    SyncVisibility(/*invalidate=*/true);
  }

 private:
  void ObserveActiveTab() {
    auto* active =
        browser_ ? browser_->GetTabStripModel()->GetActiveWebContents()
                 : nullptr;
    if (active == web_contents() &&
        (!active || translate_observation_.IsObserving())) {
      return;
    }
    translate_observation_.Reset();
    Observe(active);
    translate_state_ = mojom::TranslateState::kNone;
    if (active) {
      if (auto* ctrl =
              translate::TranslateController::FromWebContents(active)) {
        translate_observation_.Observe(ctrl);
        translate_state_ = ctrl->state();
      }
    }
  }

  void UpdateColors() {
    const bool dark = IsDarkTheme(this);
    const SkColor color = QuietInkColor(dark);
    copy_button_->SetIconColor(color);
    site_button_->SetIconColor(color);
    if (translate_button_) {
      const bool active =
          translate_state_ == mojom::TranslateState::kTranslated ||
          translate_state_ == mojom::TranslateState::kTranslating;
      translate_button_->SetIconColor(
          active ? ThemeColor(space_theme::kSky, dark) : color);
    }
  }

  void SyncVisibility(bool invalidate) {
    copy_button_->SetEnabled(!LacksPageFor(browser_, IDC_COPY_URL));
    const bool show_hover = hovered_ && !floating_;
    const bool show_translate =
        translate_button_ && !floating_ &&
        translate_state_ != mojom::TranslateState::kNone;
    bool changed = false;
    if (copy_button_->GetVisible() != show_hover) {
      copy_button_->SetVisible(show_hover);
      changed = true;
    }
    if (site_button_->GetVisible() != show_hover) {
      site_button_->SetVisible(show_hover);
      changed = true;
    }
    if (translate_button_ && translate_button_->GetVisible() != show_translate) {
      translate_button_->SetVisible(show_translate);
      changed = true;
    }
    UpdateColors();
    const bool show_any = show_hover || show_translate;
    if (GetVisible() != show_any) {
      SetVisible(show_any);
      changed = true;
    }
    if (changed && invalidate && parent()) {
      parent()->InvalidateLayout();
    }
  }

  void OnTranslate() {
    auto* contents =
        browser_ ? browser_->GetTabStripModel()->GetActiveWebContents()
                 : nullptr;
    if (!contents) {
      return;
    }
    if (translate::IsBarOpenForContents(contents)) {
      if (auto* ctrl =
              translate::TranslateController::FromWebContents(contents)) {
        ctrl->Dismiss();
      }
      return;
    }
    translate::ShowBarForContents(contents, /*focus=*/false);
  }

  void OnCopyUrl() {
    auto* tab = browser_->GetTabStripModel()->GetActiveTab();
    if (!tab)
      return;
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteText(base::UTF8ToUTF16(tab->GetURL().spec()));
    if (auto* view = BrowserView::GetBrowserViewForBrowser(browser_)) {
      ShowToast(view, "copy-url", "Current URL Copied!", "");
    }
  }

  void OnSiteSettings() {
    if (auto* ctrl = site_control::SiteControlController::From(browser_)) {
      if (ctrl->IsOpen()) {
        ctrl->Close();
      } else {
        ctrl->Open();
      }
    }
  }

  raw_ptr<BrowserWindowInterface> browser_;
  raw_ptr<IconButton> translate_button_ = nullptr;
  raw_ptr<IconButton> copy_button_ = nullptr;
  raw_ptr<IconButton> site_button_ = nullptr;
  bool hovered_ = false;
  bool floating_ = false;
  mojom::TranslateState translate_state_ = mojom::TranslateState::kNone;
  base::ScopedObservation<translate::TranslateController,
                          translate::TranslateController::Observer>
      translate_observation_{this};
};
BEGIN_METADATA(UrlbarTrailingControls)
END_METADATA

std::u16string FormatCompactHost(const GURL& url) {
  if (!url.is_valid())
    return std::u16string();
  if (url.SchemeIsHTTPOrHTTPS()) {
    std::string host(url.host());
    if (base::StartsWith(host, "www.", base::CompareCase::INSENSITIVE_ASCII)) {
      host.erase(0, 4);
    }
    return base::UTF8ToUTF16(host);
  }
  return base::UTF8ToUTF16(url.spec());
}

}  // namespace

namespace {
constexpr int kPaneSiteId = 819517;
constexpr int kDeveloperHeight = 40;

// Render a small preview while dragging the hue slider. Only allocate a
// display-resolution bitmap when Copy is pressed.
class PortraitDialog : public views::BubbleDialogDelegate,
                       public views::SliderListener {
 public:
  PortraitDialog(views::View* anchor, const SkBitmap& capture)
      : BubbleDialogDelegate(anchor, views::BubbleBorder::TOP_RIGHT),
        capture_(capture.asImage()),
        size_(display::Screen::Get()
                  ->GetDisplayNearestWindow(
                      anchor->GetWidget()->GetNativeWindow())
                  .GetSizeInPixel()) {
    SetTitle(u"Frame screenshot");
    SetButtonLabel(ui::mojom::DialogButton::kOk, u"Copy");
    SetAcceptCallback(
        base::BindOnce(&PortraitDialog::Copy, base::Unretained(this)));
    auto* body = SetContentsView(std::make_unique<views::View>());
    body->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 10));
    preview_ = body->AddChildView(std::make_unique<views::ImageView>());
    preview_->GetViewAccessibility().SetName(u"Screenshot preview");
    plain_ = body->AddChildView(std::make_unique<views::Checkbox>(
        u"Plain background",
        base::BindRepeating(&PortraitDialog::Refresh, base::Unretained(this))));
    hue_ = body->AddChildView(std::make_unique<views::Slider>(this));
    hue_->GetViewAccessibility().SetName(u"Background hue");
    hue_->SetValue(48.f / 360);
    Refresh();
  }

 private:
  void SliderValueChanged(views::Slider*,
                          float value,
                          float,
                          views::SliderChangeReason) override {
    hue_degrees_ = 360 * value;
    Refresh();
  }

  SkColor Corner(float l, float chroma, float shift) const {
    const float radians =
        (hue_degrees_ + shift) * std::numbers::pi_v<float> / 180;
    auto [x, y, z] = gfx::OklabToXYZD50(l, chroma * std::cos(radians),
                                        chroma * std::sin(radians));
    auto [r, g, b] = gfx::XYZD50ToSRGB(x, y, z);
    return SkColor4f{r, g, b, 1}.toSkColor();
  }

  SkBitmap Render(int width, int height) const {
    SkBitmap image;
    image.allocN32Pixels(width, height);
    SkCanvas canvas(image);
    const SkSamplingOptions linear(SkFilterMode::kLinear);
    if (plain_->GetChecked()) {
      canvas.clear(0xff1c1c1e);
    } else {
      // Map the four texel centers to the corners of the output.
      SkBitmap gradient;
      gradient.allocN32Pixels(2, 2);
      gradient.erase(Corner(.80f, .14f, -30), SkIRect::MakeXYWH(0, 0, 1, 1));
      gradient.erase(Corner(.86f, .12f, 45), SkIRect::MakeXYWH(1, 0, 1, 1));
      gradient.erase(Corner(.88f, .10f, -5), SkIRect::MakeXYWH(0, 1, 1, 1));
      gradient.erase(Corner(.91f, .08f, 20), SkIRect::MakeXYWH(1, 1, 1, 1));
      canvas.drawImageRect(
          gradient.asImage(),
          SkRect::MakeXYWH(-width * .5f, -height * .5f, width * 2, height * 2),
          linear, nullptr);
    }
    float scale = std::min(width * .8f / capture_->width(),
                           height * .76f / capture_->height());
    auto card =
        SkRect::MakeWH(capture_->width() * scale, capture_->height() * scale);
    card.offset((width - card.width()) / 2, (height - card.height()) / 2);
    float radius = card.height() * .018f;
    canvas.clipRRect(SkRRect::MakeRectXY(card, radius, radius), true);
    canvas.drawImageRect(capture_, card, linear, nullptr);
    return image;
  }

  void Refresh() {
    hue_->SetEnabled(!plain_->GetChecked());
    auto image = Render(320, 320 * size_.height() / size_.width());
    preview_->SetImage(ui::ImageModel::FromImageSkia(
        gfx::ImageSkia::CreateFrom1xBitmap(image)));
  }

  void Copy() {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteImage(Render(size_.width(), size_.height()));
  }

  const sk_sp<SkImage> capture_;
  const gfx::Size size_;
  float hue_degrees_ = 48;
  raw_ptr<views::ImageView> preview_;
  raw_ptr<views::Checkbox> plain_;
  raw_ptr<views::Slider> hue_;
};

class DeveloperAddress : public views::Label {
  METADATA_HEADER(DeveloperAddress, views::Label)
 public:
  explicit DeveloperAddress(base::RepeatingClosure open)
      : open_(std::move(open)) {
    SetSelectable(true);
    SetHorizontalAlignment(gfx::ALIGN_LEFT);
    SetAutoColorReadabilityEnabled(false);
    SetEnabledColor(0xffdedce8);
    SetFontList(gfx::FontList("Monospace, 12px"));
    SetFocusBehavior(FocusBehavior::ALWAYS);
  }

 private:
  void OnMouseReleased(const ui::MouseEvent& event) override {
    views::Label::OnMouseReleased(event);
    if (event.IsLeftMouseButton() && !HasSelection())
      open_.Run();
  }
  bool OnKeyPressed(const ui::KeyEvent& event) override {
    if (event.key_code() == ui::VKEY_RETURN ||
        (!event.IsControlDown() && !event.IsAltDown() &&
         !event.IsCommandDown() && event.GetCharacter() >= ' ')) {
      open_.Run();
      return true;
    }
    return views::Label::OnKeyPressed(event);
  }
  base::RepeatingClosure open_;
};
BEGIN_METADATA(DeveloperAddress)
END_METADATA
}  // namespace

bool IsPaneSiteButton(BrowserView* owner, gfx::Point point) {
  auto* pane = owner->GetActiveContentsContainerView();
  if (!pane)
    return false;
  for (int id : {kPaneSiteId, kDeveloperMarkId}) {
    auto* button = pane->GetViewByID(id);
    if (button && button->IsDrawn() &&
        views::View::ConvertRectToTarget(button, owner,
                                         button->GetLocalBounds())
            .Contains(point))
      return true;
  }
  return false;
}

constexpr int kPaneDragThreshold = 8;
// The lifted picture of a pane keeps the pane's shape inside this box.
constexpr gfx::Size kPanePictureBox(180, 120);
constexpr float kPanePictureRadius = 10.f;
constexpr int kPanePictureOffset = 16;

// Floating thumbnail lifted from a split pane while dragging its header.
class PaneDragPicture : public views::View {
  METADATA_HEADER(PaneDragPicture, views::View)
 public:
  explicit PaneDragPicture(std::u16string label) : label_(std::move(label)) {}

  void SetBitmap(SkBitmap bitmap) {
    bitmap_ = std::move(bitmap);
    SchedulePaint();
  }

  void OnPaint(gfx::Canvas* canvas) override {
    const bool dark = IsDarkTheme(this);
    const gfx::Rect bounds = GetLocalBounds();
    if (bounds.IsEmpty())
      return;
    canvas->Save();
    canvas->sk_canvas()->clipRRect(
        static_cast<SkRRect>(
            gfx::RRectF(gfx::RectF(bounds), kPanePictureRadius)),
        SkClipOp::kIntersect, true);
    canvas->FillRect(bounds, ThemeColor(space_theme::kSail, dark));
    if (!bitmap_.drawsNothing()) {
      const auto image = gfx::ImageSkia::CreateFrom1xBitmap(bitmap_);
      canvas->DrawImageInt(image, 0, 0, image.width(), image.height(),
                           bounds.x(), bounds.y(), bounds.width(),
                           bounds.height(), /*filter=*/true);
    } else if (!label_.empty()) {
      gfx::Rect text_rect = bounds;
      text_rect.Inset(gfx::Insets::VH(0, 10));
      canvas->DrawStringRectWithFlags(
          label_, gfx::FontList(), ThemeColor(space_theme::kInk, dark),
          text_rect, gfx::Canvas::TEXT_ALIGN_CENTER);
    }
    canvas->Restore();

    gfx::RectF border_rect(bounds);
    border_rect.Inset(0.5f);
    cc::PaintFlags border;
    border.setAntiAlias(true);
    border.setStyle(cc::PaintFlags::kStroke_Style);
    border.setStrokeWidth(1.f);
    border.setColor(ThemeColor(space_theme::kInk, dark, 0.22));
    canvas->DrawRoundRect(border_rect, kPanePictureRadius, border);
  }

 private:
  std::u16string label_;
  SkBitmap bitmap_;
};
BEGIN_METADATA(PaneDragPicture)
END_METADATA

class SplitPaneHeader : public views::View,
                        public content::WebContentsObserver,
                        public translate::TranslateController::Observer {
  METADATA_HEADER(SplitPaneHeader, views::View)
 public:
  SplitPaneHeader(BrowserView* browser_view, ContentsWebView* contents_view)
      : browser_view_(browser_view), contents_view_(contents_view) {
    SetVisible(false);
    auto* layout = SetLayoutManager(std::make_unique<views::FlexLayout>());
    layout->SetOrientation(views::LayoutOrientation::kHorizontal);
    layout->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
    layout->SetInteriorMargin(gfx::Insets::VH(4, 6));
    layout->SetDefault(views::kMarginsKey, gfx::Insets::VH(0, 2));

    back_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::GoBack, base::Unretained(this)),
        IconKind::kBack, u"Back", 26, 15));
    forward_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::GoForward,
                            base::Unretained(this)),
        IconKind::kForward, u"Forward", 26, 15));
    reload_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::Reload, base::Unretained(this)),
        IconKind::kReload, u"Reload", 26, 15));

    mark_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::OpenSiteMenu,
                            base::Unretained(this)),
        IconKind::kDeveloper, u"Site settings", 28, 18));
    mark_->SetID(kDeveloperMarkId);
    address_ =
        AddChildView(std::make_unique<DeveloperAddress>(base::BindRepeating(
            &SplitPaneHeader::OpenAddress, base::Unretained(this))));
    address_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                                 views::MaximumFlexSizeRule::kUnbounded));
    auto add_tool = [&](IconKind kind, std::u16string name) {
      auto* button = AddChildView(std::make_unique<IconButton>(
          base::BindRepeating(&SplitPaneHeader::Tool, base::Unretained(this),
                              kind),
          kind, std::move(name), 28, 18));
      button->SetIconColor(0xffdedce8);
      return button;
    };
    copy_ = add_tool(IconKind::kLink, u"Copy URL");
    portrait_ = add_tool(IconKind::kPortrait, u"Frame screenshot");
    screenshot_ = add_tool(IconKind::kScreenshot, u"Take a screenshot");
    console_ = add_tool(IconKind::kConsole, u"Console");
    network_ = add_tool(IconKind::kNetwork, u"Network");
    inspector_ = add_tool(IconKind::kInspector, u"Inspector");

    // Centered host box with link icon + compact host text.
    auto* center = AddChildView(std::make_unique<views::View>());
    center_ = center;
    auto* center_layout = center->SetLayoutManager(
        std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 4));
    center_layout->set_main_axis_alignment(
        views::BoxLayout::MainAxisAlignment::kCenter);
    center_layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    center->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                                 views::MaximumFlexSizeRule::kUnbounded));

    copy_icon_ = center->AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::CopyHostUrl,
                            base::Unretained(this)),
        IconKind::kLink, u"Copy URL", 22, 13));
    host_label_ = center->AddChildView(std::make_unique<views::Label>());
    host_label_->SetFontList(gfx::FontList().Derive(
        -1, gfx::Font::NORMAL, gfx::Font::Weight::MEDIUM));
    host_label_->SetElideBehavior(gfx::ELIDE_TAIL);
    host_label_->SetAutoColorReadabilityEnabled(false);

    if (translate::IsFeatureAvailable()) {
      translate_ = AddChildView(std::make_unique<IconButton>(
          base::BindRepeating(&SplitPaneHeader::OpenTranslate,
                              base::Unretained(this)),
          IconKind::kTranslate, u"Translate", 26, 15));
      translate_->SetVisible(false);
    }
    site_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::OpenSiteMenu,
                            base::Unretained(this)),
        IconKind::kSliders, u"Site settings", 26, 15));
    site_->SetID(kPaneSiteId);
    split_layout_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::ToggleLayout,
                            base::Unretained(this)),
        IconKind::kSplitLayout, u"Split layout", 26, 15));
    close_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::ClosePane,
                            base::Unretained(this)),
        IconKind::kClose, u"Close pane", 26, 15));

    attached_ =
        contents_view->AddWebContentsAttachedCallback(base::BindRepeating(
            &SplitPaneHeader::Attached, base::Unretained(this)));
    detached_ =
        contents_view->AddWebContentsDetachedCallback(base::BindRepeating(
            &SplitPaneHeader::Detached, base::Unretained(this)));
    prefs_.Init(browser_view_->GetProfile()->GetPrefs());
    prefs_.Add(
        prefs::kDevToolsAvailability,
        base::BindRepeating(&SplitPaneHeader::Refresh, base::Unretained(this)));
    prefs_.Add(
        "open.developer_mode",
        base::BindRepeating(&SplitPaneHeader::Refresh, base::Unretained(this)));
  }

  ~SplitPaneHeader() override { CancelDrag(); }

  void RemovedFromWidget() override { CancelDrag(); }

  void Attached(views::WebView* view) {
    Observe(view->web_contents());
    ObserveTranslate(view->web_contents());
    Refresh();
  }
  void Detached(views::WebView*) {
    CancelDrag();
    ClosePortrait();
    translate_observation_.Reset();
    Observe(nullptr);
    SetVisible(false);
  }
  void WebContentsDestroyed() override {
    CancelDrag();
    translate_observation_.Reset();
    Observe(nullptr);
  }
  void OnTranslateStateChanged(content::WebContents* contents,
                               const mojom::TranslateBarModel&) override {
    if (contents == web_contents() && GetVisible()) {
      Refresh();
    }
  }

#if BUILDFLAG(IS_MAC)
  void DidToggleFullscreenModeForTab(bool, bool) override {
    auto* widget = browser_view_->browser_widget();
    if (widget && !widget->IsClosed())
      Refresh();
  }
#endif

  void OnBoundsChanged(const gfx::Rect&) override { SizeTools(); }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    views::View::OnPaintBackground(canvas);
    if (!developer_)
      return;
    cc::PaintFlags stripes;
    stripes.setColor(0x0affffff);
    stripes.setStrokeWidth(16);
    for (int x = -height(); x < width() + height(); x += 45)
      canvas->DrawLine(gfx::PointF(x, height()), gfx::PointF(x + height(), 0),
                       stripes);
    canvas->FillRect(gfx::Rect(0, height() - 1, width(), 1), 0x20ffffff);
  }

  void SetTopRoundedCorners(const gfx::RoundedCornersF& radii) {
    if (!radii.IsEmpty()) {
      if (!layer()) {
        SetPaintToLayer();
      }
      layer()->SetRoundedCornerRadius(radii);
      layer()->SetIsFastRoundedCorner(true);
    } else if (layer()) {
      layer()->SetRoundedCornerRadius(gfx::RoundedCornersF());
      layer()->SetIsFastRoundedCorner(false);
    }
  }

  void Update(content::WebContents* contents,
              bool is_in_split,
              bool is_active) {
    if (dragging_ && (!is_in_split || web_contents() != contents)) {
      CancelDrag();
    }
    is_in_split_ = is_in_split;
    is_active_ = is_active;
    if (web_contents() != contents) {
      Observe(contents);
      ObserveTranslate(contents);
    }
    Refresh();
  }

  bool OnMousePressed(const ui::MouseEvent& event) override {
    FocusPaneTab();
    CancelDrag();
    if (is_in_split_ && event.IsOnlyLeftMouseButton()) {
      auto* contents = contents_view_->web_contents();
      auto* tab = contents ? tabs::TabInterface::MaybeGetFromContents(contents)
                           : nullptr;
      if (tab && tab->IsSplit()) {
        drag_armed_ = true;
        drag_tab_ = tab->GetHandle();
        pressed_ = event.location();
      }
    }
    return true;
  }

  // Dragging the header over another pane lifts a thumbnail and swaps the two
  // at release.
  bool OnMouseDragged(const ui::MouseEvent& event) override {
    if (!browser_view_ || !browser_view_->multi_contents_view() ||
        !drag_armed_ || !is_in_split_ || !event.IsOnlyLeftMouseButton()) {
      CancelDrag();
      return true;
    }
    auto* dragged = drag_tab_.Get();
    if (!dragged || !dragged->IsSplit() ||
        dragged->GetContents() != contents_view_->web_contents()) {
      CancelDrag();
      return true;
    }
    if (!dragging_) {
      if ((event.location() - pressed_).Length() < kPaneDragThreshold)
        return true;
      StartDrag(event);
    }
    gfx::Point point = event.location();
    ConvertPointToScreen(this, &point);
    if (drag_picture_) {
      drag_picture_->SetBounds(gfx::Rect(point.x() + kPanePictureOffset,
                                         point.y() + kPanePictureOffset,
                                         picture_size_.width(),
                                         picture_size_.height()));
    }
    ContentsContainerView* over = nullptr;
    for (ContentsContainerView* pane :
         browser_view_->multi_contents_view()->contents_container_views()) {
      if (pane->GetVisible() && pane->contents_view() != contents_view_ &&
          pane->GetBoundsInScreen().Contains(point)) {
        over = pane;
      }
    }
    auto* contents = over ? over->contents_view()->web_contents() : nullptr;
    auto* tab =
        contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
    if (tab && (!tab->IsSplit() || tab->GetSplit() != dragged->GetSplit())) {
      tab = nullptr;
    }
    const auto handle = tab ? tab->GetHandle() : tabs::TabHandle::Null();
    if (handle != swap_with_) {
      swap_with_ = handle;
      swap_place_ = tab ? ShowPlace(over) : nullptr;
      if (drag_picture_)
        drag_picture_->StackAtTop();
    }
    return true;
  }

  void OnMouseReleased(const ui::MouseEvent& event) override {
    const bool was_dragging = dragging_;
    auto* dragged = drag_tab_.Get();
    auto* other = swap_with_.Get();
    CancelDrag();
    if (!was_dragging || !dragged || !other || !dragged->IsSplit() ||
        dragged->GetSplit() != other->GetSplit()) {
      return;
    }
    SwapSplitPanes(dragged, other);
  }

  void OnMouseCaptureLost() override { CancelDrag(); }

  bool CancelDrag() {
    const bool was_dragging = dragging_;
    drag_armed_ = false;
    dragging_ = false;
    drag_tab_ = tabs::TabHandle::Null();
    swap_with_ = tabs::TabHandle::Null();
    drag_weak_.InvalidateWeakPtrs();
    swap_place_.reset();
    drag_picture_view_ = nullptr;
    drag_picture_.reset();
    return was_dragging;
  }

  SplitPaneDragState DragState() const {
    SplitPaneDragState state;
    if (!dragging_)
      return state;
    state.active = true;
    if (auto* dragged = drag_tab_.Get())
      state.dragged_tab = OpenTabData::Id(dragged);
    if (auto* target = swap_with_.Get())
      state.target_tab = OpenTabData::Id(target);
    if (drag_picture_) {
      const gfx::Size sz = drag_picture_->GetWindowBoundsInScreen().size();
      state.picture_width = sz.width();
      state.picture_height = sz.height();
    }
    return state;
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    if (GetVisible())
      Refresh();
  }

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page&) override {
    ClosePortrait();
    Refresh();
  }
  void NavigationEntryCommitted(const content::LoadCommittedDetails&) override {
    Refresh();
  }
  void DidChangeThemeColor() override {
    if (GetVisible())
      Refresh();
  }
  void OnBackgroundColorChanged() override {
    if (GetVisible())
      Refresh();
  }

 private:
  void StartDrag(const ui::MouseEvent& event) {
    dragging_ = true;
    auto* host_widget = GetWidget();
    auto* contents = contents_view_->web_contents();
    if (!host_widget || host_widget->IsClosed() || !contents)
      return;
    gfx::Point point = event.location();
    ConvertPointToScreen(this, &point);
    auto picture = std::make_unique<views::Widget>();
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_POPUP);
    params.name = "PaneDragPicture";
    params.parent = host_widget->GetNativeView();
    params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
    params.activatable = views::Widget::InitParams::Activatable::kNo;
    params.shadow_type = views::Widget::InitParams::ShadowType::kDrop;
    params.accept_events = false;
    picture_size_ = kPanePictureBox;
    if (const gfx::Size pane = contents_view_->size(); !pane.IsEmpty()) {
      const float fit =
          std::min(kPanePictureBox.width() / static_cast<float>(pane.width()),
                   kPanePictureBox.height() / static_cast<float>(pane.height()));
      picture_size_ = gfx::ScaleToCeiledSize(pane, fit);
    }
    params.bounds = gfx::Rect(point + gfx::Vector2d(kPanePictureOffset,
                                                    kPanePictureOffset),
                              picture_size_);
    picture->Init(std::move(params));
    drag_picture_view_ = picture->SetContentsView(
        std::make_unique<PaneDragPicture>(
            FormatCompactHost(contents->GetVisibleURL())));
    picture->ShowInactive();
    picture->StackAtTop();
    drag_picture_ = std::move(picture);

    if (auto* rwhv = contents->GetRenderWidgetHostView()) {
      const float scale = display::Screen::Get()
                              ->GetDisplayNearestWindow(
                                  host_widget->GetNativeWindow())
                              .device_scale_factor();
      rwhv->CopyFromSurface(
          gfx::Rect(),
          gfx::ScaleToRoundedSize(picture_size_, scale),
          base::Seconds(2),
          base::BindOnce(&SplitPaneHeader::OnDragThumbnail,
                         drag_weak_.GetWeakPtr()));
    }
  }

  void OnDragThumbnail(const content::CopyFromSurfaceResult& result) {
    if (dragging_ && drag_picture_view_ && result.has_value() &&
        !result->bitmap.drawsNothing()) {
      drag_picture_view_->SetBitmap(result->bitmap);
    }
  }

  void FocusPaneTab() {
    auto* contents = contents_view_->web_contents();
    if (!contents)
      return;
    if (auto* tab = tabs::TabInterface::MaybeGetFromContents(contents)) {
      ActivateTab(tab);
    }
  }

  void SizeTools() {
    copy_->SetVisible(developer_ && width() >= 400);
    portrait_->SetVisible(developer_ && width() >= 480);
    screenshot_->SetVisible(developer_ && width() >= 480);
    console_->SetVisible(developer_ && width() >= 320);
    network_->SetVisible(developer_ && width() >= 400);
    inspector_->SetVisible(developer_ && width() >= 400);
    split_layout_->SetVisible(is_in_split_ && (developer_ || is_active_) &&
                              width() >= 320);
  }

  void OpenAddress() {
    FocusPaneTab();
    RunAction(browser_view_->browser(), "focusURLBar");
  }

  void Tool(IconKind kind) {
    FocusPaneTab();
    auto* page = web_contents();
    if (kind == IconKind::kLink)
      return CopyHostUrl();
    if (kind == IconKind::kScreenshot) {
      chrome::ScreenshotCapture(browser_view_->browser());
      return;
    }
    if (kind == IconKind::kPortrait) {
      auto* view = page->GetRenderWidgetHostView();
      if (!view)
        return ShowToast(browser_view_, "capture-error", "Capture unavailable",
                         "");
      view->CopyFromSurface(
          {}, {}, base::Seconds(2),
          base::BindOnce(&SplitPaneHeader::ShowPortrait, weak_.GetWeakPtr()));
      return;
    }
    const char* panel = kind == IconKind::kConsole   ? "console"
                        : kind == IconKind::kNetwork ? "network"
                                                     : "elements";
    DevToolsWindow::OpenDevToolsWindow(
        page, browser_view_->GetProfile(),
        DevToolsOpenedByAction::kPinnedToolbarButton,
        content::DevToolsManagerDelegate::DevToolsOptions(std::string(panel)));
  }

  void ClosePortrait() {
    weak_.InvalidateWeakPtrs();
    capture_widget_.reset();
    capture_dialog_.reset();
  }

  void ShowPortrait(const content::CopyFromSurfaceResult& result) {
    if (!result.has_value())
      return ShowToast(browser_view_, "capture-error", "Capture unavailable",
                       "");
    ClosePortrait();
    capture_dialog_ =
        std::make_unique<PortraitDialog>(portrait_, result->bitmap);
    capture_widget_ = views::BubbleDialogDelegate::CreateBubble(
        capture_dialog_.get(), base::BindOnce(
                                   [](base::WeakPtr<SplitPaneHeader> header,
                                      views::Widget::ClosedReason) {
                                     if (header)
                                       header->ClosePortrait();
                                   },
                                   weak_.GetWeakPtr()));
    capture_widget_->Show();
  }

  void GoBack() {
    FocusPaneTab();
    if (auto* contents = contents_view_->web_contents();
        contents && contents->GetController().CanGoBack()) {
      contents->GetController().GoBack();
    }
  }

  void GoForward() {
    FocusPaneTab();
    if (auto* contents = contents_view_->web_contents();
        contents && contents->GetController().CanGoForward()) {
      contents->GetController().GoForward();
    }
  }

  void Reload() {
    FocusPaneTab();
    if (auto* contents = contents_view_->web_contents()) {
      contents->GetController().Reload(content::ReloadType::NORMAL, true);
    }
  }

  void CopyHostUrl() {
    FocusPaneTab();
    if (auto* contents = contents_view_->web_contents()) {
      ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
      writer.WriteText(base::UTF8ToUTF16(contents->GetVisibleURL().spec()));
      ShowToast(browser_view_, "copy-url", "Current URL Copied!", "");
    }
  }

  void ObserveTranslate(content::WebContents* contents) {
    translate_observation_.Reset();
    if (!translate_ || !contents) {
      return;
    }
    if (auto* ctrl =
            translate::TranslateController::FromWebContents(contents)) {
      translate_observation_.Observe(ctrl);
    }
  }

  void OpenTranslate() {
    FocusPaneTab();
    auto* contents = contents_view_->web_contents();
    if (!contents) {
      return;
    }
    if (translate::IsBarOpenForContents(contents)) {
      if (auto* ctrl =
              translate::TranslateController::FromWebContents(contents)) {
        ctrl->Dismiss();
      }
      return;
    }
    translate::ShowBarForContents(contents, /*focus=*/false);
  }

  void OpenSiteMenu() {
    FocusPaneTab();
    if (auto* ctrl = site_control::SiteControlController::From(
            browser_view_->browser())) {
      if (ctrl->IsOpen()) {
        ctrl->Close();
      } else {
        ctrl->Open();
      }
    }
  }

  void ToggleLayout() {
    FocusPaneTab();
    auto* contents = contents_view_->web_contents();
    auto* tab =
        contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
    if (!tab || !tab->IsSplit())
      return;
    auto panes = SplitPanes(tab);
    const std::string next = SplitLayout(tab) == "hsep" ? "vsep" : "hsep";
    CreateSplit(std::move(panes), next);
  }

  void ClosePane() {
    auto* contents = contents_view_->web_contents();
    if (auto* tab = contents ? tabs::TabInterface::MaybeGetFromContents(contents)
                             : nullptr) {
      CloseTab(tab);
    }
  }

  void Refresh() {
    auto* contents = web_contents();
    auto* profile = browser_view_->GetProfile();
    auto* spaces = WindowSpaces::MaybeFrom(browser_view_->browser());
    developer_ = contents && !(spaces && spaces->little()) &&
                 site_control::DeveloperMode(profile, contents);
    if (!developer_)
      ClosePortrait();
    bool visible = contents && (is_in_split_ || developer_);
#if BUILDFLAG(IS_MAC)
    visible = visible && !contents->IsFullscreen();
#endif
    SetVisible(visible);
    if (!GetVisible())
      return;
    SetPreferredSize(
        gfx::Size(0, developer_ ? kDeveloperHeight : kSplitPaneHeaderHeight));
    if (developer_) {
      auto* prefs = profile->GetPrefs();
      if (!prefs->GetBoolean("open.developer_mode_unlocked"))
        prefs->SetBoolean("open.developer_mode_unlocked", true);
      address_->SetText(url_formatter::FormatUrl(contents->GetVisibleURL()));
      mark_->SetIconColor(0xffdedce8);
    }
    mark_->SetVisible(developer_);
    address_->SetVisible(developer_);
    center_->SetVisible(!developer_);
    back_->SetVisible(!developer_);
    forward_->SetVisible(!developer_);
    close_->SetVisible(is_in_split_);
    SizeTools();

    const bool dark_theme = IsDarkTheme(this);
    SkColor bg = ThemeColor(space_theme::kSail, dark_theme);
    if (auto theme = contents->GetThemeColor();
        theme && SkColorGetA(*theme) == 0xff) {
      bg = *theme;
    } else if (auto* rwhv = contents->GetRenderWidgetHostView()) {
      if (auto page_bg = rwhv->GetBackgroundColor();
          page_bg && SkColorGetA(*page_bg) == 0xff) {
        bg = *page_bg;
      }
    }

    if (developer_)
      bg = 0xff323040;
    const bool light_surface = RelativeLuminance(bg) > 0.179;
    const SkColor icon_fg =
        ThemeColor(space_theme::kInk, !light_surface, 0.8);
    // The page chooses `bg`, so the text gets the contrast that it needs.
    const SkColor text_fg =
        color_utils::BlendForMinContrast(
            color_utils::GetResultingPaintColor(QuietInkColor(!light_surface),
                                                bg),
            bg)
            .color;

    SetBackground(views::CreateSolidBackground(bg));
    host_label_->SetText(FormatCompactHost(contents->GetVisibleURL()));
    host_label_->SetEnabledColor(text_fg);

    for (IconButton* btn :
         {back_, forward_, reload_, copy_icon_, site_, split_layout_, close_}) {
      btn->SetIconColor(icon_fg);
    }

    back_->SetEnabled(contents->GetController().CanGoBack());
    forward_->SetEnabled(contents->GetController().CanGoForward());

    // Match Zen zen-browser-toolbar.css:68-73: hide reload, site-info, and
    // layout buttons on inactive panes while keeping back/forward/host/close.
    reload_->SetVisible(!developer_ && is_active_);
    site_->SetVisible(!developer_ && is_active_);
    if (translate_) {
      auto* ctrl = translate::TranslateController::FromWebContents(contents);
      const auto state =
          ctrl ? ctrl->state() : mojom::TranslateState::kNone;
      const bool show_translate =
          !developer_ && state != mojom::TranslateState::kNone;
      translate_->SetVisible(show_translate);
      if (show_translate) {
        const bool active = state == mojom::TranslateState::kTranslated ||
                            state == mojom::TranslateState::kTranslating;
        translate_->SetIconColor(
            active ? ThemeColor(space_theme::kSky, !light_surface) : icon_fg);
      }
    }

    InvalidateLayout();
    SchedulePaint();
  }

  raw_ptr<BrowserView> browser_view_;
  raw_ptr<ContentsWebView> contents_view_;
  bool developer_ = false;
  base::CallbackListSubscription attached_;
  base::CallbackListSubscription detached_;
  PrefChangeRegistrar prefs_;
  raw_ptr<views::View> center_ = nullptr;
  raw_ptr<DeveloperAddress> address_ = nullptr;
  raw_ptr<IconButton> mark_ = nullptr;
  raw_ptr<IconButton> copy_ = nullptr;
  raw_ptr<IconButton> portrait_ = nullptr;
  raw_ptr<IconButton> screenshot_ = nullptr;
  raw_ptr<IconButton> console_ = nullptr;
  raw_ptr<IconButton> network_ = nullptr;
  raw_ptr<IconButton> inspector_ = nullptr;
  bool is_in_split_ = false;
  bool is_active_ = false;
  bool drag_armed_ = false;
  bool dragging_ = false;
  gfx::Point pressed_;
  tabs::TabHandle drag_tab_ = tabs::TabHandle::Null();
  tabs::TabHandle swap_with_ = tabs::TabHandle::Null();
  std::unique_ptr<views::Widget> swap_place_;
  std::unique_ptr<views::Widget> drag_picture_;
  raw_ptr<PaneDragPicture> drag_picture_view_ = nullptr;
  gfx::Size picture_size_;
  raw_ptr<IconButton> back_ = nullptr;
  raw_ptr<IconButton> forward_ = nullptr;
  raw_ptr<IconButton> reload_ = nullptr;
  raw_ptr<IconButton> copy_icon_ = nullptr;
  raw_ptr<views::Label> host_label_ = nullptr;
  raw_ptr<IconButton> translate_ = nullptr;
  raw_ptr<IconButton> site_ = nullptr;
  raw_ptr<IconButton> split_layout_ = nullptr;
  raw_ptr<IconButton> close_ = nullptr;
  base::ScopedObservation<translate::TranslateController,
                          translate::TranslateController::Observer>
      translate_observation_{this};
  std::unique_ptr<PortraitDialog> capture_dialog_;
  std::unique_ptr<views::Widget> capture_widget_;
  base::WeakPtrFactory<SplitPaneHeader> drag_weak_{this};
  base::WeakPtrFactory<SplitPaneHeader> weak_{this};
};
BEGIN_METADATA(SplitPaneHeader)
END_METADATA

bool IsDarkTheme(const views::View* view) {
  const auto* widget = view ? view->GetWidget() : nullptr;
  return widget &&
         widget->GetColorMode() == ui::ColorProviderKey::ColorMode::kDark;
}

SkColor ThemeColor(const space_theme::Role& role, bool dark, double strength) {
  return SkColorSetA(dark ? role.dark : role.light,
                     base::ClampRound<U8CPU>(strength * 0xff));
}

SkColor WindowBgColor(bool dark) {
  return ThemeColor(space_theme::kGround, dark);
}

SkColor QuietInkColor(bool dark) {
  return ThemeColor(space_theme::kInk, dark, 0.7);
}

FrameFill GetFrameFill(BrowserWindowInterface* window, bool dark) {
  auto* spaces = WindowSpaces::MaybeFrom(window);
  const auto* active = spaces ? spaces->Find(spaces->active()) : nullptr;
  const uint32_t ground =
      dark ? space_theme::kGround.dark : space_theme::kGround.light;
  const FrameFill fallback{{ground, ground, ground},
                           space_theme::kDefaultTexture};
  if (!active)
    return fallback;
  const auto resolve = [dark, ground](const Space& space) -> FrameFill {
    const auto colors = SpaceColors(space);
    if (!colors)
      return {{ground, ground, ground}, space_theme::kDefaultTexture};
    return {dark ? colors->dark : colors->light, colors->texture};
  };
  const auto& blend = spaces->frame_blend;
  const auto* from = spaces->Find(blend.from);
  const auto* to = spaces->Find(blend.to);
  if (!from || !to)
    return resolve(*active);
  const FrameFill a = resolve(*from);
  const FrameFill b = resolve(*to);
  return {space_theme::Blend(a.stops, b.stops, blend.progress),
          std::lerp(a.texture, b.texture, blend.progress)};
}

SkColor FrameColor(BrowserWindowInterface* window, bool dark) {
  return SkColorSetA(GetFrameFill(window, dark).stops[0], 0xff);
}

namespace {

cc::PaintFlags MakeFrameFillFlags(const views::View* view,
                                  BrowserView* browser_view,
                                  const FrameFill& fill) {
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kFill_Style);
  if (fill.IsSolid() || browser_view->height() <= 0) {
    flags.setColor(SkColorSetA(fill.stops[0], 0xff));
    return flags;
  }
  gfx::Point origin;
  views::View::ConvertPointToTarget(view, browser_view, &origin);
  const float top = static_cast<float>(-origin.y());
  const float bottom = top + static_cast<float>(browser_view->height());
  const std::array<SkPoint, 2> pts = {
      SkPoint::Make(0.f, top),
      SkPoint::Make(0.f, bottom),
  };
  const std::array<SkColor4f, 3> colors = {
      SkColor4f::FromColor(SkColorSetA(fill.stops[0], 0xff)),
      SkColor4f::FromColor(SkColorSetA(fill.stops[1], 0xff)),
      SkColor4f::FromColor(SkColorSetA(fill.stops[2], 0xff)),
  };
  constexpr std::array<SkScalar, 3> pos = {0.f, 0.5f, 1.f};
  flags.setShader(cc::PaintShader::MakeLinearGradient(
      pts.data(), colors.data(), pos.data(), 3, SkTileMode::kClamp));
  return flags;
}

}  // namespace

void PaintFrameBackground(gfx::Canvas* canvas,
                          const views::View* view,
                          BrowserView* browser_view) {
  const FrameFill fill =
      GetFrameFill(browser_view->browser(), IsDarkTheme(view));
  if (fill.IsSolid() || browser_view->height() <= 0) {
    canvas->DrawColor(SkColorSetA(fill.stops[0], 0xff));
    return;
  }
  canvas->DrawRect(gfx::RectF(view->GetLocalBounds()),
                   MakeFrameFillFlags(view, browser_view, fill));
}

void PaintFrameBackground(gfx::Canvas* canvas,
                          const views::View* view,
                          BrowserView* browser_view,
                          const gfx::RectF& rect,
                          float radius) {
  const FrameFill fill =
      GetFrameFill(browser_view->browser(), IsDarkTheme(view));
  canvas->DrawRoundRect(rect, radius,
                        MakeFrameFillFlags(view, browser_view, fill));
}

base::CallbackListSubscription ObserveFrameColor(
    BrowserWindowInterface* window,
    base::RepeatingClosure changed) {
  auto* spaces = WindowSpaces::MaybeFrom(window);
  return spaces ? spaces->frame_blend.changed.Add(std::move(changed))
                : base::CallbackListSubscription();
}

SkColor UrlbarPillColor(BrowserWindowInterface* window,
                        bool dark,
                        bool hovered) {
  // --open-element-bg and --open-element-bg-hover on the window fill.
  const double strength =
      dark ? (hovered ? 0.16 : 0.12) : (hovered ? 0.1 : 0.07);
  return color_utils::GetResultingPaintColor(
      ThemeColor(space_theme::kInk, dark, strength), FrameColor(window, dark));
}

SkColor SplitActiveOutlineColor(bool dark) {
  return ThemeColor(space_theme::kSky, dark);
}

SkColor SpaceAccentColor(BrowserWindowInterface* window, bool dark) {
  const uint32_t fallback =
      dark ? space_theme::kSky.dark : space_theme::kSky.light;
  auto* profile = window ? window->GetProfile() : nullptr;
  if (!profile || profile->IsOffTheRecord())
    return SkColorSetA(fallback, SK_AlphaOPAQUE);
  auto* spaces = WindowSpaces::MaybeFrom(window);
  const auto* active = spaces ? spaces->Find(spaces->active()) : nullptr;
  if (!active)
    return SkColorSetA(fallback, SK_AlphaOPAQUE);
  const auto resolve = [dark, fallback](const Space& space) -> uint32_t {
    const auto colors = SpaceColors(space);
    if (!colors)
      return fallback;
    return dark ? colors->accent_dark : colors->accent_light;
  };
  const auto& blend = spaces->frame_blend;
  const auto* from = spaces->Find(blend.from);
  const auto* to = spaces->Find(blend.to);
  if (!from || !to)
    return SkColorSetA(resolve(*active), SK_AlphaOPAQUE);
  return SkColorSetA(
      space_theme::Blend(resolve(*from), resolve(*to), blend.progress),
      SK_AlphaOPAQUE);
}

std::unique_ptr<views::Background> CreateWindowFrameBackground(
    BrowserView* browser_view) {
  return std::make_unique<WindowFrameBackground>(browser_view);
}

std::unique_ptr<views::Background> CreateSidebarHeaderBackground(
    BrowserView* browser_view) {
  return std::make_unique<SidebarHeaderBackground>(browser_view);
}

std::unique_ptr<views::View> CreateSidebarCard(BrowserView* browser_view) {
  return std::make_unique<SidebarCard>(browser_view);
}

void SetSidebarCardVisible(views::View* region, bool visible) {
  region->GetViewByID(kSidebarCardId)->SetVisible(visible);
}

ui::ImageModel CreateDotsMenuIcon(SkColor color, int size) {
  return ui::ImageModel::FromImageSkia(gfx::ImageSkia(
      std::make_unique<GlyphImageSource>(IconKind::kDots, color, size),
      gfx::Size(size, size)));
}

class TopRowControls : public views::View {
  METADATA_HEADER(TopRowControls, views::View)
 public:
  explicit TopRowControls(BrowserWindowInterface* browser) : browser_(browser) {
    sidebar_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(
            [](BrowserWindowInterface* b) {
              RunAction(b, "compact-mode-toggle");
            },
            browser),
        IconKind::kSidebar, u"Toggle Compact Mode", 28, 16));
    back_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(
            [](BrowserWindowInterface* b) {
              chrome::ExecuteCommand(b, IDC_BACK);
            },
            browser),
        IconKind::kBack, u"Back", 28, 16));
    forward_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(
            [](BrowserWindowInterface* b) {
              chrome::ExecuteCommand(b, IDC_FORWARD);
            },
            browser),
        IconKind::kForward, u"Forward", 28, 16));
    reload_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(
            [](BrowserWindowInterface* b) {
              chrome::ExecuteCommand(b, IDC_RELOAD);
            },
            browser),
        IconKind::kReload, u"Reload", 28, 16));
    sidebar_->SetID(kToggleButtonId);
    back_->SetID(kBackButtonId);
    forward_->SetID(kForwardButtonId);
    reload_->SetID(kReloadButtonId);
  }

  void Update(bool in_split) {
    in_split_ = in_split;
#if !BUILDFLAG(IS_MAC)
    back_->SetVisible(!in_split);
    forward_->SetVisible(!in_split);
#endif
    reload_->SetVisible(!in_split);
    if (!in_split && browser_) {
      auto* contents = browser_->GetTabStripModel()->GetActiveWebContents();
#if BUILDFLAG(IS_MAC)
      // Use Chromium's command predicates, including Back to opener.
      back_->SetEnabled(contents && chrome::ShouldEnableBackButton(browser_));
      forward_->SetEnabled(contents &&
                           chrome::ShouldEnableForwardButton(browser_));
#else
      back_->SetEnabled(contents && contents->GetController().CanGoBack());
      forward_->SetEnabled(contents &&
                           contents->GetController().CanGoForward());
#endif
      reload_->SetEnabled(contents && !LacksPageFor(browser_, IDC_RELOAD));
    }
    DeprecatedLayoutImmediately();
    SchedulePaint();
  }

  void Layout(PassKey) override {
    constexpr int btn = 28;
    const int y = std::max(0, (height() - btn) / 2);
#if BUILDFLAG(IS_MAC)
    const bool hide = width() < 4 * btn && !back_->GetEnabled() &&
                      !forward_->GetEnabled();
    const bool show = !in_split_ && !hide;
    const bool fade = show && !back_->GetVisible() && IsDrawn() &&
                      !gfx::Animation::PrefersReducedMotion() &&
                      gfx::Animation::ShouldRenderRichAnimation();
    for (IconButton* arrow : {back_.get(), forward_.get()}) {
      arrow->SetVisible(show);
      if (fade) {
        arrow->SetPaintToLayer();
        arrow->layer()->SetFillsBoundsOpaquely(false);
        arrow->layer()->SetOpacity(0.f);
        views::AnimationBuilder()
            .Once()
            .SetDuration(base::Milliseconds(100))
            .SetOpacity(arrow->layer(), 1.f, gfx::Tween::EASE_OUT);
      }
    }
    // Give up the gaps before shrinking the four targets. Their slots depend
    // only on width, so neither outer button moves when history changes.
    if (!in_split_ && width() < btn + 88) {
      const int cell = width() / 4;
      sidebar_->SetBounds(0, y, cell, btn);
      back_->SetBounds(cell, y, cell, btn);
      forward_->SetBounds(width() - 2 * cell, y, cell, btn);
      reload_->SetBounds(width() - cell, y, cell, btn);
      return;
    }
#endif
    sidebar_->SetBounds(0, y, btn, btn);
    back_->SetBounds(std::max(btn, width() - 88), y, btn, btn);
    forward_->SetBounds(std::max(btn, width() - 58), y, btn, btn);
    reload_->SetBounds(std::max(btn, width() - 28), y, btn, btn);
  }

 private:
  raw_ptr<BrowserWindowInterface> browser_;
  bool in_split_ = false;
  raw_ptr<IconButton> sidebar_ = nullptr;
  raw_ptr<IconButton> back_ = nullptr;
  raw_ptr<IconButton> forward_ = nullptr;
  raw_ptr<IconButton> reload_ = nullptr;
};
BEGIN_METADATA(TopRowControls)
END_METADATA

std::unique_ptr<views::View> CreateSidebarToggleButton(
    BrowserWindowInterface* browser) {
  return std::make_unique<TopRowControls>(browser);
}

void UpdateTopRowControls(views::View* controls, bool in_split) {
  if (controls) {
    static_cast<TopRowControls*>(controls)->Update(in_split);
  }
}

std::unique_ptr<views::View> CreateUrlbarTrailingControls(
    BrowserWindowInterface* browser) {
  return std::make_unique<UrlbarTrailingControls>(browser);
}

void UpdateUrlbarTrailingControls(views::View* controls,
                                  bool hovered,
                                  bool floating_open,
                                  bool invalidate) {
  if (!controls)
    return;
  static_cast<UrlbarTrailingControls*>(controls)->SetState(
      hovered, floating_open, invalidate);
}

std::unique_ptr<views::View> CreateSplitPaneHeader(
    BrowserView* browser_view,
    ContentsWebView* contents_view) {
  return std::make_unique<SplitPaneHeader>(browser_view, contents_view);
}

void UpdateSplitPaneHeader(views::View* header,
                           content::WebContents* contents,
                           bool is_in_split,
                           bool is_active) {
  if (header) {
    static_cast<SplitPaneHeader*>(header)->Update(contents, is_in_split,
                                                  is_active);
  }
}

void SetSplitPaneHeaderTopCorners(views::View* header,
                                  const gfx::RoundedCornersF& radii) {
  if (header) {
    static_cast<SplitPaneHeader*>(header)->SetTopRoundedCorners(radii);
  }
}

bool CancelSplitPaneDrag(BrowserView* browser_view) {
  if (!browser_view || !browser_view->multi_contents_view())
    return false;
  bool canceled = false;
  for (ContentsContainerView* pane :
       browser_view->multi_contents_view()->contents_container_views()) {
    if (auto* header = pane->split_pane_header()) {
      canceled |= static_cast<SplitPaneHeader*>(header)->CancelDrag();
    }
  }
  if (canceled) {
    if (auto* widget = browser_view->GetWidget())
      widget->ReleaseCapture();
  }
  return canceled;
}

SplitPaneDragState GetSplitPaneDragState(BrowserView* browser_view) {
  if (!browser_view || !browser_view->multi_contents_view())
    return {};
  for (ContentsContainerView* pane :
       browser_view->multi_contents_view()->contents_container_views()) {
    if (auto* header = pane->split_pane_header()) {
      auto state = static_cast<SplitPaneHeader*>(header)->DragState();
      if (state.active)
        return state;
    }
  }
  return {};
}

}  // namespace open_desktop
