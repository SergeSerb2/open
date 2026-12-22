#include "open/start_page.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/process/kill.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_recorder.h"
#include "cc/paint/paint_shader.h"
#include "cc/paint/path_effect.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_url_handler.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/url_constants.h"
#include "open/basics.h"
#include "open/chrome_views.h"
#include "open/overlays.h"
#include "open/shortcuts.h"
#include "open/space_theme.h"
#include "open/tab_data.h"
#include "third_party/skia/include/core/SkMatrix.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace open_desktop {
namespace {

constexpr int kStartPageId = 819560;
constexpr char kShownBy[] = "open.start-page";
constexpr char16_t kLineText[] = u"Type to go anywhere";

// The floating address bar opens with its field where the line is. See
// overlays/urlbar/urlbar.css. The crash notice of webui/sidebar/page.css stands
// under the same line.
constexpr int kBarHeight = 432;
constexpr int kBarTop = 40;
constexpr int kFieldCenter = 21 + 12;

constexpr int kLineSize = 17;
constexpr int kSmallSize = 13;
constexpr int kNoteWidth = 280;
constexpr int kNoteGap = 14;
constexpr int kMargin = 24;

// A balloon that stands to the left of the page, seen from its side: all seams
// bend the same way and no two of them close.
constexpr std::array<float, 4> kSeams = {-300, 185, 485, 600};
// The cloth from these seams to the right catches a little more light.
constexpr std::array<float, 2> kLighter = {185, 485};
constexpr float kBalloon = 900;
constexpr float kFullSize = 1050;
constexpr int kSeamSteps = 40;

struct Shown : base::SupportsUserData::Data {
  base::WeakPtr<views::View> page;
};

views::View* ShownBy(content::WebContents* contents) {
  auto* shown = contents ? static_cast<Shown*>(contents->GetUserData(kShownBy))
                         : nullptr;
  return shown ? shown->page.get() : nullptr;
}

// Reassigning split panes can leave focus on a pane that now holds an
// inactive tab. Transferring it would activate that tab from OnFocus while
// the strip is still changing. A click can still select either pane.
bool CanTransferFocus(content::WebContents* contents) {
  auto* tab = contents ? tabs::TabInterface::MaybeGetFromContents(contents)
                       : nullptr;
  return tab && tab->IsActivated();
}

bool IsNewTab(const GURL& url) {
  return url.SchemeIs(content::kChromeUIScheme) &&
         (url.host() == chrome::kChromeUINewTabHost ||
          url.host() == chrome::kChromeUINewTabPageHost ||
          url.host() == chrome::kChromeUINewTabPageThirdPartyHost);
}

// A policy can set about:blank too. That page is not ours.
bool PolicySetsNewTab(content::BrowserContext* context) {
  return !context->IsOffTheRecord() &&
         !Profile::FromBrowserContext(context)
              ->GetPrefs()
              ->GetString(prefs::kNewTabPageLocationOverride)
              .empty();
}

// The entry of a tab that has our new tab page and no other page yet. The tab
// keeps it until the next page commits.
content::NavigationEntry* NewTabEntry(content::WebContents* contents) {
  auto& controller = contents->GetController();
  auto* entry = controller.GetLastCommittedEntry();
  if (!entry || entry->IsInitialEntry())
    entry = controller.GetPendingEntry();
  return entry && entry->GetURL().IsAboutBlank() &&
                 IsNewTab(entry->GetVirtualURL()) &&
                 !PolicySetsNewTab(contents->GetBrowserContext())
             ? entry
             : nullptr;
}

bool ShowsCloth(BrowserWindowInterface* window,
                content::WebContents* contents) {
  if (!contents)
    return false;
  if (!OpenTabData::IsLockTab(contents))
    return NewTabEntry(contents) != nullptr;
  // The same blank conceals a locked Space and stands under a preview.
  const auto* spaces = WindowSpaces::MaybeFrom(window);
  return spaces && (spaces->empty_selection() || spaces->crash_hold()) &&
         spaces->placeholder_tab().empty() &&
         !spaces->Locked(spaces->active());
}

std::vector<std::u16string> LineKeys(BrowserWindowInterface* window) {
  std::vector<std::u16string> keys;
  const auto binding = FindEffectiveShortcut(window->GetProfile(),
                                             MoveShortcut(window, kMoveBar));
  if (!binding)
    return keys;
  for (const auto& key : base::SplitString(binding->Chord(/*display=*/true),
                                           "+", base::TRIM_WHITESPACE,
                                           base::SPLIT_WANT_NONEMPTY)) {
#if BUILDFLAG(IS_MAC)
    constexpr auto kSigns =
        std::to_array<std::pair<std::string_view, const char16_t*>>(
            {{"Ctrl", u"⌃"}, {"Option", u"⌥"}, {"Shift", u"⇧"}, {"Cmd", u"⌘"}});
    const auto sign = std::ranges::find(
        kSigns, key, &std::pair<std::string_view, const char16_t*>::first);
    if (sign != kSigns.end()) {
      keys.emplace_back(sign->second);
      continue;
    }
#endif
    keys.push_back(base::UTF8ToUTF16(key));
  }
  return keys;
}

std::unique_ptr<views::Label> NewLabel(std::u16string text,
                                       int size,
                                       gfx::Font::Weight weight) {
  auto label = std::make_unique<views::Label>(std::move(text));
  const gfx::FontList base;
  label->SetFontList(
      base.Derive(size - base.GetFontSize(), gfx::Font::NORMAL, weight));
  label->SetAutoColorReadabilityEnabled(false);
  label->SetSubpixelRenderingEnabled(false);
  label->SetCanProcessEventsWithinSubtree(false);
  return label;
}

class KeyCap : public views::View {
  METADATA_HEADER(KeyCap, views::View)
 public:
  explicit KeyCap(std::u16string key) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets::VH(0, 5)));
    layout->set_minimum_cross_axis_size(kSize);
    layout->set_main_axis_alignment(
        views::BoxLayout::MainAxisAlignment::kCenter);
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    label_ = AddChildView(
        NewLabel(std::move(key), kSmallSize, gfx::Font::Weight::SEMIBOLD));
    SetCanProcessEventsWithinSubtree(false);
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(
        std::max(kSize, label_->GetPreferredSize().width() + 2 * 5), kSize);
  }
  void OnPaint(gfx::Canvas* canvas) override {
    const bool dark = IsDarkTheme(this);
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(ThemeColor(space_theme::kInk, dark, dark ? 0.12 : 0.07));
    canvas->DrawRoundRect(gfx::RectF(GetLocalBounds()), 6.f, flags);
  }
  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    label_->SetEnabledColor(QuietInkColor(IsDarkTheme(this)));
  }

 private:
  static constexpr int kSize = 22;
  raw_ptr<views::Label> label_;
};
BEGIN_METADATA(KeyCap)
END_METADATA

