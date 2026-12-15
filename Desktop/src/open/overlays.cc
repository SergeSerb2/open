#include "open/overlays.h"
#include "open/page_surface.h"
#include "open/share.h"
#include "open/window_drag.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>

#include "base/containers/adapters.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/timer/timer.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/common/webui_url_constants.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/floating_view.h"
#include "open/little_window.h"
#include "open/panels.h"
#include "open/shortcuts.h"
#include "open/surfaces.h"
#include "open/tab_actions.h"
#include "open/urlbar.h"
#include "third_party/blink/public/mojom/input/input_event_result.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/display/screen.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_targeter.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

#if BUILDFLAG(IS_LINUX)
#include "ui/aura/window.h"
#include "ui/aura/window_observer.h"
#include "ui/events/event_target.h"
#endif

namespace open_desktop {

FloatingView::FloatingView(BrowserView* owner)
    : FloatingView(owner->browser()->GetProfile(), owner) {}

FloatingView::FloatingView(Profile* profile, BrowserView* owner)
    : views::WebView(profile), owner_(owner) {
  SetAcceleratorHandling(views::WebContentsAcceleratorHandling::kEnabled);
  SetEventTargeter(std::make_unique<views::ViewTargeter>(this));
}

FloatingView::~FloatingView() = default;

BrowserWindowInterface* FloatingView::window() const {
  return owner_->browser();
}

bool FloatingView::DoesIntersectRect(const views::View*,
                                     const gfx::Rect& rect) const {
  return std::ranges::any_of(
      rects_, [&](const auto& r) { return r.Intersects(gfx::RectF(rect)); });
}

void FloatingView::UpdateRects(const std::vector<mojom::SolidRectPtr>& rects) {
  std::vector<gfx::RectF> regions;
  for (const auto& r : rects) {
    if (!std::isfinite(r->x) || !std::isfinite(r->y) ||
        !std::isfinite(r->width) || !std::isfinite(r->height) ||
        r->width <= 0 || r->height <= 0) {
      continue;
    }
    gfx::RectF region(r->x, r->y, r->width, r->height);
    region.Intersect(gfx::RectF(GetLocalBounds()));
    if (!region.IsEmpty())
      regions.push_back(region);
  }
  rects_ = std::move(regions);
#if BUILDFLAG(IS_MAC)
  SetNativeRects(web_contents(), rects_);
#endif
}

void FloatingView::Remove() {
  auto removed = parent()->RemoveChildViewT(this);
}

void FloatingView::PrimaryMainFrameRenderProcessGone(base::TerminationStatus) {
  UpdateRects({});
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<content::WebContents> web) {
                       if (web)
                         web->GetController().Reload(
                             content::ReloadType::NORMAL, false);
                     },
                     web_contents()->GetWeakPtr()));
}
BEGIN_METADATA(FloatingView)
END_METADATA

namespace {
using Hold = mojom::Hold;
using Event = blink::WebInputEvent;
using Phase = mojom::ToastPhase;
using Window = BrowserWindowInterface;
constexpr int kHost = 819503;

using DrawerBase =
    FloatingPage<mojom::CompactOverlayHandler, mojom::CompactOverlayPage>;
class Drawer : public DrawerBase {
  METADATA_HEADER(Drawer, FloatingView)
 public:
  explicit Drawer(BrowserView* owner) : DrawerBase(owner) {}
  void Open() {
    const GURL url("chrome://open-sidebar/#compact");
    SidebarUI::Attach(GetWebContents(url), window());
    Load(url);
  }
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void SetHovered(bool hovered) override;
  void SetHold(Hold reason, bool enabled) override;
  void ToggleHeld() override;
  void Dismiss() override;
  void Hidden() override;
  void Update() override;
};
BEGIN_METADATA(Drawer)
END_METADATA

using ToastBase = FloatingPage<mojom::ToastHandler, mojom::ToastPage>;
class Toasts : public ToastBase {
  METADATA_HEADER(Toasts, FloatingView)
 public:
  explicit Toasts(BrowserView* owner) : ToastBase(owner) {}
  void Show(std::string id, std::string message, std::string keys) {
    auto& entry = entries_[id];
    auto item = mojom::ToastItem::New();
    item->id = id;
    item->timeout_ms = 3000;
    item->revision = ++revision_;
    item->phase = entry.item ? Phase::kReusing : Phase::kEntering;
    if (!keys.empty())
      item->segments.push_back(mojom::ToastSegment::NewShortcut(keys));
    item->segments.push_back(mojom::ToastSegment::NewText(message));
    entry.item = std::move(item);
    Update();
    if (!entry.hovered)
      SetHovered(id, false);
  }
  void Hide(const std::string& id) {
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.item->phase == Phase::kExiting)
      return;
    auto& entry = it->second;
    entry.hovered = false;
    entry.item->phase = Phase::kExiting;
    // The browser owns the exit lifetime even when Blink stops painting.
    entry.timer.Start(
        FROM_HERE, base::Milliseconds(200),
        base::BindOnce(&Toasts::DismissComplete, base::Unretained(this), id,
                       entry.item->revision));
    Update();
  }
  void Append(base::ListValue& list) const {
    for (const auto& [id, entry] : entries_) {
      if (entry.item->phase != Phase::kExiting)
        list.Append(base::DictValue().Set("kind", id));
    }
  }

