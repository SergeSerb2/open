#include "open/chrome_views.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/overlays.h"
#include "open/site_control.h"
#include "open/surfaces.h"
#include "open/tab_actions.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/image/canvas_image_source.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/shadow_value.h"
#include "ui/gfx/skia_paint_util.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "url/gurl.h"

namespace open_desktop {
namespace {

enum class IconKind {
  kDots,
  kSidebar,
  kBack,
  kForward,
  kReload,
  kLink,
  kSliders,
  kSplitLayout,
  kClose,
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

  void PaintButtonContents(gfx::Canvas* canvas) override {
    const bool dark = IsDarkTheme(GetNativeTheme());
    const SkColor fg = custom_color_.value_or(
        dark ? SkColorSetARGB(0xb8, 0xff, 0xff, 0xff)
             : SkColorSetARGB(0xb8, 0x00, 0x00, 0x00));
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
  canvas->DrawRoundRect(gfx::RectF(bounds), radius, flags);
}

class SidebarHeaderBackground : public views::Background {
 public:
  void Paint(gfx::Canvas* canvas, views::View* view) const override {
    canvas->DrawColor(WindowBgColor(IsDarkTheme(view->GetNativeTheme())));
  }
};

class WindowFrameBackground : public views::Background {
 public:
  explicit WindowFrameBackground(BrowserView* browser_view)
      : browser_view_(browser_view) {}

  void Paint(gfx::Canvas* canvas, views::View* view) const override {
    const bool dark = IsDarkTheme(view->GetNativeTheme());
    canvas->DrawColor(WindowBgColor(dark));

    auto* multi = browser_view_->multi_contents_view();
    if (!multi || !multi->GetVisible() || browser_view_->IsFullscreen())
      return;

    const SkColor shadow = SkColorSetARGB(0x3d, 0x00, 0x00, 0x00);
    if (auto* glance = multi->GetViewByID(kGlanceFrameId);
        glance && glance->GetVisible()) {
      // GlanceShadow paints the preview card's shadow above the translucent
      // parent backdrop; skip the full-card shadow fill that would darken it.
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

    PaintSoftCardShadow(canvas, multi->bounds(), kContentCardRadius, shadow,
                        3.f, 8.f);
  }

 private:
  raw_ptr<BrowserView> browser_view_;
};

class UrlbarTrailingControls : public views::View {
  METADATA_HEADER(UrlbarTrailingControls, views::View)
 public:
  explicit UrlbarTrailingControls(BrowserWindowInterface* browser)
      : browser_(browser) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 2));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);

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

  void SetShown(bool show, bool invalidate) {
    if (GetVisible() != show) {
      SetVisible(show);
      if (invalidate && parent())
        parent()->InvalidateLayout();
    }
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    const bool dark = IsDarkTheme(GetNativeTheme());
    const SkColor color = dark ? SkColorSetARGB(0xcc, 0xe3, 0xe6, 0xe9)
                               : SkColorSetARGB(0xcc, 0x12, 0x16, 0x1c);
    copy_button_->SetIconColor(color);
    site_button_->SetIconColor(color);
  }

 private:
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
  raw_ptr<IconButton> copy_button_ = nullptr;
  raw_ptr<IconButton> site_button_ = nullptr;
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

class SplitPaneHeader : public views::View, public content::WebContentsObserver {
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

    // Centered host box with link icon + compact host text.
    auto* center = AddChildView(std::make_unique<views::View>());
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

