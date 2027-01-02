#include "open/page_surface.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "open/chrome_views.h"
#include "open/little_window.h"
#include "open/share.h"
#include "open/sidebar_import.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "open/urlbar.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/base/base_window.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "url/origin.h"

namespace open_desktop {
namespace {

constexpr int kLoadingBarHeight = 3;
constexpr float kLoadingShortWidth = 70.f;  // 5rem at 14px
constexpr float kLoadingLongWidth = 140.f;  // 10rem at 14px
constexpr base::TimeDelta kLoadingTransition = base::Milliseconds(300);
constexpr base::TimeDelta kLongLoadDelay = base::Seconds(3);
constexpr base::TimeDelta kPulseHalfCycle = base::Milliseconds(800);
constexpr base::TimeDelta kSlideCycle = base::Milliseconds(1200);
constexpr float kPulseMinAlpha = 0.35f;
constexpr float kLongLoadTrackAlpha = 0.15f;
constexpr float kSlideThumbRatio = 0.4f;

bool ReducedMotion() {
  return gfx::Animation::PrefersReducedMotion() ||
         !gfx::Animation::ShouldRenderRichAnimation();
}

void AddRows(mojom::PageSurfaceModel& model,
             const base::ListValue& items,
             int depth) {
  for (const auto& value : items) {
    const auto& item = value.GetDict();
    if (const auto* folder = item.FindList("items")) {
      model.rows.push_back(
          mojom::ShareRow::New(depth, *item.FindString("name"), true));
      AddRows(model, *folder, depth + 1);
    } else if (const auto* split = item.FindList("tabs")) {
      AddRows(model, *split, depth);
    } else {
      auto* label = item.FindString("label");
      model.rows.push_back(mojom::ShareRow::New(
          depth, label ? *label : *item.FindString("url"), false));
    }
  }
}
}  // namespace

LoadingBar::LoadingBar(BrowserView* owner) : owner_(owner) {
  SetProperty(views::kViewIgnoredByLayoutKey, true);
  SetCanProcessEventsWithinSubtree(false);
  SetFocusBehavior(FocusBehavior::NEVER);
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  if (auto* browser = owner_ ? owner_->browser() : nullptr) {
    if (auto* spaces = WindowSpaces::MaybeFrom(browser)) {
      spaces_sub_ = spaces->Observe(base::BindRepeating(
          &views::View::SchedulePaint, base::Unretained(this)));
    }
    frame_color_sub_ = ObserveFrameColor(
        browser, base::BindRepeating(&views::View::SchedulePaint,
                                     base::Unretained(this)));
  }
}

LoadingBar::~LoadingBar() {
  state_timer_.Stop();
  frame_.Reset();
}

void LoadingBar::SetLoading(bool loading, base::TimeTicks start) {
  if (loading == loading_)
    return;
  loading_ = loading;
  long_load_ = false;
  state_timer_.Stop();
  const base::TimeTicks now = base::TimeTicks::Now();
  frame_time_ = now;

  if (loading) {
    SetVisible(true);
    pulse_start_ = now;
    StartTransition(kLoadingShortWidth, 1.f, now);
    const base::TimeDelta elapsed =
        start.is_null() ? base::TimeDelta() : (now - start);
    const base::TimeDelta remaining =
        std::max(base::TimeDelta(), kLongLoadDelay - elapsed);
    if (remaining.is_zero()) {
      EnterLongLoad();
    } else {
      state_timer_.Start(FROM_HERE, remaining, this,
                         &LoadingBar::EnterLongLoad);
    }
    SyncAnimation();
    SchedulePaint();
    return;
  }

  if (ReducedMotion()) {
    Remove();
    return;
  }
  StartTransition(0.f, 0.f, now);
  // Guarantee cleanup even when the window is occluded or headless and does
  // not drive compositor frames.
  state_timer_.Start(FROM_HERE, kLoadingTransition, this, &LoadingBar::Remove);
  SyncAnimation();
  SchedulePaint();
}

void LoadingBar::Position() {
  if (!owner_)
    return;
  auto* contents = owner_->GetActiveContentsWebView();
  if (!contents || !contents->GetVisible()) {
    SetBounds(0, 0, 0, 0);
    return;
  }
  const gfx::Rect bounds = views::View::ConvertRectToTarget(
      contents, owner_.get(), contents->GetLocalBounds());
  const int bar_width =
      std::min(bounds.width(), static_cast<int>(kLoadingLongWidth));
  if (bar_width <= 0 || bounds.height() <= 0) {
    SetBounds(0, 0, 0, 0);
    return;
  }
  SetBounds(bounds.x() + (bounds.width() - bar_width) / 2, bounds.y(),
            bar_width, kLoadingBarHeight);
}

void LoadingBar::OnPaint(gfx::Canvas* canvas) {
  if (!owner_ || !owner_->browser() || !GetWidget())
    return;
  const float available = static_cast<float>(width());
  const float pill_w = std::min(width_, available);
  const float bar_opacity = std::clamp(opacity_, 0.f, 1.f);
  if (pill_w <= 0.5f || bar_opacity <= 0.001f || height() <= 0)
    return;

  const float bar_h = static_cast<float>(std::min(height(), kLoadingBarHeight));
  const float radius = bar_h * 0.5f;
  const float pill_x = (available - pill_w) * 0.5f;
  const gfx::RectF pill(pill_x, 0.f, pill_w, bar_h);
  const SkColor accent =
      SpaceAccentColor(owner_->browser(), IsDarkTheme(this));

  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kFill_Style);