 private:
  void Update() override {
    if (!page_)
      return;
    std::vector<mojom::ToastItemPtr> items;
    for (auto& [id, entry] : entries_)
      items.push_back(entry.item.Clone());
    page_->Update(std::move(items));
  }
  void ReleaseHover() {
    for (auto& [id, entry] : entries_) {
      if (entry.hovered)
        SetHovered(id, false);
    }
  }
  void OnVisibilityChanged(content::Visibility visibility) override {
    if (visibility != content::Visibility::VISIBLE)
      ReleaseHover();
  }
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    ReleaseHover();
    FloatingView::PrimaryMainFrameRenderProcessGone(status);
  }
  void SetHovered(const std::string& id, bool hovered) override {
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.item->phase == Phase::kExiting)
      return;
    auto& entry = it->second;
    entry.hovered = hovered;
    entry.timer.Stop();
    if (!hovered)
      entry.timer.Start(
          FROM_HERE, base::Milliseconds(entry.item->timeout_ms),
          base::BindOnce(&Toasts::Hide, base::Unretained(this), id));
  }
  void DismissComplete(const std::string& id, uint32_t revision) override {
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.item->revision != revision ||
        it->second.item->phase != Phase::kExiting)
      return;
    entries_.erase(it);
    if (entries_.empty())
      Remove();
    else
      Update();
  }
  struct Entry {
    mojom::ToastItemPtr item;
    base::OneShotTimer timer;
    bool hovered = false;
  };
  std::map<std::string, Entry> entries_;
  uint32_t revision_ = 0;
};
BEGIN_METADATA(Toasts)
END_METADATA

constexpr int kCmd = Event::kMetaKey;
constexpr int kShift = Event::kShiftKey;
constexpr int kAlt = Event::kAltKey;
constexpr int kCtrl = Event::kControlKey;
// Retain only window state while hidden. Each child owns a single WebContents.
class Host : public views::View,
#if BUILDFLAG(IS_LINUX)
             public aura::WindowObserver,