// The line. It opens the address bar like the first letter does.
class Line : public views::Button {
  METADATA_HEADER(Line, views::Button)
 public:
  explicit Line(PressedCallback callback)
      : views::Button(std::move(callback)) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets::VH(8, kSide),
        kGap));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    text_ = AddChildView(
        NewLabel(kLineText, kLineSize, gfx::Font::Weight::MEDIUM));
    text_->SetElideBehavior(gfx::ELIDE_TAIL);
    layout->SetFlexForView(text_, 1);
    keys_ = AddChildView(std::make_unique<views::View>());
    keys_->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 4));
    keys_->SetCanProcessEventsWithinSubtree(false);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(),
                                                  kRadius);
    GetViewAccessibility().SetName(kLineText);
  }

  void SetKeys(const std::vector<std::u16string>& keys) {
    if (keys == shown_keys_)
      return;
    shown_keys_ = keys;
    keys_->RemoveAllChildViews();
    for (const auto& key : keys)
      keys_->AddChildView(std::make_unique<KeyCap>(key));
    if (keys.empty())
      GetViewAccessibility().RemoveKeyShortcuts();
    else
      GetViewAccessibility().SetKeyShortcuts(
          base::UTF16ToUTF8(base::JoinString(keys, u"+")));
    PreferredSizeChanged();
  }
  const std::vector<std::u16string>& keys() const { return shown_keys_; }

  // Drops the keys before it cuts the text.
  gfx::Size FitInto(int available) {
    const int keys = keys_->GetPreferredSize().width();
    const int text = text_->GetPreferredSize().width() + 2 * kSide;
    const bool show_keys = keys && text + kGap + keys <= available;
    keys_->SetVisible(show_keys);
    return gfx::Size(std::min(available, text + (show_keys ? kGap + keys : 0)),
                     kLineHeight);
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    if (GetState() != STATE_HOVERED && GetState() != STATE_PRESSED)
      return;
    const bool dark = IsDarkTheme(this);
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(ThemeColor(space_theme::kInk, dark, dark ? 0.12 : 0.07));
    canvas->DrawRoundRect(gfx::RectF(GetLocalBounds()), kRadius, flags);
  }
  void OnThemeChanged() override {
    views::Button::OnThemeChanged();
    text_->SetEnabledColor(QuietInkColor(IsDarkTheme(this)));
  }

  static constexpr int kLineHeight = 40;

 private:
  static constexpr int kSide = 14;
  static constexpr int kGap = 14;
  static constexpr int kRadius = 12;
  raw_ptr<views::Label> text_;
  raw_ptr<views::View> keys_;
  std::vector<std::u16string> shown_keys_;
};
BEGIN_METADATA(Line)
END_METADATA