  if (loading_ && long_load_) {
    canvas->Save();
    canvas->sk_canvas()->clipRRect(
        static_cast<SkRRect>(gfx::RRectF(pill, radius)), SkClipOp::kIntersect,
        /*do_anti_alias=*/true);
    flags.setColor(SkColorSetA(
        accent,
        base::ClampRound<U8CPU>(kLongLoadTrackAlpha * bar_opacity * 255.f)));
    canvas->DrawRoundRect(pill, radius, flags);

    const float thumb_w = pill_w * kSlideThumbRatio;
    float thumb_x = pill_x;
    if (!ReducedMotion()) {
      const double elapsed_ms =
          std::max(0.0, (frame_time_ - slide_start_).InMillisecondsF());
      const double cycle_ms = kSlideCycle.InMillisecondsF();
      const double phase = std::fmod(elapsed_ms, cycle_ms) / cycle_ms;
      const double eased =
          gfx::Tween::CalculateValue(gfx::Tween::EASE_IN_OUT, phase);
      thumb_x =
          pill_x + std::lerp(-thumb_w, pill_w, static_cast<float>(eased));
    }
    flags.setColor(
        SkColorSetA(accent, base::ClampRound<U8CPU>(bar_opacity * 255.f)));
    canvas->DrawRoundRect(gfx::RectF(thumb_x, 0.f, thumb_w, bar_h), radius,
                          flags);
    canvas->Restore();
    return;
  }

  float fill_alpha = bar_opacity;
  if (loading_ && !ReducedMotion()) {
    const double elapsed_ms =
        std::max(0.0, (frame_time_ - pulse_start_).InMillisecondsF());
    const double half_ms = kPulseHalfCycle.InMillisecondsF();
    const double phase = std::fmod(elapsed_ms, 2.0 * half_ms) / half_ms;
    const double wave = phase <= 1.0 ? phase : 2.0 - phase;
    const double eased =
        gfx::Tween::CalculateValue(gfx::Tween::EASE_IN_OUT, wave);
    fill_alpha *= std::lerp(kPulseMinAlpha, 1.f, static_cast<float>(eased));
  }
  flags.setColor(
      SkColorSetA(accent, base::ClampRound<U8CPU>(fill_alpha * 255.f)));
  canvas->DrawRoundRect(pill, radius, flags);
}

void LoadingBar::OnThemeChanged() {
  views::View::OnThemeChanged();
  SchedulePaint();
}

void LoadingBar::AddedToWidget() {
  SyncAnimation();
}

void LoadingBar::RemovedFromWidget() {
  frame_.Reset();
  state_timer_.Stop();
}

void LoadingBar::OnAnimationStep(base::TimeTicks timestamp) {
  if (ReducedMotion()) {
    frame_.Reset();
    if (!loading_) {
      SetVisible(false);
      state_timer_.Start(FROM_HERE, base::TimeDelta(), this,
                         &LoadingBar::Remove);
    } else {
      width_ = long_load_ ? kLoadingLongWidth : kLoadingShortWidth;
      opacity_ = 1.f;
      transitioning_ = false;
      SchedulePaint();
    }
    return;
  }

  frame_time_ = std::max(frame_time_, timestamp);
  if (transitioning_) {
    const double raw = std::clamp(
        (frame_time_ - transition_start_) / kLoadingTransition, 0.0, 1.0);
    const double eased =
        gfx::Tween::CalculateValue(gfx::Tween::EASE_IN_OUT, raw);
    width_ =
        std::lerp(width_from_, width_target_, static_cast<float>(eased));
    opacity_ =
        std::lerp(opacity_from_, opacity_target_, static_cast<float>(eased));
    if (raw >= 1.0) {
      width_ = width_target_;
      opacity_ = opacity_target_;
      transitioning_ = false;
    }
  }

  if (!loading_ && !transitioning_) {
    frame_.Reset();
    SetVisible(false);
    // Defer view removal out of Compositor::BeginMainFrame.
    state_timer_.Start(FROM_HERE, base::TimeDelta(), this, &LoadingBar::Remove);
    return;
  }

  SchedulePaint();
}