#endif
             public views::ViewTargeterDelegate,
             public views::FocusChangeListener,
             public views::WidgetObserver,
             public SidebarOverlayDelegate,
             public content::RenderWidgetHost::InputEventObserver,
             public content::RenderWidgetHostObserver,
             public content::WebContentsObserver {
  METADATA_HEADER(Host, views::View)
 public:
  explicit Host(BrowserView* view)
      : view_(view),
        sidebar_delegate_(window()->GetUnownedUserDataHost(), *this),
        panels(view, this) {
    SetID(kHost);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetLayoutManager(std::make_unique<views::FillLayout>());
    SetEventTargeter(std::make_unique<views::ViewTargeter>(this));
    focus_.Observe(view_->GetFocusManager());
    widget_.Observe(view_->GetWidget());
    changes.Init(prefs());
    changes.Add("open.view.enable_loading_indicator",
                base::BindRepeating(&Host::Progress, base::Unretained(this)));
    changes.Add("open.compact", base::BindRepeating(&Host::CompactChanged,
                                                    base::Unretained(this)));
    changes.Add("open.sidebar.on_right",
                base::BindRepeating(&Host::SidebarSideChanged,
                                    base::Unretained(this)));
    changes.Add(
        kShortcutConflictPref,
        base::BindRepeating(&Host::CancelOverride, base::Unretained(this)));
    compact = prefs()->GetBoolean("open.compact") &&
              !WindowSpaces::From(window()).little();
    width_saved = strip()->uncollapsed_width();
    if (compact)
      strip()->SetVisible(false);
  }
  ~Host() override { CancelKey(); }
#if BUILDFLAG(IS_LINUX)
  // Handle shortcuts before Views accelerators and WebContents diverge. The
  // command bar keeps focus in the native omnibox, outside the page.
  void AddedToWidget() override {
    auto* native = GetWidget()->GetNativeWindow();
    native_.Observe(native);
    native->AddPreTargetHandler(this, ui::EventTarget::Priority::kSystem);
  }
  void RemovedFromWidget() override { DetachInput(); }
  void OnWindowDestroying(aura::Window*) override { DetachInput(); }
  void DetachInput() {
    // Desktop Aura can destroy its native window before removing the views.
    if (native_.IsObserving()) {
      native_.GetSource()->RemovePreTargetHandler(this);
      native_.Reset();
    }
  }
  void OnKeyEvent(ui::KeyEvent* event) override {
    if (event->type() == ui::EventType::kKeyPressed && !event->is_char() &&
        active() && Key(input::NativeWebKeyboardEvent(*event))) {
      event->StopPropagation();
    }
  }
  void OnMouseEvent(ui::MouseEvent* event) override {
    if (event->type() != ui::EventType::kMousePressed &&
        event->type() != ui::EventType::kMouseMoved &&
        event->type() != ui::EventType::kMouseDragged)
      return;
    auto point = event->root_location();
    auto* native = GetWidget()->GetNativeWindow();
    aura::Window::ConvertPointToTarget(native->GetRootWindow(), native, &point);
    views::View::ConvertPointToTarget(GetWidget()->GetRootView(), view_, &point);
    OverlayPointer(view_, point, event->type() == ui::EventType::kMousePressed);
  }
  base::ScopedObservation<aura::Window, aura::WindowObserver> native_{this};
#endif
  void OnWidgetDestroying(views::Widget*) override { widget_.Reset(); }
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& bounds) override {
    if (!panels.Find("little") || widget->IsMaximized() ||
        widget->IsMinimized() || widget->IsFullscreen())
      return;
    prefs()->SetInteger("open.little.width", std::max(400, bounds.width()));
    prefs()->SetInteger("open.little.height", std::max(300, bounds.height()));
  }
  void OnWidgetActivationChanged(views::Widget*, bool active) override {
    if (!active)
      DismissOnBlur();
  }
  void DismissOnBlur() {
    if (!WindowSpaces::From(window()).urlbar_only())
      return;
    // Omnibox acceptance changes focus before the navigation commits.
    blur_.Start(FROM_HERE, base::TimeDelta(), this, &Host::CheckBlur);
  }
  void CheckBlur() {
    if (WindowSpaces::From(window()).urlbar_only() && web_contents() &&
        !web_contents()->GetController().GetPendingEntry() &&
        (!GetWidget()->IsActive() ||
         !view_->GetLocationBarView()->IsFocusWithin()))
      GetWidget()->Close();
  }
  void NewTab() override { RunAction(window(), "new-tab"); }
  void ToggleLibrary() override {
    DismissUrlbar();
    panels.ToggleLibrary("");
  }
  void DismissUrlbar() override {
    if (bar())
      CloseUrlbar(view_, true);
  }
  void OnFocusManagerDestroying(views::FocusManager*) override {
    focus_.Reset();
  }
  void OnDidChangeFocus(views::View* before, views::View* now) override {
    auto* field = view_->GetLocationBarView();
    if (field && field->Contains(before) && !field->Contains(now))
      DismissOnBlur();
    if (IsCompact(view_) && field &&
        field->Contains(before) != field->Contains(now))
      view_->InvalidateLayout();
  }
  bool DoesIntersectRect(const views::View*,
                         const gfx::Rect& rect) const override {
    return std::ranges::any_of(children(), [&](const auto& child) {
      return child->HitTestRect(rect);
    });
  }
  Window* window() const { return view_->browser(); }
  PrefService* prefs() const { return window()->GetProfile()->GetPrefs(); }
  VerticalTabStripRegionView* strip() const {
    return view_->vertical_tab_strip_region_view_for_testing();
  }
  tabs::TabInterface* active() const {
    return window()->GetTabStripModel()->GetActiveTab();
  }
  template <typename T>
  T* Find(int id) {
    return static_cast<T*>(GetViewByID(id));
  }
  Urlbar* bar() { return Find<Urlbar>(kHost + 1); }
  Drawer* drawer() { return Find<Drawer>(kHost + 2); }
  Toasts* toasts() { return Find<Toasts>(kHost + 3); }
  template <typename T>
  T* Add(int id, size_t position) {
    auto* surface = AddChildViewAt(std::make_unique<T>(view_), position);
    surface->SetID(id);
    surface->SetBoundsRect(GetLocalBounds());
    return surface;
  }
  void Toast(std::string id, std::string text, std::string keys) override {
    if (!toasts())
      Add<Toasts>(kHost + 3, children().size())
          ->Load(GURL("chrome://open-sidebar/overlays/toast/toast.html"));
    toasts()->Show(id, text, keys);
  }
  void SetToolbarHover(bool show) {
    if (toolbar_hover == show)
      return;
    toolbar_hover = show;
    if (show)
      toolbar_edge.Start(FROM_HERE, base::Milliseconds(75), this,
                         &Host::TrackToolbar);
    else
      toolbar_edge.Stop();
    view_->InvalidateLayout();
  }
  void TrackToolbar() {
    auto point = display::Screen::Get()->GetCursorScreenPoint();
    views::View::ConvertPointFromScreen(this, &point);
    if (!GetWidget()->IsActive() || view_->IsFullscreen() || point.x() < -7 ||
        point.x() > width() + 7 || point.y() < -100 ||
        point.y() >= view_->top_container()->height())
      SetToolbarHover(false);
  }
  void RemoveDrawer() {
    auto* panel = drawer();
    bool focused = panel->Contains(GetFocusManager()->GetFocusedView());
    auto removed = RemoveChildViewT(panel);
    if (focused && active())
      active()->GetContents()->Focus();
  }
  void CompactChanged() {
    bool value = prefs()->GetBoolean("open.compact") &&
                 !WindowSpaces::From(window()).little();
    if (compact == value)
      return;
    if (value)
      width_saved = strip()->uncollapsed_width();
    SetToolbarHover(false);
    compact = value;
    if (!value) {
      holds.clear();
      flash.Stop();
      outside.Stop();
      leave.Stop();
      if (drawer())
        RemoveDrawer();
    }
    strip()->SetVisible(!value);
    if (value)
      UpdateEmptyTab();
    view_->InvalidateLayout();
    view_->GetWidget()->LayoutRootViewIfNecessary();
  }
  void HoldDrawer(Hold reason, bool set) {
    if ((set && !IsCompact(view_)) || holds.contains(reason) == set)
      return;
    if (set)
      holds.insert(reason);
    else
      holds.erase(reason);
    if (!drawer())
      Add<Drawer>(kHost + 2, 0)->Open();
    drawer()->Update();
    if (reason == Hold::kHover) {
      if (!set) {
        outside.Stop();
        leave.Stop();
      } else
        outside.Start(FROM_HERE, base::Milliseconds(75), this,
                      &Host::TrackEdge);
    }
  }
  void SidebarSideChanged() {
    if (drawer())
      drawer()->Update();
  }
  int SidebarDistance(int x) const {
    return prefs()->GetBoolean("open.sidebar.on_right") ? width() - 1 - x : x;
  }
  bool WithinHoverEdge() {
    auto point = display::Screen::Get()->GetCursorScreenPoint();
    views::View::ConvertPointFromScreen(this, &point);
    const int x = SidebarDistance(point.x());
    return x < 0 && x >= -200 && point.y() >= -7 &&
           point.y() <= height() + 7;
  }
  void TrackEdge() {
    auto point = display::Screen::Get()->GetCursorScreenPoint();
    views::View::ConvertPointFromScreen(this, &point);
    const int x = SidebarDistance(point.x());
    if (x < -200 || x > width_saved + 12 || point.y() < -7 ||
        point.y() > height() + 7)
      Leave();
    else
      leave.Stop();
  }
  void Leave() {
    if (!leave.IsRunning())
      leave.Start(FROM_HERE, base::Milliseconds(150),
                  base::BindOnce(&Host::HoldDrawer, base::Unretained(this),
                                 Hold::kHover, false));
  }
  void Open(bool newtab) {
    if (panels.Find("library"))
      panels.Dismiss();
    if (bar()) {
      bool toggle = newtab && bar()->newtab();
      CloseUrlbar(view_, toggle);
      if (toggle)
        return;
    }
    auto value =
        newtab ? saved_query : base::UTF8ToUTF16(active()->GetURL().spec());
    AddChildViewAt(std::make_unique<Urlbar>(view_, newtab), drawer() ? 1 : 0)
        ->SetID(kHost + 1);
    bar()->SetBoundsRect(GetLocalBounds());
    bar()->Open(value);
  }
  void UpdateEmptyTab() {
    if (!IsCompact(view_) || !web_contents())
      return;
    const auto& url = web_contents()->GetVisibleURL();
    HoldDrawer(Hold::kEmptyTab, url == chrome::kChromeUINewTabURL ||
                                    url == chrome::kChromeUINewTabPageURL);
  }

  PageSurface* surface() { return Find<PageSurface>(kHost + 4); }
  PageSurface* EnsureSurface() {
    if (!surface()) {
      auto* page = Add<PageSurface>(kHost + 4, 0);
      page->Position();
      page->Load(GURL("chrome://open-sidebar/page.html"));
    }
    return surface();
  }
  base::OneShotTimer pending_progress;
  base::TimeTicks started_loading;
  void Progress() {
    bool loading = web_contents() && web_contents()->IsLoading() &&
                   !web_contents()->IsFullscreen() &&
                   prefs()->GetBoolean("open.view.enable_loading_indicator");
    if (!loading) {
      pending_progress.Stop();
      started_loading = {};
      if (surface())
        surface()->SetLoading(false, started_loading);
      return;
    }
    if (started_loading.is_null())
      started_loading = base::TimeTicks::Now();
    if (surface()) {
      pending_progress.Stop();
      surface()->SetLoading(true, started_loading);
    } else if (!pending_progress.IsRunning()) {
      // Avoid starting a WebUI renderer for loads that finish immediately.
      pending_progress.Start(FROM_HERE, base::Milliseconds(80),
                             base::BindOnce(
                                 [](Host* host) {
                                   host->EnsureSurface()->SetLoading(
                                       true, host->started_loading);
                                 },
                                 base::Unretained(this)));
    }
  }
  void DidStartLoading() override { Progress(); }
  void DidStopLoading() override { Progress(); }
  void PageChanged() {
    drag.Attach(web_contents());
    if (auto* page = surface(); page && page->HasShare())
      RemoveChildViewT(page);
    if (web_contents() && !window()->GetProfile()->IsOffTheRecord()) {
      const auto& url = web_contents()->GetLastCommittedURL();
      auto link = ParseShareURL(*prefs(), url);
      if (link.is_dict() && *link.GetDict().FindString("type") == "boost")
        ShowToast(view_, "boost-error", "Boost import is unavailable");
      else if (link.is_dict())
        EnsureSurface()->Preview(link.GetDict(), url);
    }
    Progress();
  }
  void PrimaryPageChanged(content::Page&) override {
    PageChanged();
    const auto& url = web_contents()->GetLastCommittedURL();
    if (WindowSpaces::From(window()).urlbar_only() && !url.is_empty() &&
        !url.IsAboutBlank() && url != chrome::kChromeUINewTabURL &&
        url != chrome::kChromeUINewTabPageURL)
      ExpandLittleWindow(window());
    if (auto* panel = panels.Find("little"))
      panel->Update();
    UpdateEmptyTab();
    CancelOverride();
  }
  void DidToggleFullscreenModeForTab(bool entered, bool) override {
    Progress();
    if (entered || !IsCompact(view_) ||
        !prefs()->GetBoolean("open.compact.flash") || !active() ||
        active()->IsSplit() || OpenTabData::From(active()).parent())
      return;
    HoldDrawer(Hold::kFlash, true);
    flash.Start(FROM_HERE, base::Milliseconds(800),
                base::BindOnce(&Host::HoldDrawer, base::Unretained(this),
                               Hold::kFlash, false));
  }
  void TabChanged(content::WebContents* contents) {
    pending_progress.Stop();
    started_loading = {};
    Observe(contents);
    if (!WindowSpaces::From(window()).calendar_anchor.empty())
      CalendarPanel(window(), "close");
    if (surface())
      RemoveChildViewT(surface());
    PageChanged();
    panels.TabChanged(contents);
    UpdateEmptyTab();
    saved_query.clear();
    if (bar())
      CloseUrlbar(view_, false);
    CancelOverride();
    CancelKey();
  }
  void CancelOverride() {
    blocked = nullptr;
    if (toasts())
      toasts()->Hide("shortcut-blocked");
  }

  std::string_view Policy(const Binding& binding) const {
    auto* value =
        prefs()->GetDict(kShortcutConflictPref).FindString(binding.action);
    return value && !binding.locked ? std::string_view(*value) : binding.policy;
  }
  bool Key(const input::NativeWebKeyboardEvent& event) {
    int code = event.windows_key_code;
    int mods = event.GetModifiers() & (kCmd | kShift | kCtrl | kAlt);
    if (code == ui::VKEY_ESCAPE && !mods && panels.Escape())
      return true;
    if (panels.Find("welcome"))
      return false;
    if (code == ui::VKEY_F && mods == kAlt &&
        !WindowSpaces::From(window()).little()) {
      DismissUrlbar();
      if (panels.Find("app-menu"))
        panels.Dismiss();
      else
        panels.Show("app-menu");
      return true;
    }
    if (bar() && bar()->Key(code, mods))
      return true;
    for (const auto& binding : RegisteredShortcuts()) {
      if (!binding.code || binding.code != code || binding.modifiers != mods)
        continue;
      if (bar()) {
        if (binding.action == "new-tab" || binding.action == "focusURLBar" ||
            binding.action == "focusURLBar2")
          return RunAction(window(), binding.action);
        // Leave text editing to the omnibox.
        return binding.action != "key_selectAll";
      }
      if (binding.action == "key_selectAll" &&
          !view_->GetActiveContentsWebView()->Contains(
              view_->GetFocusManager()->GetFocusedView()))
        return false;
      const auto policy = Policy(binding);
      const bool repeat = event.GetModifiers() & Event::kIsAutoRepeat;
      if (repeat && policy != "website")
        return true;
      if (pending) {
        queued.push_back(event);
        return true;
      }
      if (policy == "ask" && blocked == &binding &&
          base::TimeTicks::Now() < deadline) {
        CancelOverride();
        RunAction(window(), binding.action);
        return true;
      }
      auto* web = active()->GetContents();
      if (policy == "browser" ||
          !view_->GetActiveContentsWebView()->Contains(
              view_->GetFocusManager()->GetFocusedView()) ||
          !web->GetFocusedFrame()) {
        if (!repeat)
          RunAction(window(), binding.action);
        return true;
      }
      target = web->GetFocusedFrame()->GetRenderWidgetHost();
      if (!target)
        return false;
      pending = &binding;
      timestamp = event.TimeStamp();
      target->AddObserver(this);
      target->AddInputEventObserver(this);
      input::NativeWebKeyboardEvent page_key(event);
      page_key.skip_if_unhandled = true;
      timeout.Start(FROM_HERE, base::Seconds(5),
                    base::BindOnce(&Host::CancelKey, base::Unretained(this)));
      target->ForwardKeyboardEvent(page_key);
      return true;
    }
    return false;
  }
  void OnInputEventAck(const content::RenderWidgetHost&,
                       blink::mojom::InputEventResultSource,
                       blink::mojom::InputEventResultState result,
                       const Event& event) override {
    if (event.GetType() != Event::Type::kRawKeyDown ||
        event.TimeStamp() != timestamp)
      return;
    const auto& binding = *pending;
    // Detach the old widget before dispatch. An action can synchronously
    // switch tabs and cancel any outstanding acknowledgement.
    DetachKey();
    if (!bar() && active() && !(event.GetModifiers() & Event::kIsAutoRepeat)) {
      if (result != blink::mojom::InputEventResultState::kConsumed) {
        RunAction(window(), binding.action);
      } else if (Policy(binding) == "ask") {
        blocked = &binding;
        deadline = base::TimeTicks::Now() + base::Seconds(3);
        Toast("shortcut-blocked", std::string(" again to ") + binding.title,
              binding.Chord(true));
      }
    }
    while (!queued.empty() && !pending && active()) {
      auto key = std::move(queued.front());
      queued.pop_front();
      Key(key);
    }
    if (!pending)
      CompleteKeys(true);
  }
  void RenderWidgetHostDestroyed(content::RenderWidgetHost*) override {
    CancelKey();
  }
  void CancelKey() {
    if (!pending)
      return;
    DetachKey();
    CompleteKeys(false);
  }
  void DetachKey() {
    pending = nullptr;
    timeout.Stop();
    target->RemoveInputEventObserver(this);
    target->RemoveObserver(this);
    target = nullptr;
  }
  void CompleteKeys(bool ok) {
    queued.clear();
    auto callbacks = std::move(done);
    for (auto& callback : callbacks)
      std::move(callback).Run(ok);
  }

  raw_ptr<BrowserView> view_;
  WindowDrag drag{view_};
  ui::ScopedUnownedUserData<SidebarOverlayDelegate> sidebar_delegate_;
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver> widget_{this};
  base::OneShotTimer blur_;
  Panels panels;
  PrefChangeRegistrar changes;
  base::flat_set<ToolbarHold> toolbar_holds;
  base::RepeatingTimer toolbar_edge;
  int width_saved;
  bool compact;
  bool toolbar_hover = false;
  base::flat_set<Hold> holds;
  base::RepeatingTimer outside;
  base::OneShotTimer leave;
  base::OneShotTimer flash;
  std::u16string saved_query;
  base::OneShotTimer clear_query;
  raw_ptr<const Binding> pending = nullptr;
  raw_ptr<const Binding> blocked = nullptr;
  base::TimeTicks deadline;
  base::TimeTicks timestamp;
  raw_ptr<content::RenderWidgetHost> target = nullptr;
  base::OneShotTimer timeout;
  std::deque<input::NativeWebKeyboardEvent> queued;
  std::vector<base::OnceCallback<void(bool)>> done;
};
BEGIN_METADATA(Host)
END_METADATA