class StartPage : public views::View, public content::WebContentsObserver {
  METADATA_HEADER(StartPage, views::View)
 public:
  explicit StartPage(BrowserView* browser_view) : browser_view_(browser_view) {
    SetID(kStartPageId);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetPaintToLayer();
    SetVisible(false);
    // The page has the keyboard, so that the first letter can open the bar.
    SetFocusBehavior(FocusBehavior::ALWAYS);
    GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
    GetViewAccessibility().SetName(u"Start page");
    GetViewAccessibility().SetDescription(std::u16string(kLineText));
    line_ = AddChildView(std::make_unique<Line>(base::BindRepeating(
        &StartPage::OpenBar, base::Unretained(this))));
    line_->SetID(kStartLineId);
    messages_ = AddChildView(std::make_unique<views::View>());
    messages_
        ->SetLayoutManager(std::make_unique<views::BoxLayout>(
            views::BoxLayout::Orientation::kVertical, gfx::Insets(), kNoteGap))
        ->set_cross_axis_alignment(
            views::BoxLayout::CrossAxisAlignment::kCenter);
    auto* profile = window()->GetProfile();
    if (profile->IsIncognitoProfile()) {
      private_note_ = messages_->AddChildView(
          NewLabel(u"History and cookies from Private windows are gone once "
                   u"you close them all.",
                   kSmallSize, gfx::Font::Weight::NORMAL));
      // Views hides unfocusable labels under a focusable ancestor.
      private_note_->SetFocusBehavior(FocusBehavior::ACCESSIBLE_ONLY);
      private_note_->SetMultiLine(true);
      private_note_->SetMaximumWidth(kNoteWidth);
      private_note_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    }
    prefs_.Init(profile->GetPrefs());
    prefs_.Add(kShortcutOverridesPref,
               base::BindRepeating(&StartPage::UpdateKeys,
                                   base::Unretained(this)));
  }

  void SetContents(content::WebContents* contents) {
    // Another pane can have taken the contents already.
    if (ShownBy(web_contents()) == this)
      web_contents()->RemoveUserData(kShownBy);
    Observe(contents);
    if (contents) {
      auto shown = std::make_unique<Shown>();
      shown->page = weak_.GetWeakPtr();
      contents->SetUserData(kShownBy, std::move(shown));
    }
    // The window has its Spaces before its first tab.
    if (auto* spaces = WindowSpaces::MaybeFrom(window()); spaces && !spaces_) {
      spaces_ = spaces->Observe(
          base::BindRepeating(&StartPage::Update, base::Unretained(this)));
      color_ = ObserveFrameColor(
          window(), base::BindRepeating(&views::View::SchedulePaint,
                                        base::Unretained(this)));
    }
    Update();
  }

  bool has_line() const { return GetVisible() && line_->GetVisible(); }
  views::View* messages() { return messages_; }