    site_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::OpenSiteMenu,
                            base::Unretained(this)),
        IconKind::kSliders, u"Site settings", 26, 15));
    split_layout_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::ToggleLayout,
                            base::Unretained(this)),
        IconKind::kSplitLayout, u"Split layout", 26, 15));
    close_ = AddChildView(std::make_unique<IconButton>(
        base::BindRepeating(&SplitPaneHeader::ClosePane,
                            base::Unretained(this)),
        IconKind::kClose, u"Close pane", 26, 15));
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
    is_in_split_ = is_in_split;
    is_active_ = is_active;
    if (web_contents() != contents) {
      Observe(contents);
    }
    SetVisible(is_in_split && contents != nullptr);
    if (!GetVisible())
      return;
    Refresh();
  }

  bool OnMousePressed(const ui::MouseEvent& event) override {
    FocusPaneTab();
    return true;
  }

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    if (GetVisible())
      Refresh();
  }

  // content::WebContentsObserver:
  void DidFinishNavigation(content::NavigationHandle*) override {
    if (GetVisible())
      Refresh();
  }
  void NavigationEntryCommitted(const content::LoadCommittedDetails&) override {
    if (GetVisible())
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
  void FocusPaneTab() {
    auto* contents = contents_view_->web_contents();
    if (!contents)
      return;
    if (auto* tab = tabs::TabInterface::MaybeGetFromContents(contents)) {
      ActivateTab(tab);
    }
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
    auto* contents = contents_view_->web_contents();
    if (!contents)
      return;

    const bool dark_theme = IsDarkTheme(GetNativeTheme());
    SkColor bg = dark_theme ? SkColorSetRGB(0x20, 0x20, 0x20)
                            : SkColorSetRGB(0xff, 0xff, 0xff);
    if (auto theme = contents->GetThemeColor();
        theme && SkColorGetA(*theme) == 0xff) {
      bg = *theme;
    } else if (auto* rwhv = contents->GetRenderWidgetHostView()) {
      if (auto page_bg = rwhv->GetBackgroundColor();
          page_bg && SkColorGetA(*page_bg) == 0xff) {
        bg = *page_bg;
      }
    }

    const bool light_surface = RelativeLuminance(bg) > 0.179;
    const SkColor fg = light_surface ? SkColorSetRGB(0x15, 0x14, 0x1a)
                                     : SkColorSetRGB(0xf7, 0xf6, 0xfb);
    const SkColor icon_fg = SkColorSetA(fg, 0xcc);
    const SkColor text_fg = SkColorSetA(fg, 0xb3);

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
    reload_->SetVisible(is_active_);
    site_->SetVisible(is_active_);
    split_layout_->SetVisible(is_active_);

    InvalidateLayout();
    SchedulePaint();
  }

  raw_ptr<BrowserView> browser_view_;
  raw_ptr<ContentsWebView> contents_view_;
  bool is_in_split_ = false;
  bool is_active_ = false;
  raw_ptr<IconButton> back_ = nullptr;
  raw_ptr<IconButton> forward_ = nullptr;
  raw_ptr<IconButton> reload_ = nullptr;
  raw_ptr<IconButton> copy_icon_ = nullptr;
  raw_ptr<views::Label> host_label_ = nullptr;
  raw_ptr<IconButton> site_ = nullptr;
  raw_ptr<IconButton> split_layout_ = nullptr;
  raw_ptr<IconButton> close_ = nullptr;
};
BEGIN_METADATA(SplitPaneHeader)
END_METADATA

bool IsDarkTheme(const ui::NativeTheme* theme) {
  return theme &&
         theme->preferred_color_scheme() == ui::NativeTheme::PreferredColorScheme::kDark;
}

SkColor WindowBgColor(bool dark) {
  return dark ? SkColorSetRGB(0x13, 0x13, 0x13)
              : SkColorSetRGB(0xe9, 0xe9, 0xe9);
}

SkColor UrlbarPillColor(bool dark, bool hovered) {
  if (dark) {
    return hovered ? SkColorSetRGB(0x36, 0x37, 0x37)
                   : SkColorSetRGB(0x2e, 0x2f, 0x2f);
  }
  return hovered ? SkColorSetRGB(0xd1, 0xd2, 0xd2)
                 : SkColorSetRGB(0xd9, 0xda, 0xda);
}

SkColor SplitActiveOutlineColor(bool dark) {
  return dark ? SkColorSetRGB(0x0b, 0x1a, 0x2d)
              : SkColorSetRGB(0x00, 0x4a, 0xa9);
}

std::unique_ptr<views::Background> CreateWindowFrameBackground(
    BrowserView* browser_view) {
  return std::make_unique<WindowFrameBackground>(browser_view);
}

std::unique_ptr<views::Background> CreateSidebarHeaderBackground() {
  return std::make_unique<SidebarHeaderBackground>();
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
  }

  void Update(bool in_split) {
    in_split_ = in_split;
    back_->SetVisible(!in_split);
    forward_->SetVisible(!in_split);
    reload_->SetVisible(!in_split);
    if (!in_split && browser_) {
      auto* contents = browser_->GetTabStripModel()->GetActiveWebContents();
      back_->SetEnabled(contents && contents->GetController().CanGoBack());
      forward_->SetEnabled(contents &&
                           contents->GetController().CanGoForward());
      reload_->SetEnabled(contents != nullptr);
    }
    DeprecatedLayoutImmediately();
    SchedulePaint();
  }

  void Layout(PassKey) override {
    constexpr int btn = 28;
    const int y = std::max(0, (height() - btn) / 2);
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
  static_cast<UrlbarTrailingControls*>(controls)->SetShown(
      hovered && !floating_open, invalidate);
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

}  // namespace open_desktop