Host* Get(views::View* view) {
  // Pointer motion must not walk the whole BrowserView tree.
  for (const auto& child : base::Reversed(view->children())) {
    if (child->GetID() == kHost)
      return static_cast<Host*>(child.get());
  }
  return nullptr;
}
void Drawer::Update() {
  auto* host = Get(owner());
  if (page_)
    page_->Update(mojom::CompactOverlayModel::New(
        host->width_saved, owner()->IsVerticalTabStripCollapsed(),
        host->prefs()->GetBoolean("open.sidebar.on_right"),
        std::vector<Hold>(host->holds.begin(), host->holds.end())));
}
void Drawer::PrimaryMainFrameRenderProcessGone(base::TerminationStatus status) {
  auto* host = Get(owner());
  for (auto reason : {Hold::kPopup, Hold::kRenaming, Hold::kDragging})
    host->holds.erase(reason);
  FloatingView::PrimaryMainFrameRenderProcessGone(status);
}
void Drawer::SetHovered(bool value) {
  auto* host = Get(owner());
  if (value || !host->WithinHoverEdge())
    host->HoldDrawer(Hold::kHover, value);
}
void Drawer::SetHold(Hold reason, bool enabled) {
  if (reason == Hold::kPopup || reason == Hold::kRenaming ||
      reason == Hold::kDragging)
    Get(owner())->HoldDrawer(reason, enabled);
}
void Drawer::ToggleHeld() {
  auto* host = Get(owner());
  host->HoldDrawer(Hold::kUserShow, !host->holds.contains(Hold::kUserShow));
}
void Drawer::Dismiss() {
  auto* host = Get(owner());
  host->HoldDrawer(Hold::kUserShow, false);
  host->HoldDrawer(Hold::kHover, false);
}
void Drawer::Hidden() {
  auto* host = Get(owner());
  if (host->holds.empty())
    host->RemoveDrawer();
}
}  // namespace

