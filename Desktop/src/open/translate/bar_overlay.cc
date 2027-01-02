#include "open/translate/bar_overlay.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/timer/timer.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/floating_view.h"
#include "open/overlays.h"
#include "open/sidebar_ui.h"
#include "open/translate/config.h"
#include "open/translate/controller.h"
#include "open/translate/prefs.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_observer.h"
#include "url/gurl.h"

namespace open_desktop::translate {
namespace {

constexpr base::TimeDelta kLeaveDuration = base::Milliseconds(150);

// On-demand transparent WebUI surface hosting one translate bar over one pane.
class TranslateBarView : public FloatingView,
                         public mojom::TranslateBarHandler,
                         public views::ViewObserver {
  METADATA_HEADER(TranslateBarView, FloatingView)

 public:
  TranslateBarView(BrowserView* owner, content::WebContents* page)
      : FloatingView(owner), page_(page->GetWeakPtr()) {
    GetViewAccessibility().SetName(u"Translate bar");
  }

  ~TranslateBarView() override {
    exit_timer_.Stop();
    pane_observation_.Reset();
    pane_view_ = nullptr;
    if (auto* web = web_contents()) {
      OverlayPipe<mojom::TranslateBarHandler>::Detach(web);
    }
  }

  void Load(bool sidebar_on_right, bool focus) {
    sidebar_on_right_ = sidebar_on_right;
    std::string url_str =
        "chrome://open-sidebar/overlays/translate/translate.html?side=";
    url_str += sidebar_on_right ? "left" : "right";
    if (focus) {
      url_str += "&focus=1";
    }
    const GURL url(url_str);
    auto* web = GetWebContents(url);
    SetTransparentBackground(web);
    OverlayPipe<mojom::TranslateBarHandler>::Attach(web, this);
    Conceal();
    LoadInitialURL(url);
    if (focus) {
      RequestFocus();
    }
  }

  void TrackPane(views::View* pane_view) {
    if (pane_view_ != pane_view) {
      pane_observation_.Reset();
      pane_view_ = pane_view;
      if (pane_view_) {
        pane_observation_.Observe(pane_view_);
      }
    }
    PositionToPane();
  }

  void UpdateSide(bool sidebar_on_right) {
    if (sidebar_on_right_ == sidebar_on_right || retiring_) {
      return;
    }
    sidebar_on_right_ = sidebar_on_right;
    auto* web = web_contents();
    auto* frame = web ? web->GetPrimaryMainFrame() : nullptr;
    if (!frame || !frame->IsRenderFrameLive()) {
      return;
    }
    const std::u16string script =
        sidebar_on_right
            ? u"document.querySelector('[data-open=translate-bar]')?.setAttribute('side','left')"
            : u"document.querySelector('[data-open=translate-bar]')?.setAttribute('side','right')";
    frame->ExecuteJavaScriptInIsolatedWorld(
        script, base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
  }

  bool retiring() const { return retiring_; }

  void Retire() {
    if (retiring_) {
      return;
    }
    retiring_ = true;
    if (auto* web = web_contents()) {
      OverlayPipe<mojom::TranslateBarHandler>::Detach(web);
      SetCanProcessEventsWithinSubtree(false);
      SetInputRects(web, std::vector<gfx::RectF>());
    }
    exit_timer_.Start(
        FROM_HERE, kLeaveDuration,
        base::BindOnce(&TranslateBarView::FinishRemove, base::Unretained(this)));
  }

  void RemoveNow() {
    retiring_ = true;
    exit_timer_.Stop();
    if (auto* web = web_contents()) {
      OverlayPipe<mojom::TranslateBarHandler>::Detach(web);
    }
    FinishRemove();
  }

  // views::ViewObserver:
  void OnViewBoundsChanged(views::View* observed) override {
    if (observed == pane_view_) {
      PositionToPane();
    }
  }

  void OnViewIsDeleting(views::View* observed) override {
    if (observed == pane_view_) {
      pane_observation_.Reset();
      pane_view_ = nullptr;
    }
  }

  // mojom::TranslateBarHandler:
  void Observe(mojo::PendingRemote<mojom::TranslateBarPage> page) override {
    if (auto* controller = Controller()) {
      controller->Observe(std::move(page));
    }
  }

  void SetSolidRects(std::vector<mojom::SolidRectPtr> rects) override {
    if (retiring_) {
      return;
    }
    UpdateRects(rects);
    if (auto* controller = Controller()) {
      controller->SetSolidRects(std::move(rects));
    }
  }

  void SelectLanguages(const std::string& source_lang,
                       const std::string& target_lang) override {
    if (auto* controller = Controller()) {
      controller->SelectLanguages(source_lang, target_lang);
    }
  }

  void Translate() override {
    if (auto* controller = Controller()) {
      controller->Translate();
    }
  }

  void ConfirmDownload() override {
    if (auto* controller = Controller()) {
      controller->ConfirmDownload();
    }
  }

  void CancelDownload() override {
    if (auto* controller = Controller()) {
      controller->CancelDownload();
    }
  }

  void ShowOriginal() override {
    if (auto* controller = Controller()) {
      controller->ShowOriginal();
    }
  }

  void Retry() override {
    if (auto* controller = Controller()) {
      controller->Retry();
    }
  }

  void SetAlwaysTranslateLanguage(bool enabled) override {
    if (auto* controller = Controller()) {
      controller->SetAlwaysTranslateLanguage(enabled);
    }
  }

  void SetNeverTranslateLanguage(bool enabled) override {
    if (auto* controller = Controller()) {
      controller->SetNeverTranslateLanguage(enabled);
    }
  }

  void SetNeverTranslateSite(bool enabled) override {
    if (auto* controller = Controller()) {
      controller->SetNeverTranslateSite(enabled);
    }
  }

  void Dismiss() override {
    if (auto* controller = Controller()) {
      controller->Dismiss();
    } else {
      Retire();
    }
  }

 private:
  TranslateController* Controller() const {
    return page_ ? TranslateController::FromWebContents(page_.get()) : nullptr;
  }

  void PositionToPane() {
    if (!pane_view_ || !owner()) {
      return;
    }
    const gfx::Rect bounds = views::View::ConvertRectToTarget(
        pane_view_, owner(), pane_view_->GetLocalBounds());
    if (bounds != this->bounds()) {
      SetBoundsRect(bounds);
    }
  }

  void FinishRemove() {
    if (parent()) {
      Remove();
    }
  }

  base::WeakPtr<content::WebContents> page_;
  raw_ptr<views::View> pane_view_ = nullptr;
  base::ScopedObservation<views::View, views::ViewObserver> pane_observation_{
      this};
  base::OneShotTimer exit_timer_;
  bool sidebar_on_right_ = false;
  bool retiring_ = false;
};

BEGIN_METADATA(TranslateBarView)
END_METADATA

BrowserWindowInterface* WindowForContents(content::WebContents* contents) {
  auto* tab =
      contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
  return tab ? tab->GetBrowserWindowInterface() : nullptr;
}

}  // namespace

// Safely drops TranslateController observation before WebContentsUserData runs
// its destructors during tab destruction.
class TranslateBarHost::PageWatcher : public content::WebContentsObserver,
                                      public TranslateController::Observer {
 public:
  PageWatcher(TranslateBarHost* host,
              content::WebContents* contents,
              TranslateController* controller)
      : content::WebContentsObserver(contents), host_(host) {
    controller_observation_.Observe(controller);
  }

  ~PageWatcher() override = default;

  // content::WebContentsObserver:
  void WebContentsDestroyed() override {
    controller_observation_.Reset();
    host_->OnWatcherDestroyed(this);
  }

  // TranslateController::Observer:
  void OnTranslateBarRequested(content::WebContents* contents) override {
    host_->OnBarRequested(contents);
  }

  void OnTranslateBarDismissed(content::WebContents* contents) override {
    host_->OnBarDismissed(contents);
  }

 private:
  raw_ptr<TranslateBarHost> host_;
  base::ScopedObservation<TranslateController, TranslateController::Observer>
      controller_observation_{this};
};

DEFINE_USER_DATA(TranslateBarHost);

TranslateBarHost::Entry::Entry() = default;
TranslateBarHost::Entry::~Entry() = default;

TranslateBarHost::TranslateBarHost(BrowserView* owner)
    : owner_(owner),
      registration_(owner->browser()->GetUnownedUserDataHost(), *this) {
  if (auto* prefs = owner_->GetProfile()->GetPrefs()) {
    pref_registrar_.Init(prefs);
    pref_registrar_.Add(
        "open.sidebar.on_right",
        base::BindRepeating(&TranslateBarHost::OnSidebarSideChanged,
                            base::Unretained(this)));
  }
}

TranslateBarHost::~TranslateBarHost() {
  DismissAll();
  watchers_.clear();
}

// static
TranslateBarHost* TranslateBarHost::From(BrowserWindowInterface* window) {
  return window ? Get(window->GetUnownedUserDataHost()) : nullptr;
}

void TranslateBarHost::SyncPanes() {
  PruneDeadEntries();
  if (!owner_ || !owner_->multi_contents_view()) {
    return;
  }

  std::vector<base::WeakPtr<content::WebContents>> visible_pages;
  for (ContentsContainerView* container :
       owner_->multi_contents_view()->contents_container_views()) {
    if (!container || !container->GetVisible()) {
      continue;
    }
    auto* pane_web = container->contents_view();
    auto* contents = pane_web ? pane_web->web_contents() : nullptr;
    if (contents && IsFeatureAvailable()) {
      ObserveController(contents);
      visible_pages.push_back(contents->GetWeakPtr());
    }
  }

  // Drop watchers for hidden tabs so visiting many tabs does not accumulate
  // inactive WebContentsObservers. SyncPanes re-attaches when a tab returns.
  std::erase_if(
      watchers_, [&](const std::unique_ptr<PageWatcher>& watcher) {
        auto* watched_page = watcher->web_contents();
        return !watched_page ||
               std::ranges::none_of(
                   visible_pages,
                   [watched_page](
                       const base::WeakPtr<content::WebContents>& visible) {
                     return visible.get() == watched_page;
                   });
      });

  const bool sidebar_on_right =
      owner_->GetProfile()->GetPrefs()->GetBoolean("open.sidebar.on_right");

  // Iterate over a local copy because RemoveNow() can re-enter observers.
  auto snapshot = std::move(entries_);
  entries_.clear();
  for (auto& entry : snapshot) {
    auto* bar = static_cast<TranslateBarView*>(entry->view.view());
    if (!bar) {
      continue;
    }
    auto* page = entry->page.get();
    views::View* pane_view = page ? FindPaneView(page) : nullptr;
    if (!page || !pane_view) {
      // Close only the overlay view when a pane goes out of sight; keep
      // controller state and any running download or translation alive so the
      // bar returns when the tab becomes visible again.
      bar->RemoveNow();
      continue;
    }
    bar->TrackPane(pane_view);
    bar->UpdateSide(sidebar_on_right);
    entries_.push_back(std::move(entry));
  }

  // Restore the bar for any visible pane whose controller still has it open.
  for (const auto& weak_page : visible_pages) {
    auto* page = weak_page.get();
    if (!page || IsOpenFor(page)) {
      continue;
    }
    if (auto* controller = TranslateController::FromWebContents(page)) {
      if (controller->bar_open()) {
        OnBarRequested(page);
      }
    }
  }
}

void TranslateBarHost::ShowFor(content::WebContents* contents, bool focus) {
  if (!CanShowBar(contents)) {
    return;
  }
  TranslateController::CreateForWebContents(contents);
  ObserveController(contents);
  pending_focus_page_ = focus ? contents->GetWeakPtr() : nullptr;
  if (auto* controller = TranslateController::FromWebContents(contents)) {
    controller->ShowBar();
  }
}

bool TranslateBarHost::IsOpenFor(content::WebContents* contents) const {
  const auto* entry = FindEntry(contents);
  if (!entry) {
    return false;
  }
  auto* bar = static_cast<const TranslateBarView*>(entry->view.view());
  return bar && !bar->retiring();
}

bool TranslateBarHost::HandleEscape() {
  if (!owner_) {
    return false;
  }
  auto* active =
      owner_->browser()->GetTabStripModel()->GetActiveWebContents();
  if (!active) {
    return false;
  }
  auto* entry = FindEntry(active);
  if (!entry) {
    return false;
  }
  auto* bar = static_cast<TranslateBarView*>(entry->view.view());
  if (!bar || bar->retiring()) {
    return false;
  }
  auto* focus_manager = owner_->GetFocusManager();
  if (focus_manager && bar->Contains(focus_manager->GetFocusedView())) {
    // Let the focused WebUI handle Escape itself.
    return false;
  }
  if (auto* controller = TranslateController::FromWebContents(active)) {
    controller->Dismiss();
  } else {
    bar->Retire();
  }
  return true;
}

void TranslateBarHost::DismissAll() {
  auto doomed = std::move(entries_);
  entries_.clear();
  for (auto& entry : doomed) {
    if (auto* bar = static_cast<TranslateBarView*>(entry->view.view())) {
      bar->RemoveNow();
    }
  }
  pending_focus_page_.reset();
}

#if BUILDFLAG(IS_MAC)
void TranslateBarHost::AppendNativeViews(
    std::vector<content::WebContents*>& front) const {
  for (const auto& entry : entries_) {
    if (auto* bar = static_cast<const TranslateBarView*>(entry->view.view())) {
      if (auto* web = bar->web_contents()) {
        front.push_back(web);
      }
    }
  }
}
#endif

void TranslateBarHost::OnBarRequested(content::WebContents* contents) {
  if (!owner_ || !contents || !IsFeatureAvailable()) {
    return;
  }
  PruneDeadEntries();
  views::View* pane_view = FindPaneView(contents);
  if (!pane_view) {
    return;
  }

  const bool focus = pending_focus_page_.get() == contents;
  pending_focus_page_.reset();

  if (auto* existing = FindEntry(contents)) {
    auto* bar = static_cast<TranslateBarView*>(existing->view.view());
    if (bar && !bar->retiring()) {
      bar->TrackPane(pane_view);
      if (focus) {
        bar->RequestFocus();
      }
      return;
    }
    if (bar) {
      bar->RemoveNow();
    }
    PruneDeadEntries();
  }

  auto created = std::make_unique<TranslateBarView>(owner_, contents);
  TranslateBarView* bar = nullptr;
  auto* strip = owner_->vertical_tab_strip_region_view_for_testing();
  if (strip && owner_->GetIndexOf(strip).has_value()) {
    bar = owner_->AddChildViewAt(std::move(created), *owner_->GetIndexOf(strip));
  } else {
    bar = owner_->AddChildView(std::move(created));
  }
  bar->SetProperty(views::kViewIgnoredByLayoutKey, true);
  bar->TrackPane(pane_view);

  auto entry = std::make_unique<Entry>();
  entry->page = contents->GetWeakPtr();
  entry->view.SetView(bar);
  entries_.push_back(std::move(entry));

  const bool sidebar_on_right =
      owner_->GetProfile()->GetPrefs()->GetBoolean("open.sidebar.on_right");
  bar->Load(sidebar_on_right, focus);
  LayoutOverlays(owner_);
}

void TranslateBarHost::OnBarDismissed(content::WebContents* contents) {
  PruneDeadEntries();
  auto* entry = FindEntry(contents);
  if (!entry) {
    return;
  }
  if (auto* bar = static_cast<TranslateBarView*>(entry->view.view())) {
    bar->Retire();
  }
}

void TranslateBarHost::OnSidebarSideChanged() {
  if (!owner_) {
    return;
  }
  const bool sidebar_on_right =
      owner_->GetProfile()->GetPrefs()->GetBoolean("open.sidebar.on_right");
  for (auto& entry : entries_) {
    if (auto* bar = static_cast<TranslateBarView*>(entry->view.view())) {
      bar->UpdateSide(sidebar_on_right);
    }
  }
}

void TranslateBarHost::OnWatcherDestroyed(PageWatcher* watcher) {
  auto* page = watcher->web_contents();
  if (auto* entry = FindEntry(page)) {
    if (auto* bar = static_cast<TranslateBarView*>(entry->view.view())) {
      bar->RemoveNow();
    }
  }
  PruneDeadEntries();
  std::erase_if(watchers_, [watcher](const std::unique_ptr<PageWatcher>& item) {
    return item.get() == watcher;
  });
}

void TranslateBarHost::PruneDeadEntries() {
  std::erase_if(entries_, [](const std::unique_ptr<Entry>& entry) {
    return !entry || entry->view.view() == nullptr;
  });
}

views::View* TranslateBarHost::FindPaneView(
    content::WebContents* contents) const {
  if (!owner_ || !contents || !owner_->multi_contents_view()) {
    return nullptr;
  }
  for (ContentsContainerView* container :
       owner_->multi_contents_view()->contents_container_views()) {
    if (!container || !container->GetVisible()) {
      continue;
    }
    auto* pane_web = container->contents_view();
    if (pane_web && pane_web->web_contents() == contents) {
      return pane_web;
    }
  }
  return nullptr;
}

TranslateBarHost::Entry* TranslateBarHost::FindEntry(
    content::WebContents* contents) {
  for (auto& entry : entries_) {
    if (entry && entry->page.get() == contents && entry->view.view()) {
      return entry.get();
    }
  }
  return nullptr;
}

const TranslateBarHost::Entry* TranslateBarHost::FindEntry(
    content::WebContents* contents) const {
  for (const auto& entry : entries_) {
    if (entry && entry->page.get() == contents && entry->view.view()) {
      return entry.get();
    }
  }
  return nullptr;
}

void TranslateBarHost::ObserveController(content::WebContents* contents) {
  if (!contents) {
    return;
  }
  auto* controller = TranslateController::FromWebContents(contents);
  if (!controller) {
    return;
  }
  const bool already = std::ranges::any_of(
      watchers_, [contents](const std::unique_ptr<PageWatcher>& watcher) {
        return watcher->web_contents() == contents;
      });
  if (!already) {
    watchers_.push_back(
        std::make_unique<PageWatcher>(this, contents, controller));
  }
}

bool IsBarAvailable() {
  return IsFeatureAvailable();
}

bool CanShowBar(content::WebContents* contents) {
  return IsFeatureAvailable() && contents &&
         contents->GetLastCommittedURL().SchemeIsHTTPOrHTTPS();
}

std::u16string TargetLanguageDisplayName(Profile* profile) {
  const std::string code = ResolveTargetLanguage(profile);
  const std::string app_locale = g_browser_process
                                     ? g_browser_process->GetApplicationLocale()
                                     : std::string("en");
  std::u16string name =
      l10n_util::GetDisplayNameForLocale(code, app_locale, /*is_for_ui=*/true);
  return name.empty() ? base::UTF8ToUTF16(code) : name;
}

void ShowBarForContents(content::WebContents* contents, bool focus) {
  if (!CanShowBar(contents)) {
    return;
  }
  if (auto* window = WindowForContents(contents)) {
    if (auto* host = TranslateBarHost::From(window)) {
      host->ShowFor(contents, focus);
      return;
    }
  }
  TranslateController::CreateForWebContents(contents);
  if (auto* controller = TranslateController::FromWebContents(contents)) {
    controller->ShowBar();
  }
}

bool IsBarOpenForContents(content::WebContents* contents) {
  if (auto* window = WindowForContents(contents)) {
    if (auto* host = TranslateBarHost::From(window)) {
      return host->IsOpenFor(contents);
    }
  }
  return false;
}

}  // namespace open_desktop::translate