void LoadingBar::OnCompositingShuttingDown(ui::Compositor*) {
  frame_.Reset();
}

void LoadingBar::StartTransition(float target_width,
                                 float target_opacity,
                                 base::TimeTicks now) {
  if (ReducedMotion()) {
    width_ = width_from_ = width_target_ = target_width;
    opacity_ = opacity_from_ = opacity_target_ = target_opacity;
    transitioning_ = false;
    return;
  }
  width_from_ = width_;
  width_target_ = target_width;
  opacity_from_ = opacity_;
  opacity_target_ = target_opacity;
  transition_start_ = now;
  transitioning_ = true;
}

void LoadingBar::EnterLongLoad() {
  if (!loading_ || long_load_)
    return;
  long_load_ = true;
  const base::TimeTicks now = base::TimeTicks::Now();
  frame_time_ = now;
  slide_start_ = now;
  StartTransition(kLoadingLongWidth, 1.f, now);
  SyncAnimation();
  SchedulePaint();
}

void LoadingBar::SyncAnimation() {
  const bool want = !ReducedMotion() && (loading_ || transitioning_);
  if (!want) {
    frame_.Reset();
    return;
  }
  auto* widget = GetWidget();
  auto* compositor = widget ? widget->GetCompositor() : nullptr;
  if (compositor && !frame_.IsObservingSource(compositor)) {
    frame_.Reset();
    frame_.Observe(compositor);
  }
}

void LoadingBar::Remove() {
  state_timer_.Stop();
  frame_.Reset();
  spaces_sub_ = {};
  frame_color_sub_ = {};
  if (parent())
    parent()->RemoveChildViewT(this);
}

BEGIN_METADATA(LoadingBar)
END_METADATA