PageSurface* GetPageSurface(BrowserView* view) {
  auto* host = Get(view);
  return host ? host->surface() : nullptr;
}
WindowDrag* GetWindowDrag(BrowserView* view) {
  auto* host = Get(view);
  return host ? &host->drag : nullptr;
}
Panels* GetPanels(Window* window) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* host = view ? Get(view) : nullptr;
  return host ? &host->panels : nullptr;
}

void PinPopover(BrowserView* view, bool pinned) {
  Get(view)->HoldDrawer(Hold::kPopup, pinned);
}

FrameMode GetFrameMode(views::View* view) {
  auto* host = Get(view);
  if (!host)
    return {};
  auto* prefs = host->prefs();
  return {prefs->GetBoolean("open.sidebar.on_right"),
          prefs->GetString("open.layout") != "single",
          WindowSpaces::From(host->window()).little(),
          host->panels.Find("welcome") != nullptr,
          WindowSpaces::From(host->window()).urlbar_only()};
}

void InstallOverlays(BrowserView* view) {
  auto* host = view->AddChildView(std::make_unique<Host>(view));
  host->TabChanged(view->browser()->GetTabStripModel()->GetActiveWebContents());
}
void LayoutOverlays(BrowserView* view) {
  if (auto* host = Get(view)) {
    host->SetBoundsRect(view->GetLocalBounds());
    if (host->surface())
      host->surface()->Position();
    if (host->drawer())
      host->drawer()->SetVisible(!view->IsFullscreen());
  }
}
void OverlayTabChanged(BrowserView* view, content::WebContents* contents) {
  if (auto* host = Get(view))
    host->TabChanged(contents);
}
bool ShowCompactToolbar(views::View* view) {
  auto* host = Get(view);
  return host->toolbar_hover || !host->toolbar_holds.empty() ||
         (!host->bar() && host->view_->GetLocationBarView()->IsFocusWithin());
}
bool IsCompact(views::View* view) {
  auto* host = Get(view);
  return host && host->compact && !host->view_->IsFullscreen() &&
         !WindowSpaces::From(host->window()).little();
}
void HoldToolbar(Window* window, ToolbarHold hold, bool show) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* host = view ? Get(view) : nullptr;
  if (!host)
    return;
  if (show)
    host->toolbar_holds.insert(hold);
  else
    host->toolbar_holds.erase(hold);
  if (IsCompact(view))
    view->InvalidateLayout();
}
views::WebView* VisibleSidebar(BrowserView* view) {
  auto* host = Get(view);
  if (IsCompact(view))
    return host->holds.empty() ? nullptr : host->drawer();
  return static_cast<views::WebView*>(view->GetViewByID(kSidebarViewId));
}
void ShowToast(BrowserView* view,
               std::string id,
               std::string message,
               std::string keys) {
  if (auto* host = Get(view))
    host->Toast(id, message, keys);
}
void FloatingSelection(Window* window) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* host = view ? Get(view) : nullptr;
  if (host && host->bar())
    host->bar()->Update();
}
bool FloatingEdit(Window* window) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* host = view ? Get(view) : nullptr;
  if (!host || !host->bar())
    return false;
  host->bar()->Edit();
  return true;
}
void CloseUrlbar(BrowserView* view, bool save) {
  auto* host = Get(view);
  auto* field = view->GetLocationBarView()->GetOmniboxView();
  host->saved_query.clear();
  if (save && host->bar()->newtab()) {
    host->saved_query = field->GetText();
    host->clear_query.Start(
        FROM_HERE, base::Seconds(45),
        base::BindOnce([](Host* host) { host->saved_query.clear(); },
                       base::Unretained(host)));
  }
  {
    auto removed = host->RemoveChildViewT(host->bar());
  }
  field->RevertAll();
  if (auto* tab = host->active())
    tab->GetContents()->Focus();
}
bool ImplementsAction(std::string_view id) {
  return id == "unload-all-other-spaces" || FindShortcut(id) ||
         Urlbar::Implements(id);
}
bool RunAction(Window* window, std::string_view id) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* host = Get(view);
  if (!host || !host->active())
    return false;
  auto* strip = window->GetTabStripModel();
  auto* active = strip->GetActiveTab();
  if (host->panels.Find("welcome"))
    return false;
  const bool little = WindowSpaces::From(window).little();
  if ((little || host->panels.Find("library")) &&
      (id == "toggle-sidebar" || id == "compact-mode-toggle" ||
       id == "compact-mode-show-sidebar"))
    return false;
  if (little && id == "glance-expand")
    return !AdoptLittleTabs(window, "").tabs.empty();
  if (little && (id.starts_with("split-view-") || id == "new-empty-split-view" ||
                 id == "glance-split"))
    return false;
  if (id == "key_preferences")
    return host->panels.Show("settings") != nullptr;
  if (id == "unload-all-other-spaces") {
    UnloadOtherSpaces(window);
    return true;
  }
  const auto* binding = FindShortcut(id);
  if (binding && binding->command)
    return chrome::ExecuteCommand(window, binding->command);
  if (id == "key_selectAll") {
    active->GetContents()->SelectAll();
    return true;
  }
  if (id.starts_with("space-switch-") && binding)
    return HandleSpaceShortcut(
        window, ui::Accelerator(static_cast<ui::KeyboardCode>(binding->code),
                                GetSpaceShortcutModifiers().select));
  if (id == "space-create")
    return Urlbar::Run(view, "new-space");
  if (id == "new-unsynced-window")
    return Urlbar::Run(view, "blank-window");
  if (id == "new-little-window" || id == "little-window") {
    return OpenLittleWindow(window->GetProfile(), GURL(),
                            OpenTabData::From(active).container()) != nullptr;
  }
  if (id == "library-toggle" || id == "library") {
    host->ToggleLibrary();
    return true;
  }
  if (id == "glance-expand" || id == "glance-split")
    return RunGlance(window, id == "glance-expand" ? GlanceCommand::kExpand
                                                   : GlanceCommand::kSplit);
  if (id == "close-all-unpinned-tabs") {
    CloseUnpinned(window);
    return true;
  }
  if (id == "split-view-unsplit") {
    if (!active->IsSplit())
      return false;
    strip->RemoveSplit(*active->GetSplit());
    return true;
  }
  if (id == "split-view-grid" || id == "split-view-horizontal" ||
      id == "split-view-vertical" || id == "new-empty-split-view") {
    Panes panes;
    for (auto* tab : *strip)
      if (tab->IsSelected())
        panes.push_back(tab);
    if (active->IsSplit())
      panes = SplitPanes(active);
    if (panes.size() == 1 || id == "new-empty-split-view") {
      if (active->IsPinned() || panes.size() >= 4 ||
          OpenTabData::From(active).parent())
        return false;
      chrome::NewTab(window, NewTabTypes::kNewTabCommand);
      panes.push_back(strip->GetActiveTab());
    }
    return CreateSplit(panes, id == "split-view-grid"         ? "grid"
                              : id == "split-view-horizontal" ? "hsep"
                                                              : "vsep")
        .empty();
  }
  if (id == "compact-mode-toggle")
    host->prefs()->SetBoolean("open.compact", !host->compact);
  else if (id == "compact-mode-show-sidebar") {
    if (!IsCompact(view))
      return false;
    host->HoldDrawer(Hold::kUserShow, !host->holds.contains(Hold::kUserShow));
  } else if (id == "new-tab" || id == "focusURLBar" || id == "focusURLBar2") {
    if (id == "new-tab" &&
        !host->prefs()->GetBoolean("open.urlbar.replace_newtab"))
      return chrome::ExecuteCommand(window, IDC_NEW_TAB);
    host->Open(id == "new-tab");
  } else if (id == "toggle-pin-tab") {
    return SetTabKind(host->active(), host->active()->IsPinned()
                                          ? TabKind::kNormal
                                          : TabKind::kPinned)
        .empty();
  } else
    return Urlbar::Run(view, id);
  return true;
}
bool OverlayKey(BrowserView* view, const input::NativeWebKeyboardEvent& key) {
  auto* host = Get(view);
  return host && host->active() && host->Key(key);
}
void OverlayPointer(BrowserView* view, gfx::Point point, bool pressed) {
  auto* host = Get(view);
  if (!host)
    return;
  if (pressed && host->panels.overlay() &&
      !host->panels.overlay()->HitTestPoint(point) &&
      !host->panels.Find("welcome"))
    host->panels.Dismiss();
  if (pressed && host->bar() && !host->bar()->HitTestPoint(point)) {
    // Sidebar tabs, menus and New Tab handle the click before dismissal.
    auto* sidebar = VisibleSidebar(view);
    auto local = point;
    if (sidebar)
      views::View::ConvertPointToTarget(view, sidebar, &local);
    if (!sidebar || !sidebar->IsDrawn() || !sidebar->HitTestPoint(local))
      CloseUrlbar(view, true);
  }
  if (!IsCompact(view))
    return;
  int edge = host->toolbar_hover ? view->top_container()->height() : 8;
  const int x = host->SidebarDistance(point.x());
  host->SetToolbarHover(point.y() >= 0 && point.y() < edge && x >= 8);
  if (x >= 0 && x < 6 && point.y() >= 0 &&
      point.y() < view->height())
    host->HoldDrawer(Hold::kHover, true);
}
void AfterShortcut(BrowserView* view, base::OnceCallback<void(bool)> done) {
  auto* host = Get(view);
  if (host && host->pending)
    host->done.push_back(std::move(done));
  else
    std::move(done).Run(true);
}
void ReadOverlays(BrowserView* view, base::DictValue& state) {
  auto* host = Get(view);
  if (!host) {
    state.Set("missing", base::ListValue().Append("compact"));
    return;
  }
  auto* sidebar = state.FindDict("sidebar");
  if (IsCompact(view)) {
    sidebar->Set("width", host->width_saved);
    sidebar->Set("visible", !host->holds.empty() && !view->IsFullscreen());
  }
  state.Set("compact",
            base::DictValue()
                .Set("enabled", IsCompact(view))
                .Set("sidebar_held", host->holds.contains(Hold::kUserShow)));
  if (host->bar())
    state.Set("urlbar", host->bar()->State());
  if (host->toasts())
    host->toasts()->Append(*state.FindList("toasts"));
}
}  // namespace open_desktop