  base::DictValue State() const {
    base::ListValue keys;
    for (const auto& key : line_->keys())
      keys.Append(base::UTF16ToUTF8(key));
    const auto* focus = GetFocusManager();
    const gfx::Rect line = line_->GetBoundsInScreen();
    const gfx::Point origin = browser_view_->GetBoundsInScreen().origin();
    return base::DictValue()
        .Set("shown", GetVisible())
        .Set("line", has_line())
        .Set("fills_window", GetFrameMode(browser_view_).start_page)
        .Set("focused", focus && Contains(focus->GetFocusedView()))
        .Set("keys", std::move(keys))
        .Set("private_note", GetVisible() && private_note_ != nullptr)
        .Set("blank", std::ranges::any_of(
                          *window()->GetTabStripModel(),
                          [](tabs::TabInterface* tab) {
                            return OpenTabData::IsLockTab(tab->GetContents());
                          }))
        .Set("line_center",
             base::DictValue()
                 .Set("x", line.CenterPoint().x() - origin.x())
                 .Set("y", line.CenterPoint().y() - origin.y()));
  }

  // views::View:
  void Layout(PassKey) override {
    if (size().IsEmpty())
      return;
    const int available = std::max(0, width() - 2 * kMargin);
    const gfx::Size line = line_->FitInto(available);
    const int note_width = std::min(kNoteWidth, available);
    const int notes = messages_->GetHeightForWidth(note_width);
    // Where the field of the address bar opens. A pane that does not reach
    // there uses its own middle.
    gfx::Point origin;
    views::View::ConvertPointToTarget(this, browser_view_, &origin);
    const int window_height = browser_view_->height();
    int center = std::max(kBarTop, (window_height - kBarHeight) / 2) +
                 kFieldCenter - origin.y();
    if (center < line.height() / 2 ||
        center + line.height() / 2 + notes > height()) {
      center = height() / 2;
    }
    line_->SetBounds((width() - line.width()) / 2, center - line.height() / 2,
                     line.width(), line.height());
    messages_->SetBounds((width() - note_width) / 2,
                         line_->bounds().bottom() + kNoteGap / 2, note_width,
                         notes);
    LayoutSuperclass<views::View>(this);
  }
  void OnPaint(gfx::Canvas* canvas) override;
  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    if (private_note_) {
      private_note_->SetEnabledColor(QuietInkColor(IsDarkTheme(this)));
    }
  }
  bool OnMousePressed(const ui::MouseEvent& event) override {
    if (event.IsOnlyLeftMouseButton()) {
      RequestFocus();
      SelectPane();
    }
    return true;
  }
  void OnFocus() override {
    views::View::OnFocus();
    // On a Mac the focus can come back here for a moment while another tab gets
    // selected. The strip allows no second selection then.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&StartPage::SelectPane, weak_.GetWeakPtr()));
  }

  // content::WebContentsObserver. The WebView around this view observes the
  // contents first and may take its focus and its native view back.
  void DidStartNavigation(content::NavigationHandle*) override { Update(); }
  void DidFinishNavigation(content::NavigationHandle*) override { Update(); }
  void TitleWasSetForMainFrame(content::RenderFrameHost* frame) override {
    // The blank document can send an empty title after navigation finishes.
    if (frame == web_contents()->GetPrimaryMainFrame() && has_line())
      Update();
  }
  void RenderFrameCreated(content::RenderFrameHost*) override { Update(); }
  void RenderFrameHostChanged(content::RenderFrameHost*,
                              content::RenderFrameHost*) override {
    Update();
  }
  void RenderFrameDeleted(content::RenderFrameHost*) override {
    // A closing tab has no features left.
    if (!web_contents()->IsBeingDestroyed())
      Update();
  }
  void PrimaryMainFrameRenderProcessGone(base::TerminationStatus) override {
    Update();
  }

 private:
  BrowserWindowInterface* window() const { return browser_view_->browser(); }
  views::WebView* pane() { return static_cast<views::WebView*>(parent()); }

  // Web pages do this when they get the focus.
  void SelectPane() {
    auto* tab = HasFocus() && web_contents()
                    ? tabs::TabInterface::MaybeGetFromContents(web_contents())
                    : nullptr;
    if (tab && !tab->IsActivated())
      window()->GetTabStripModel()->ActivateTab(tab->GetHandle());
  }

  void OpenBar() {
    RequestFocus();
    SelectPane();
    OpenBarFromStart(window());
  }

  void UpdateKeys() { line_->SetKeys(LineKeys(window())); }

  void Update() {
    const bool shown = ShowsCloth(window(), web_contents());
    if (shown) {
      UpdateKeys();
      line_->SetVisible(ShowsStartPage(window(), web_contents()));
      messages_->SetVisible(line_->GetVisible());
      if (auto* entry = OpenTabData::IsLockTab(web_contents())
                            ? nullptr
                            : NewTabEntry(web_contents());
          entry && entry->GetTitle().empty()) {
        // Without a title it would be the address.
        web_contents()->UpdateTitleForEntry(
            entry, l10n_util::GetStringUTF16(IDS_NEW_TAB_TITLE));
      }
    }
    if (shown != GetVisible()) {
      const auto* focus = GetFocusManager();
      const auto* focused = focus ? focus->GetFocusedView() : nullptr;
      if (shown) {
        SetVisible(true);
        if (focused && focused == pane() && CanTransferFocus(web_contents()))
          RequestFocus();
      } else {
        pane()->SetFocusBehavior(web_contents() ? FocusBehavior::ALWAYS
                                                : FocusBehavior::NEVER);
        pane()->holder()->SetVisible(true);
        if (Contains(focused) && CanTransferFocus(web_contents()))
          pane()->RequestFocus();
        SetVisible(false);
      }
      // The pane has another accessible object now.
      pane()->NotifyAccessibilityEventDeprecated(
          ax::mojom::Event::kChildrenChanged, true);
      // The page has a gap and a shadow around it, and this has none.
      browser_view_->InvalidateLayout();
      browser_view_->SchedulePaint();
    }
    if (shown) {
      pane()->SetFocusBehavior(FocusBehavior::NEVER);
      pane()->holder()->SetVisible(false);
    }
  }

  raw_ptr<BrowserView> browser_view_;
  raw_ptr<Line> line_;
  raw_ptr<views::View> messages_;
  raw_ptr<views::Label> private_note_ = nullptr;
  PrefChangeRegistrar prefs_;
  base::CallbackListSubscription spaces_;
  base::CallbackListSubscription color_;
  base::WeakPtrFactory<StartPage> weak_{this};
};
BEGIN_METADATA(StartPage)
END_METADATA