PageSurface::PageSurface(BrowserView* owner) : PageBase(owner) {}
PageSurface::~PageSurface() = default;
void PageSurface::Position() {
  auto* view = owner()->GetActiveContentsWebView();
  if (!view)
    return;
  auto bounds =
      views::View::ConvertRectToTarget(view, owner(), view->GetLocalBounds());
  if (model_->top == bounds.y() && model_->left == bounds.x() &&
      model_->width == bounds.width() && model_->height == bounds.height())
    return;
  model_->top = bounds.y();
  model_->left = bounds.x();
  model_->width = bounds.width();
  model_->height = bounds.height();
  Update();
}
void PageSurface::Update() {
  if (page_)
    page_->Update(model_.Clone());
}
void PageSurface::Preview(const base::DictValue& link, const GURL& url) {
  url_ = url;
  model_->share_type = *link.FindString("type");
  Update();
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url::Origin::Create(url).GetURL().Resolve(
      "/api/shares/" + *link.FindString("id"));
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  request->redirect_mode = network::mojom::RedirectMode::kError;
  constexpr auto annotation =
      net::DefineNetworkTrafficAnnotation("open_share_preview", R"(
    semantics {
      sender: "Open Desktop"
      description: "Retrieves a shared sidebar preview from the configured server."
      trigger: "User navigates to a shared Space or Folder link."
      data: "Share identifier in the URL."
      destination: WEBSITE
    }
    policy {
      cookies_allowed: NO
      setting: "No request is made unless a share server has been configured."
      policy_exception_justification: "User-initiated navigation."
    })");
  loader_ = network::SimpleURLLoader::Create(std::move(request), annotation);
  loader_->SetTimeoutDuration(base::Seconds(30));
  loader_->DownloadAsStream(window()
                                ->GetProfile()
                                ->GetDefaultStoragePartition()
                                ->GetURLLoaderFactoryForBrowserProcess()
                                .get(),
                            this);
}
void PageSurface::OnDataReceived(std::string_view bytes,
                                 base::OnceClosure resume) {
  if (body_.size() + bytes.size() > kMaxImportBytes) {
    loader_.reset();
    OnComplete(false);
    return;
  }
  body_.append(bytes);
  std::move(resume).Run();
}
void PageSurface::OnRetry(base::OnceClosure retry) {
  NOTREACHED();
}
void PageSurface::OnComplete(bool success) {
  auto envelope = success
                      ? base::JSONReader::ReadDict(body_, base::JSON_PARSE_RFC)
                      : std::nullopt;
  body_.clear();
  body_.shrink_to_fit();
  auto* doc = envelope ? envelope->FindDict("data") : nullptr;
  const bool split = model_->share_type == "split-view";
  if (!doc || !ValidateShare(*doc) || !FitsImportBudget(*doc) ||
      *doc->FindStringByDottedPath("shared.type") !=
          (split ? "splitView" : model_->share_type)) {
    model_->failed = true;
    if (split)
      ShowToast(owner(), "share-error", "Unable to open shared split");
  } else if (split) {
    doc_ = std::move(*doc);
    ImportAndClose();
    return;
  } else {
    doc_ = std::move(*doc);
    model_->title = *doc_.FindStringByDottedPath("shared.name");
    base::TrimWhitespaceASCII(model_->title, base::TRIM_ALL, &model_->title);
    if (model_->title.empty())
      model_->title = model_->share_type == "space" ? "Space" : "Folder";
    if (auto* name = envelope->FindString("name"))
      model_->author = *name;
    AddRows(*model_, *doc_.FindListByDottedPath("shared.items"), 0);
  }
  Update();
}
void PageSurface::ShowCrashHold(bool can_load) {
  model_->crash_hold = true;
  model_->can_load_held = can_load;
  Update();
}
void PageSurface::SetSolidRects(std::vector<mojom::SolidRectPtr> rects) {
  preview_rendered_ = !rects.empty() && !doc_.empty();
  crash_hold_rendered_ = !rects.empty() && model_->crash_hold;
  UpdateRects(rects);
}
void PageSurface::AcceptShare() {
  ConfirmShare();
}
void PageSurface::LoadHeldTab() {
  if (!model_->crash_hold)
    return;
  auto* browser = window();
  auto& spaces = WindowSpaces::From(browser);
  const std::string id = spaces.crash_hold_tab();
  if (auto* tab = id.empty()
                      ? nullptr
                      : OpenTabData::Find(browser->GetProfile(), id)) {
    // Activating the tab removes this surface inside Host::TabChanged.
    ActivateInWindow(browser, tab);
    return;
  }
  spaces.ClearCrashHold();
  Remove();
}
bool PageSurface::ConfirmShare() {
  return HasPreview() && ImportAndClose();
}
bool PageSurface::ImportAndClose() {
  auto* strip = window()->GetTabStripModel();
  auto* tab = strip->GetActiveTab();

  if (!tab || tab->GetContents()->GetLastCommittedURL() != url_ || doc_.empty())
    return false;
  auto handle = tab->GetHandle();
  auto document = std::move(doc_);
  const bool only_tab = strip->count() == 1;
  auto* source = window();
  auto* target = source;
  auto regular = [](BrowserWindowInterface* w) {
    return w->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
           WindowSpaces::From(w).synced() && !WindowSpaces::From(w).little() &&
           !WindowSpaces::From(w).closing();
  };
  if (!regular(source)) {
    target = nullptr;
    for (auto* candidate : GetAllBrowserWindowInterfaces()) {
      if (candidate->GetProfile() == source->GetProfile() &&
          regular(candidate)) {
        target = candidate;
        break;
      }
    }
    if (!target) {
      auto alive = source->GetWeakPtr();
      target = chrome::OpenEmptyWindow(source->GetProfile(), false);
      if (!alive)
        return false;
    }
  }
  const bool from_little = WindowSpaces::From(source).little();
  // Activating a standalone split can destroy the preview synchronously.
  std::string created_space;
  if (target && ImportShare(target, document, &created_space)) {
    ShowToast(BrowserView::GetBrowserViewForBrowser(target), "share-imported",
              "Import complete");
    if (from_little && !created_space.empty()) {
      if (const auto* space = WindowSpaces::From(target).Find(created_space)) {
        ActivateSpace(target, *space);
      }
      if (target->GetWindow()->IsMinimized())
        target->GetWindow()->Restore();
      target->GetWindow()->Activate();
      CancelLittleCaller(source);
      source->GetWindow()->Close();
      return true;
    }
    if (target == source && only_tab && strip->GetActiveTab() == tab)
      ShowStart(source);
    strip->CloseTab(handle, CLOSE_NONE);
    return true;
  }
  return false;
}
BEGIN_METADATA(PageSurface)
END_METADATA
}  // namespace open_desktop
