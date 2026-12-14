#include "open/overlays.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "base/containers/adapters.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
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
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/floating_view.h"
#include "open/tab_actions.h"
#include "open/urlbar.h"
#include "third_party/blink/public/mojom/input/input_event_result.mojom.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/display/screen.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_targeter.h"
#include "ui/views/widget/widget.h"

namespace open_desktop {

FloatingView::FloatingView(BrowserView* owner)
    : views::WebView(owner->browser()->GetProfile()), owner_(owner) {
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
        r->width <= 0 || r->height <= 0 || rects.size() > 8) {
      return;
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
    if (it == entries_.end())
      return;
    it->second.timer.Stop();
    it->second.item->phase = Phase::kExiting;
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
struct Binding {
  int code;
  int modifiers;
  const char* action;
  const char* title;
  const char* keys;
};
constexpr Binding kBindings[] = {
    {ui::VKEY_S, kCmd, "compact-mode-toggle", "Toggle Compact Mode", "Cmd+S"},
    {ui::VKEY_S, kCmd | kAlt, "compact-mode-show-sidebar",
     "Toggle Floating Sidebar", "Cmd+Option+S"},
    {ui::VKEY_D, kCmd | kShift, "toggle-pin-tab", "Pin Tab", "Cmd+Shift+D"},
};

// Retain only window state while hidden. Each child owns a single WebContents.
class Host : public views::View,
             public views::ViewTargeterDelegate,
             public content::RenderWidgetHost::InputEventObserver,
             public content::RenderWidgetHostObserver,
             public content::WebContentsObserver {
  METADATA_HEADER(Host, views::View)
 public:
  explicit Host(BrowserView* view) : view_(view) {
    SetID(kHost);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetLayoutManager(std::make_unique<views::FillLayout>());
    SetEventTargeter(std::make_unique<views::ViewTargeter>(this));
    compact = prefs()->GetBoolean("open.compact");
    width_saved = strip()->uncollapsed_width();
    if (compact)
      strip()->SetVisible(false);
  }
  ~Host() override { FinishKey(false); }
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
  void Toast(std::string id, std::string text, std::string keys) {
    if (!toasts())
      Add<Toasts>(kHost + 3, children().size())
          ->Load(GURL("chrome://open-sidebar/overlays/toast/toast.html"));
    toasts()->Show(id, text, keys);
  }
  void SetCompact(bool value) {
    if (value)
      width_saved = strip()->width();
    toolbar_hover = false;
    compact = value;
    prefs()->SetBoolean("open.compact", value);
    if (!value) {
      holds.clear();
      flash.Stop();
      outside.Stop();
      leave.Stop();
      if (drawer()) {
        auto removed = RemoveChildViewT(drawer());
      }
    }
    strip()->SetVisible(!value);
    if (value)
      UpdateEmptyTab();
    view_->InvalidateLayout();
    view_->GetWidget()->LayoutRootViewIfNecessary();
  }
  void HoldDrawer(Hold reason, bool set) {
    if (!compact || holds.contains(reason) == set)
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
  bool WithinHoverEdge() {
    auto point = display::Screen::Get()->GetCursorScreenPoint();
    views::View::ConvertPointFromScreen(this, &point);
    return point.x() < 0 && point.x() >= -200 && point.y() >= -7 &&
           point.y() <= height() + 7;
  }
  void TrackEdge() {
    auto point = display::Screen::Get()->GetCursorScreenPoint();
    views::View::ConvertPointFromScreen(this, &point);
    if (point.x() < -200 || point.x() > width_saved + 12 || point.y() < -7 ||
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
    if (!compact || !web_contents())
      return;
    const auto& url = web_contents()->GetVisibleURL();
    HoldDrawer(Hold::kEmptyTab, url == chrome::kChromeUINewTabURL ||
                                    url == chrome::kChromeUINewTabPageURL);
  }
  void PrimaryPageChanged(content::Page&) override {
    UpdateEmptyTab();
    CancelOverride();
  }
  void DidToggleFullscreenModeForTab(bool entered, bool) override {
    if (entered || !compact || !prefs()->GetBoolean("open.compact.flash") ||
        !active() || active()->IsSplit() ||
        OpenTabData::From(active()).parent())
      return;
    HoldDrawer(Hold::kFlash, true);
    flash.Start(FROM_HERE, base::Milliseconds(800),
                base::BindOnce(&Host::HoldDrawer, base::Unretained(this),
                               Hold::kFlash, false));
  }
  void TabChanged(content::WebContents* contents) {
    Observe(contents);
    UpdateEmptyTab();
    saved_query.clear();
    if (bar()) {
      auto removed = RemoveChildViewT(bar());
    }
    CancelOverride();
    FinishKey(false);
  }
  void CancelOverride() {
    blocked = nullptr;
    if (toasts())
      toasts()->Hide("shortcut-blocked");
  }

  bool Key(const input::NativeWebKeyboardEvent& event) {
    int code = event.windows_key_code;
    int mods = event.GetModifiers() & (kCmd | kShift | kCtrl | kAlt);
    if (mods == kCmd && (code == ui::VKEY_T || code == ui::VKEY_L)) {
      if (code == ui::VKEY_T &&
          !prefs()->GetBoolean("open.urlbar.replace_newtab"))
        return false;
      Open(code == ui::VKEY_T);
      return true;
    }
    if (bar() && bar()->Key(code, mods))
      return true;
    if (code == ui::VKEY_C &&
        (mods == (kCmd | kShift) || mods == (kCmd | kShift | kAlt)))
      return RunAction(window(),
                       mods & kAlt ? "copy-url-markdown" : "copy-url");
    if (code == ui::VKEY_S && mods == (kCmd | kAlt | kShift))
      return chrome::ExecuteCommand(window(), IDC_SAVE_PAGE);
    for (const auto& binding : kBindings) {
      if (binding.code != code || binding.modifiers != mods)
        continue;
      const auto* policy = prefs()
                               ->GetDict("open.shortcut_conflicts")
                               .FindString(binding.action);
      if (event.GetModifiers() & Event::kIsAutoRepeat)
        return true;
      if (blocked == &binding && base::TimeTicks::Now() < deadline) {
        CancelOverride();
        RunAction(window(), binding.action);
        return true;
      }
      auto* web = active()->GetContents();
      if ((policy && *policy == "browser") ||
          !view_->GetActiveContentsWebView()->Contains(
              view_->GetFocusManager()->GetFocusedView()) ||
          !web->GetFocusedFrame()) {
        RunAction(window(), binding.action);
        return true;
      }
      if (pending)
        return true;
      pending = &binding;
      timestamp = event.TimeStamp();
      target = web->GetFocusedFrame()->GetRenderWidgetHost();
      target->AddObserver(this);
      target->AddInputEventObserver(this);
      input::NativeWebKeyboardEvent page_key(event);
      page_key.skip_if_unhandled = true;
      timeout.Start(
          FROM_HERE, base::Seconds(5),
          base::BindOnce(&Host::FinishKey, base::Unretained(this), false));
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
    const auto* policy =
        prefs()->GetDict("open.shortcut_conflicts").FindString(binding.action);
    if (result != blink::mojom::InputEventResultState::kConsumed) {
      RunAction(window(), binding.action);
    } else if (!policy || *policy == "ask") {
      blocked = &binding;
      deadline = base::TimeTicks::Now() + base::Seconds(3);
      Toast("shortcut-blocked", std::string(" again to ") + binding.title,
            binding.keys);
    }
    FinishKey(true);
  }
  void RenderWidgetHostDestroyed(content::RenderWidgetHost*) override {
    FinishKey(false);
  }
  void FinishKey(bool ok) {
    if (!pending)
      return;
    pending = nullptr;
    timeout.Stop();
    target->RemoveInputEventObserver(this);
    target->RemoveObserver(this);
    target = nullptr;
    if (done)
      std::move(done).Run(ok);
  }

  raw_ptr<BrowserView> view_;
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
  base::OnceCallback<void(bool)> done;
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
        std::vector<Hold>(host->holds.begin(), host->holds.end())));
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
  if (Get(owner())->holds.empty())
    Remove();
}
}  // namespace

void InstallOverlays(BrowserView* view) {
  auto* host = view->AddChildView(std::make_unique<Host>(view));
  host->TabChanged(view->browser()->GetTabStripModel()->GetActiveWebContents());
}
void LayoutOverlays(BrowserView* view) {
  if (auto* host = Get(view))
    host->SetBoundsRect(view->GetLocalBounds());
}
void OverlayTabChanged(BrowserView* view, content::WebContents* contents) {
  if (auto* host = Get(view))
    host->TabChanged(contents);
}
bool ShowCompactToolbar(views::View* view) {
  return Get(view)->toolbar_hover;
}
bool IsCompact(views::View* view) {
  auto* host = Get(view);
  return host && host->compact;
}
void ShowToast(BrowserView* view,
               std::string id,
               std::string message,
               std::string keys) {
  Get(view)->Toast(id, message, keys);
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
  host->active()->GetContents()->Focus();
}
bool RunAction(Window* window, std::string_view id) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* host = Get(view);
  if (!host || !host->active())
    return false;
  if (id == "compact-mode-toggle")
    host->SetCompact(!host->compact);
  else if (id == "compact-mode-show-sidebar") {
    if (!host->compact)
      return false;
    host->HoldDrawer(Hold::kUserShow, !host->holds.contains(Hold::kUserShow));
  } else if (id == "new-tab" || id == "focusURLBar") {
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
  if (pressed && host->bar() && !host->bar()->HitTestPoint(point))
    CloseUrlbar(view, true);
  if (host->compact) {
    int edge = host->toolbar_hover ? view->top_container()->height() : 8;
    bool show = point.y() >= 0 && point.y() < edge && point.x() >= 8;
    if (show != host->toolbar_hover) {
      host->toolbar_hover = show;
      view->InvalidateLayout();
    }
  }
  if (host->compact && point.x() >= 0 && point.x() < 6 && point.y() >= 0 &&
      point.y() < view->height())
    host->HoldDrawer(Hold::kHover, true);
}
void AfterShortcut(BrowserView* view, base::OnceCallback<void(bool)> done) {
  auto* host = Get(view);
  if (host && host->pending)
    host->done = std::move(done);
  else
    std::move(done).Run(true);
}
void ReadOverlays(BrowserView* view, base::DictValue& state) {
  auto* host = Get(view);
  if (!host)
    return;
  auto* sidebar = state.FindDict("sidebar");
  if (host->compact) {
    sidebar->Set("width", host->width_saved);
    sidebar->Set("visible", !host->holds.empty());
  }
  state.Set("compact",
            base::DictValue()
                .Set("enabled", host->compact)
                .Set("sidebar_held", host->holds.contains(Hold::kUserShow)));
  if (host->bar())
    state.Set("urlbar", host->bar()->State());
  if (host->toasts())
    host->toasts()->Append(*state.FindList("toasts"));
}
}  // namespace open_desktop