// The cloth of the window as the sidebar has it: --open-weave in
// webui/sidebar/tokens.css.
sk_sp<cc::PaintShader> Weave(gfx::Point origin) {
  constexpr float kThread = 3;
  constexpr int kTile = 24;
  cc::PaintRecorder recorder;
  auto* tile = recorder.beginRecording();
  cc::PaintFlags dark;
  dark.setColor(SkColorSetA(SK_ColorBLACK, 6));
  cc::PaintFlags light;
  light.setColor(SkColorSetA(SK_ColorWHITE, 6));
  for (float x = 0; x < kTile; x += kThread) {
    for (float y = 0; y < kTile; y += kThread) {
      tile->drawRect(SkRect::MakeXYWH(x, y, 1.5f, .5f), dark);
      tile->drawRect(SkRect::MakeXYWH(x + 1.5f, y + 1.5f, 1.5f, .5f), dark);
      tile->drawRect(SkRect::MakeXYWH(x, y + 1.5f, .5f, 1.5f), light);
      tile->drawRect(SkRect::MakeXYWH(x + 1.5f, y, .5f, 1.5f), light);
    }
  }
  const SkMatrix place =
      SkMatrix::Translate(-(origin.x() % kTile), -(origin.y() % kTile));
  return cc::PaintShader::MakePaintRecord(
      recorder.finishRecordingAsPicture(), SkRect::MakeWH(kTile, kTile),
      SkTileMode::kRepeat, SkTileMode::kRepeat, &place);
}

void StartPage::OnPaint(gfx::Canvas* canvas) {
  const bool dark = IsDarkTheme(this);
  PaintFrameBackground(canvas, this, browser_view_);

  const float w = width(), h = height();
  const float scale = std::max(1.f, w / kFullSize);
  const auto seam = [&](float at, int step) {
    const float y = h * step / kSeamSteps;
    const float rise = (y / h - .3f) / .7f;
    return SkPoint::Make(w / 2 + scale * (-kBalloon + (kBalloon + at) *
                                              (1 - .16f * rise * rise)),
                         y);
  };
  const auto draw = [&](float at, SkPathBuilder& path) {
    path.moveTo(seam(at, 0));
    for (int step = 1; step <= kSeamSteps; ++step)
      path.lineTo(seam(at, step));
  };

  cc::PaintFlags cloth;
  cloth.setAntiAlias(true);
  cloth.setColor(SkColorSetA(SK_ColorWHITE, dark ? 3 : 26));
  for (const float at : kLighter) {
    SkPathBuilder path;
    draw(at, path);
    path.lineTo(std::max(w, seam(at, kSeamSteps).x()), h);
    path.lineTo(std::max(w, seam(at, 0).x()), 0);
    path.close();
    canvas->DrawPath(path.detach(), cloth);
  }

  cc::PaintFlags thread;
  thread.setAntiAlias(true);
  thread.setStyle(cc::PaintFlags::kStroke_Style);
  thread.setStrokeWidth(1);
  constexpr std::array<float, 2> kStitch = {5, 3};
  thread.setPathEffect(cc::PathEffect::MakeDash(kStitch.data(), 2, 0));
  // Half of --open-fold beside 62% of --open-separator.
  const std::array<std::pair<float, SkColor>, 2> strokes = {
      {{1.f, dark ? SkColorSetA(SK_ColorBLACK, 36)
                  : SkColorSetA(SK_ColorWHITE, 77)},
       {0.f, ThemeColor(space_theme::kInk, dark, dark ? .22 : .21)}}};
  for (const auto& [shift, color] : strokes) {
    thread.setColor(color);
    canvas->Save();
    canvas->Translate(gfx::Vector2d(static_cast<int>(shift), 0));
    for (const float at : kSeams) {
      SkPathBuilder path;
      draw(at, path);
      canvas->DrawPath(path.detach(), thread);
    }
    canvas->Restore();
  }

  const double texture = GetFrameFill(window(), dark).texture;
  if (texture > 0) {
    gfx::Point origin;
    views::View::ConvertPointToWidget(this, &origin);
    cc::PaintFlags weave;
    weave.setShader(Weave(origin));
    weave.setAlphaf(static_cast<float>(std::clamp(texture, 0., 1.)));
    canvas->DrawRect(gfx::RectF(GetLocalBounds()), weave);
  }
}

StartPage* Active(BrowserView* browser_view) {
  auto* pane = browser_view->GetActiveContentsWebView();
  return pane ? static_cast<StartPage*>(pane->GetViewByID(kStartPageId))
              : nullptr;
}

}  // namespace

bool RewriteNewTab(GURL* url, content::BrowserContext*) {
  if (!IsNewTab(*url))
    return false;
  *url = GURL(url::kAboutBlankURL);
  return true;
}

bool OwnsNewTab(Profile* profile) {
  GURL url(chrome::kChromeUINewTabURL);
  content::BrowserURLHandler::GetInstance()->RewriteURLIfNecessary(&url,
                                                                   profile);
  return url.IsAboutBlank() && !PolicySetsNewTab(profile);
}

bool ShowsStartPage(BrowserWindowInterface* window,
                    content::WebContents* contents) {
  const auto* spaces = WindowSpaces::MaybeFrom(window);
  return spaces && !spaces->little() && ShowsCloth(window, contents);
}

std::unique_ptr<views::View> CreateStartPage(BrowserView* browser_view) {
  return std::make_unique<StartPage>(browser_view);
}

void SetStartPageContents(views::View* page, content::WebContents* contents) {
  static_cast<StartPage*>(page)->SetContents(contents);
}

bool HasStartPage(content::WebContents* contents) {
  auto* page = static_cast<StartPage*>(ShownBy(contents));
  return page && page->has_line();
}

bool FocusStartPage(content::WebContents* contents) {
  if (!HasStartPage(contents))
    return false;
  // The hidden document must not take focus in either case.
  if (CanTransferFocus(contents))
    ShownBy(contents)->RequestFocus();
  return true;
}

bool StartPageHasFocus(BrowserView* browser_view) {
  auto* page = Active(browser_view);
  return page && page->has_line() &&
         page->Contains(browser_view->GetFocusManager()->GetFocusedView());
}

views::View* StartPageMessages(BrowserView* browser_view) {
  auto* page = Active(browser_view);
  return page && page->has_line() ? page->messages() : nullptr;
}

void ReadStartPage(BrowserView* browser_view, base::DictValue& state) {
  if (auto* page = Active(browser_view))
    state.Set("start_page", page->State());
}

}  // namespace open_desktop
