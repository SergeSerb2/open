#include "open/overlays.h"
#include "open/download_bubble.h"
#include "open/page_surface.h"
#include "open/share.h"
#include "open/sidebar_reveal.h"
#include "open/site_control.h"
#include "open/window_drag.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <tuple>
#include <utility>

#include "base/command_line.h"
#include "base/no_destructor.h"
#include "base/containers/adapters.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/models/image_model.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_delegate.h"
#include "ui/message_center/public/cpp/notification_types.h"
#include "ui/message_center/public/cpp/notifier_id.h"
#include "ui/views/view_utils.h"
#include "ui/views/controls/label.h"
#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/timer/timer.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/download/bubble/download_bubble_ui_controller.h"
#include "chrome/browser/download/offline_item_utils.h"
#include "chrome/browser/notifications/notification_display_service.h"
#include "chrome/browser/notifications/notification_display_service_factory.h"
#include "chrome/browser/notifications/notification_handler.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/views/download/bubble/download_bubble_contents_view.h"
#include "chrome/browser/ui/views/download/bubble/download_toolbar_ui_controller.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/common/webui_url_constants.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "open/archive.h"
#include "open/basics.h"
#include "open/chrome_views.h"
#include "open/floating_view.h"
#include "open/little_window.h"
#include "open/menu_bar.h"
#include "open/pages.h"
#include "open/panels.h"
#include "open/peek.h"
#include "open/peek_stack.h"
#include "open/shortcuts.h"
#include "open/space_color_picker.h"
#include "open/space_routing.h"
#include "open/start_page.h"
#include "open/surfaces.h"
#include "open/tab_actions.h"
#include "open/tab_drag.h"
#include "open/translate/bar_overlay.h"
#include "open/translate/config.h"
#include "open/urlbar.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom.h"
#include "third_party/blink/public/mojom/input/input_event_result.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/menu_label_accelerator_util.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/hit_test.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/list_selection_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/view_targeter.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

#if defined(USE_AURA)
#include "ui/aura/window.h"
#include "ui/aura/window_observer.h"
#include "ui/events/event_target.h"
#endif

namespace open_desktop {

FloatingView::FloatingView(BrowserView* owner)
    : FloatingView(owner->browser()->GetProfile(), owner) {}

FloatingView::FloatingView(Profile* profile, BrowserView* owner)
    : OverlaySurface(profile), owner_(owner) {
  SetEventTargeter(std::make_unique<views::ViewTargeter>(this));
}

FloatingView::~FloatingView() = default;

BrowserWindowInterface* FloatingView::window() const {
  return owner_->browser();
}

bool FloatingView::DoesIntersectRect(const views::View*,
                                     const gfx::Rect& rect) const {
  return !concealed() && std::ranges::any_of(rects_, [&](const auto& r) {
    return r.Intersects(gfx::RectF(rect));
  });
}

std::optional<std::vector<gfx::RectF>> FloatingView::InputRects() const {
  return rects_;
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
  SyncInput();
  Reveal();
}

void FloatingView::Remove() {
  auto removed = parent()->RemoveChildViewT(this);
}

BEGIN_METADATA(FloatingView)
END_METADATA

namespace {
using Hold = SidebarReveal::Hold;
using Event = blink::WebInputEvent;
using Phase = mojom::ToastPhase;
using Window = BrowserWindowInterface;
constexpr int kHost = 819503;

// Returning focus is valid only until another browser window takes focus.
uint64_t browser_activation = 0;

using ToastBase = FloatingPage<mojom::ToastHandler, mojom::ToastPage>;
class Toasts : public ToastBase {
  METADATA_HEADER(Toasts, FloatingView)
 public:
  explicit Toasts(BrowserView* owner) : ToastBase(owner) {}
  void Show(std::string id,
            std::string message,
            std::string keys,
            base::OnceClosure undo = {},
            int undo_ms = 5000) {
    auto& entry = entries_[id];
    entry.undo = std::move(undo);
    auto item = mojom::ToastItem::New();
    item->id = id;
    item->can_undo = !entry.undo.is_null();
    item->timeout_ms = item->can_undo ? undo_ms : 3000;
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
      if (entry.item->phase == Phase::kExiting)
        continue;
      auto toast =
          base::DictValue().Set("kind", id).Set("undo", entry.item->can_undo);
      for (const auto& segment : entry.item->segments) {
        if (segment->is_shortcut())
          toast.Set("shortcut", segment->get_shortcut());
        else
          toast.Set("text", segment->get_text());
      }
      list.Append(std::move(toast));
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
  void Undo(const std::string& id) override {
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.item->phase == Phase::kExiting ||
        !it->second.undo)
      return;
    auto undo = std::move(it->second.undo);
    Hide(id);
    std::move(undo).Run();
  }
  struct Entry {
    mojom::ToastItemPtr item;
    base::OnceClosure undo;
    base::OneShotTimer timer;
    bool hovered = false;
  };
  std::map<std::string, Entry> entries_;
  uint32_t revision_ = 0;
};
BEGIN_METADATA(Toasts)
END_METADATA

using MenuItems = std::vector<mojom::ContextMenuItemPtr>;

// One menu of the operating system: an NSMenu on macOS, a Views menu
// elsewhere. The model stays alive until the choice has run.
class NativeMenu : public ui::SimpleMenuModel::Delegate {
 public:
  using Done = base::OnceCallback<void(const std::string& id)>;

  NativeMenu(const MenuItems& items, Done done) : done_(std::move(done)) {
    Build(items);
  }

  // On macOS this returns after the menu closes. The caller can be gone.
  void Run(views::Widget* parent,
           const gfx::Point& screen,
           base::RepeatingClosure closed) {
    runner_ = std::make_unique<views::MenuRunner>(
        models_.front().get(),
        views::MenuRunner::HAS_MNEMONICS | views::MenuRunner::CONTEXT_MENU,
        std::move(closed));
    runner_->RunMenuAt(parent, nullptr, gfx::Rect(screen, gfx::Size()),
                       views::MenuAnchorPosition::kTopLeft,
                       ui::mojom::MenuSourceType::kMouse);
  }
  bool IsRunning() const { return runner_ && runner_->IsRunning(); }
  void Cancel() { runner_->Cancel(); }

  // Selects an item through the model, as a click does.
  bool Choose(const std::string& id) {
    for (const auto& model : models_) {
      for (size_t i = 0; i < model->GetItemCount(); ++i) {
        const auto type = model->GetTypeAt(i);
        if (type != ui::MenuModel::TYPE_SEPARATOR &&
            type != ui::MenuModel::TYPE_SUBMENU && model->IsEnabledAt(i) &&
            entries_[model->GetCommandIdAt(i)].id == id) {
          model->ActivatedAt(i);
          return true;
        }
      }
    }
    return false;
  }
  void Finish() {
    if (!chosen_.empty())
      std::move(done_).Run(chosen_);
  }
  base::ListValue Describe() const { return Describe(*models_.front()); }

 private:
  struct Entry {
    std::string id;
    std::string label;
    bool checked;
  };

  ui::SimpleMenuModel* Build(const MenuItems& items) {
    auto* model =
        models_.emplace_back(std::make_unique<ui::SimpleMenuModel>(this)).get();
    for (const auto& item : items) {
      if (item->kind == mojom::MenuItemKind::kSeparator) {
        model->AddSeparator(ui::NORMAL_SEPARATOR);
        continue;
      }
      const int command = static_cast<int>(entries_.size());
      entries_.push_back({item->id, item->label, item->checked});
      const auto label =
          ui::EscapeMenuLabelAmpersands(base::UTF8ToUTF16(item->label));
      if (item->kind == mojom::MenuItemKind::kSubmenu)
        model->AddSubMenu(command, label, Build(item->children));
      else if (item->kind == mojom::MenuItemKind::kCheck)
        model->AddCheckItem(command, label);
      else if (item->kind == mojom::MenuItemKind::kRadio)
        model->AddRadioItem(command, label, /*group_id=*/0);
      else
        model->AddItem(command, label);
      model->SetEnabledAt(model->GetItemCount() - 1, item->enabled);
    }
    return model;
  }
  base::ListValue Describe(const ui::MenuModel& model) const {
    base::ListValue out;
    bool separator_before = false;
    for (size_t i = 0; i < model.GetItemCount(); ++i) {
      const auto type = model.GetTypeAt(i);
      if (type == ui::MenuModel::TYPE_SEPARATOR) {
        separator_before = true;
        continue;
      }
      const auto& entry = entries_[model.GetCommandIdAt(i)];
      const bool submenu = type == ui::MenuModel::TYPE_SUBMENU;
      auto item = base::DictValue()
                      .Set("id", entry.id)
                      .Set("label", entry.label)
                      .Set("enabled", model.IsEnabledAt(i))
                      .Set("checked", model.IsItemCheckedAt(i))
                      .Set("submenu", submenu)
                      .Set("separator_before",
                           std::exchange(separator_before, false));
      if (submenu)
        item.Set("items", Describe(*model.GetSubmenuModelAt(i)));
      out.Append(std::move(item));
    }
    return out;
  }

  // ui::SimpleMenuModel::Delegate:
  bool IsCommandIdChecked(int command) const override {
    return entries_[command].checked;
  }
  void ExecuteCommand(int command, int) override {
    chosen_ = entries_[command].id;
  }

  Done done_;
  std::string chosen_;
  // Command ids index this list. Views reserves zero.
  std::vector<Entry> entries_{Entry()};
  // The first model is the root.
  std::vector<std::unique_ptr<ui::SimpleMenuModel>> models_;
  std::unique_ptr<views::MenuRunner> runner_;
};

// Menu actions such as opening a file need a user gesture. The menu took the
// click, so pass it on before the page hears the choice. Both calls use the
// frame's own pipe, which keeps them in this order.
void ReplyWithGesture(base::WeakPtr<content::WebContents> page,
                      NativeMenu::Done reply,
                      const std::string& id) {
  if (!page)
    return;
  // Right-click can leave native focus in the tab. showModal() selects the
  // sidebar input in the DOM but cannot move keyboard focus between WebContents.
  if (id == "folder-menu-rename" || id == "folder-menu-subfolder" ||
      id == "menu-new-folder" || id == "menu-new-rss-live-folder" ||
      id == "lf-edit-url") {
    page->Focus();
  }
  auto* frame = page->GetPrimaryMainFrame();
  frame->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kInteraction);
  frame->ExecuteJavaScriptInIsolatedWorld(
      u"0",
      base::BindOnce([](NativeMenu::Done reply, const std::string& id,
                        base::Value) { std::move(reply).Run(id); },
                     std::move(reply), id),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

std::vector<std::string> MenuTargetIds(Window* browser,
                                       tabs::TabInterface* tab) {
  const auto& tab_data = OpenTabData::From(tab);
  if (tab_data.kind() == TabKind::kEssential || tab_data.lock_tab() ||
      tab_data.parent()) {
    return {};
  }
  auto* strip = browser->GetTabStripModel();
  auto& spaces = WindowSpaces::From(browser);
  std::vector<std::string> ids;
  if (tab->GetBrowserWindowInterface() == browser && tab->IsSelected() &&
      strip->selection_model().size() > 1) {
    for (auto* t : SidebarTabs(browser)) {
      const auto& d = OpenTabData::From(t);
      if (t->GetBrowserWindowInterface() == browser && t->IsSelected() &&
          !d.parent() && !d.lock_tab() && d.kind() != TabKind::kEssential &&
          d.Visible(spaces)) {
        ids.push_back(OpenTabData::Id(t));
      }
    }
  }
  if (ids.empty()) {
    ids.push_back(OpenTabData::Id(tab));
  }
  return ids;
}

std::vector<Window*> OtherMoveWindows(Window* browser) {
  std::vector<Window*> windows;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation([&](Window* other) {
    if (other == browser || other->GetProfile() != browser->GetProfile() ||
        other->GetType() != Window::TYPE_NORMAL) {
      return true;
    }
    const auto& other_spaces = WindowSpaces::From(other);
    if (other_spaces.closing() || other_spaces.little() ||
        other_spaces.Locked(other_spaces.active())) {
      return true;
    }
    windows.push_back(other);
    return true;
  });
  return windows;
}

std::string WindowMenuLabel(Window* target) {
  if (auto* view = BrowserView::GetBrowserViewForBrowser(target)) {
    std::string title = base::UTF16ToUTF8(view->GetWindowTitle());
    if (!title.empty())
      return title;
  }
  auto& target_spaces = WindowSpaces::From(target);
  if (const auto* space = target_spaces.Find(target_spaces.active()))
    return space->name;
  return "Window";
}

std::string SpaceMenuLabel(const Space& space) {
  if (space.icon && !space.icon->empty())
    return *space.icon + " " + space.name;
  return space.name;
}

std::string FolderMenuLabel(const WindowSpaces& spaces, const Folder& folder) {
  std::vector<std::string> path;
  for (const Folder* cur = &folder; cur;
       cur = cur->parent ? spaces.FindFolder(*cur->parent) : nullptr) {
    path.push_back(cur->name);
  }
  std::ranges::reverse(path);
  return base::JoinString(path, " / ");
}

void MoveTargetsToSpace(Window* owner_win,
                        const Space& space,
                        const std::vector<std::string>& target_ids) {
  auto* profile = owner_win->GetProfile();
  std::vector<std::string> pinned_ids;
  std::vector<std::string> normal_ids;
  base::flat_set<split_tabs::SplitTabId> seen_splits;
  for (const auto& tid : target_ids) {
    auto* t = OpenTabData::Find(profile, tid);
    if (!t)
      continue;
    if (t->IsSplit() && !seen_splits.insert(*t->GetSplit()).second)
      continue;
    const auto& d = OpenTabData::From(t);
    if (d.kind() == TabKind::kEssential || d.lock_tab() || d.parent() ||
        d.space() == space.id) {
      continue;
    }
    if (d.kind() == TabKind::kPinned)
      pinned_ids.push_back(tid);
    else
      normal_ids.push_back(tid);
  }
  if (!pinned_ids.empty()) {
    MoveItems(owner_win, pinned_ids,
              {.section = TabKind::kPinned, .space = space.id});
  }
  if (!normal_ids.empty()) {
    MoveItems(owner_win, normal_ids,
              {.section = TabKind::kNormal, .space = space.id});
  }
}

void RunTabMenuItem(BrowserView* browser_view,
                    const std::string& tab_id,
                    const std::vector<std::string>& target_ids,
                    const std::string& id) {
  auto* browser = browser_view->browser();
  auto* tab = OpenTabData::Find(browser->GetProfile(), tab_id);
  if (!tab)
    return;
  auto* strip = browser->GetTabStripModel();
  auto* owner_win = tab->GetBrowserWindowInterface();
  if (!owner_win)
    return;
  auto* owner_strip = owner_win->GetTabStripModel();
  auto& spaces = WindowSpaces::From(browser);
  auto& owner_spaces = WindowSpaces::From(owner_win);
  auto* contents = tab->GetContents();
  const int owner_index = owner_strip->GetIndexOfTab(tab);

  if (id == "new-tab-below") {
    auto space_guard = spaces.SetInsertionSpace(spaces.active());
    chrome::NewTab(browser, NewTabTypes::kNewTabCommand);
  } else if (id == "folder-new" || id == "change-label") {
    BeginTabEdit(browser_view, tab, id == "folder-new");
  } else if (id == "calendar-pill" && CalendarAnchor(tab)) {
    SetCalendarPill(tab, !CalendarPill(tab));
  } else if (id == "folder-remove") {
    MoveTabToFolder(tab, nullptr);
  } else if (id.starts_with("folder-move:")) {
    if (const auto* folder = spaces.FindFolder(id.substr(12));
        folder && !folder->is_live_folder && folder->space == spaces.active()) {
      std::vector<std::string> ids;
      for (const auto& tid : target_ids) {
        auto* t = OpenTabData::Find(browser->GetProfile(), tid);
        if (!t || t->IsSplit())
          continue;
        const auto& d = OpenTabData::From(t);
        if (d.kind() == TabKind::kEssential || d.lock_tab() || d.parent() ||
            d.space() != folder->space) {
          continue;
        }
        ids.push_back(tid);
      }
      if (!ids.empty()) {
        MoveItems(browser, ids,
                  {.section = TabKind::kPinned,
                   .space = folder->space,
                   .folder = folder->id});
      }
    }
  } else if (id == "split-add") {
    if (owner_win != browser) {
      ActivateInWindow(browser, tab);
      owner_win = browser;
      owner_strip = strip;
    }
    if (!tab->IsSplit() &&
        OpenTabData::From(tab).kind() != TabKind::kEssential &&
        !OpenTabData::From(tab).parent()) {
      Panes panes;
      if (tab->IsSelected() && strip->selection_model().size() > 1) {
        for (auto* t : *strip) {
          if (t->IsSelected() && !OpenTabData::From(t).parent() &&
              OpenTabData::From(t).kind() != TabKind::kEssential) {
            panes.push_back(t);
          }
        }
      }
      if (panes.size() < 2) {
        if (SplitWithNewTab({tab}, "vsep").empty())
          RecordMove(browser->GetProfile(), kMoveSplit);
      }
      if (panes.size() >= 2) {
        RecordMove(browser->GetProfile(), kMoveSplit);
        CreateSplit(std::move(panes), "vsep");
      }
    }
  } else if (id == "split-separate") {
    if (tab->IsSplit())
      Unsplit(owner_strip, *tab->GetSplit());
  } else if (id == "reload") {
    contents->GetController().Reload(content::ReloadType::NORMAL, true);
  } else if (id == "mute") {
    contents->SetAudioMuted(!contents->IsAudioMuted());
  } else if (id == "add-essential") {
    if (owner_win != browser)
      ActivateInWindow(browser, tab);
    SetTabKind(tab, TabKind::kEssential);
  } else if (id == "remove-essential") {
    if (owner_win != browser)
      ActivateInWindow(browser, tab);
    SetTabKind(tab, TabKind::kNormal);
  } else if (id == "move-pinned" || id == "pin") {
    if (owner_win != browser)
      ActivateInWindow(browser, tab);
    SetTabKind(tab, TabKind::kPinned);
  } else if (id == "unpin") {
    if (owner_win != browser)
      ActivateInWindow(browser, tab);
    SetTabKind(tab, TabKind::kNormal);
  } else if (id == "unload") {
    UnloadTab(tab);
  } else if (id == "duplicate") {
    if (owner_index != TabStripModel::kNoTab) {
      chrome::DuplicateTabAt(owner_win, owner_index);
    }
  } else if (id == "bookmark") {
    ActivateInWindow(browser, tab);
    chrome::ExecuteCommand(browser, IDC_BOOKMARK_THIS_TAB);
  } else if (id == "move-new-window") {
    if (auto* created = chrome::OpenEmptyWindow(browser->GetProfile(), false)) {
      auto* created_strip = created->GetTabStripModel();
      const auto blank = created_strip->GetActiveTab()->GetHandle();
      base::flat_set<split_tabs::SplitTabId> moved_splits;
      for (const auto& tid : target_ids) {
        auto* t = OpenTabData::Find(browser->GetProfile(), tid);
        if (!t)
          continue;
        if (t->IsSplit() && !moved_splits.insert(*t->GetSplit()).second)
          continue;
        ActivateInWindow(created, t, /*exchange_active=*/false);
      }
      // The new tab page of an extension can stay behind and has no use. The
      // window removes its own blank.
      if (auto* unused = blank.Get();
          unused && created_strip->count() > 1 &&
          created_strip->GetIndexOfTab(unused) != TabStripModel::kNoTab &&
          !OpenTabData::From(unused).lock_tab())
        created_strip->CloseTab(blank, CLOSE_NONE);
      // The window that had the tab can be another one than the window of the
      // menu. With no other tab it has nothing to go back to.
      if (owner_strip->count() == 1 &&
          OpenTabData::From(owner_strip->GetActiveTab()).lock_tab())
        ShowStart(owner_win);
    }
  } else if (id.starts_with("move-window:")) {
    int target_session = 0;
    if (base::StringToInt(id.substr(12), &target_session)) {
      Window* target_win = nullptr;
      for (auto* other : OtherMoveWindows(browser)) {
        if (other->GetSessionID().id() == target_session) {
          target_win = other;
          break;
        }
      }
      if (target_win) {
        auto& target_spaces = WindowSpaces::From(target_win);
        if (const auto* dest_space = target_spaces.Find(target_spaces.active());
            dest_space && !target_spaces.Locked(dest_space->id)) {
          const auto peers = target_spaces.Peers(target_win);
          const bool same_sidebar = std::ranges::contains(peers, owner_win);
          if (same_sidebar) {
            MoveTargetsToSpace(owner_win, *dest_space, target_ids);
          }
          base::flat_set<split_tabs::SplitTabId> moved_splits;
          for (const auto& tid : target_ids) {
            auto* t = OpenTabData::Find(browser->GetProfile(), tid);
            if (!t)
              continue;
            if (t->IsSplit() && !moved_splits.insert(*t->GetSplit()).second)
              continue;
            if (t->GetBrowserWindowInterface() == target_win)
              continue;
            if (same_sidebar) {
              ActivateInWindow(target_win, t, /*exchange_active=*/false);
            } else {
              TakeTab(target_win, t, *dest_space);
            }
          }
          if (same_sidebar && owner_strip->count() == 1 &&
              OpenTabData::From(owner_strip->GetActiveTab()).lock_tab()) {
            ShowStart(owner_win);
          }
          target_win->GetWindow()->Activate();
        }
      }
    }
  } else if (id.starts_with("move-space:")) {
    if (const auto* space = owner_spaces.Find(id.substr(11));
        space && !owner_spaces.Locked(space->id)) {
      MoveTargetsToSpace(owner_win, *space, target_ids);
    }
  } else if (id == "share-copy-url" || id == "share-copy-md") {
    const auto url_u16 = base::UTF8ToUTF16(tab->GetURL().spec());
    const auto text =
        id == "share-copy-md"
            ? u"[" + tab->GetTitle() + u"](" + url_u16 + u")"
            : url_u16;
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteText(text);
    ShowToast(browser_view, "copy-url", "Current URL Copied!", "");
  } else if (id.starts_with("container:")) {
    const std::string cid = id.substr(10);
    NavigateParams params(browser, tab->GetURL(), ui::PAGE_TRANSITION_LINK);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.open_container = cid;
    Navigate(&params);
  } else if (id == "select-all") {
    ui::ListSelectionModel model;
    model.SetSelectedIndex(strip->active_index());
    for (auto* t : *strip) {
      if (!OpenTabData::From(t).parent() &&
          OpenTabData::From(t).Visible(spaces)) {
        int idx = strip->GetIndexOfTab(t);
        if (idx != TabStripModel::kNoTab) {
          model.AddIndexToSelection(idx);
        }
      }
    }
    strip->SetSelectionFromModel(std::move(model));
    spaces.NotifyChanged();
  } else if (id == "close") {
    const bool single_split =
        tab->IsSplit() &&
        strip->selection_model().size() == SplitPanes(tab).size();
    if (target_ids.size() <= 1 || single_split) {
      CloseTab(tab);
    } else {
      std::vector<tabs::TabHandle> handles;
      for (const auto& tid : target_ids) {
        if (auto* t = OpenTabData::Find(browser->GetProfile(), tid)) {
          const auto& d = OpenTabData::From(t);
          if (!d.lock_tab() && !d.Locked(spaces) &&
              d.kind() != TabKind::kEssential) {
            handles.push_back(t->GetHandle());
          }
        }
      }
      auto weak_browser = browser->GetWeakPtr();
      base::flat_set<split_tabs::SplitTabId> handled_pinned_splits;
      for (auto handle : handles) {
        if (!weak_browser)
          break;
        auto* t = handle.Get();
        if (!t)
          continue;
        if (t->IsPinned() && !OpenTabData::From(t).live_folder_item_id()) {
          if (t->IsSplit() &&
              !handled_pinned_splits.insert(*t->GetSplit()).second) {
            continue;
          }
          if (HandlePinnedClose(t))
            continue;
        }
        t->GetBrowserWindowInterface()->GetTabStripModel()->CloseTab(
            handle, CLOSE_USER_GESTURE | CLOSE_CREATE_HISTORICAL_TAB);
      }
    }
  } else if (id == "close-duplicates") {
    const GURL target_url = tab->GetURL();
    std::vector<tabs::TabInterface*> dups;
    for (auto* t : SidebarTabs(browser)) {
      if (t != tab && !t->IsPinned() && !OpenTabData::From(t).parent() &&
          OpenTabData::From(t).Visible(spaces) && t->GetURL() == target_url) {
        dups.push_back(t);
      }
    }
    for (auto* t : dups)
      CloseTab(t);
  } else if (id == "close-above" || id == "close-below" ||
             id == "close-others") {
    bool seen_self = false;
    std::vector<tabs::TabInterface*> victims;
    for (auto* t : SidebarTabs(browser)) {
      if (t == tab) {
        seen_self = true;
        continue;
      }
      if (t->IsPinned() || OpenTabData::From(t).parent() ||
          !OpenTabData::From(t).Visible(spaces)) {
        continue;
      }
      if (id == "close-others" || (id == "close-above" && !seen_self) ||
          (id == "close-below" && seen_self)) {
        victims.push_back(t);
      }
    }
    for (auto* t : victims)
      CloseTab(t);
  } else if (id == "reopen-closed") {
    chrome::ExecuteCommand(browser, IDC_RESTORE_TAB);
  } else if (id == "reset-pinned") {
    if (tab->IsPinned()) {
      if (owner_win != browser)
        ActivateInWindow(browser, tab);
      ResetPin(tab, false);
    }
  }
}

mojom::ContextMenuItemPtr ActionItem(std::string id,
                                     std::string label,
                                     bool enabled = true) {
  return mojom::ContextMenuItem::New(std::move(id),
                                     mojom::MenuItemKind::kAction,
                                     std::move(label), enabled,
                                     /*checked=*/false, MenuItems());
}

mojom::ContextMenuItemPtr Sep() {
  return mojom::ContextMenuItem::New("", mojom::MenuItemKind::kSeparator, "",
                                     /*enabled=*/false, /*checked=*/false,
                                     MenuItems());
}

mojom::ContextMenuItemPtr SubmenuItem(std::string id,
                                      std::string label,
                                      MenuItems children) {
  return mojom::ContextMenuItem::New(
      std::move(id), mojom::MenuItemKind::kSubmenu, std::move(label),
      /*enabled=*/true, /*checked=*/false, std::move(children));
}

MenuItems TabMenuItems(Window* browser, tabs::TabInterface* tab) {
  auto& spaces = WindowSpaces::From(browser);
  const auto& data = OpenTabData::From(tab);
  const bool essential = data.kind() == TabKind::kEssential;
  const bool pinned = data.kind() == TabKind::kPinned;
  const bool is_split = tab->IsSplit();
  const bool otr = browser->GetProfile()->IsOffTheRecord();
  const bool loaded =
      is_split ? std::ranges::any_of(SplitPanes(tab), [](auto* pane) {
                   return pane->GetContents()
                       ->GetPrimaryMainFrame()
                       ->IsRenderFrameLive();
                 })
               : tab->GetContents()->GetPrimaryMainFrame()->IsRenderFrameLive();

  int essentials_count = 0;
  int duplicate_count = 0;
  const GURL tab_url = tab->GetURL();
  const auto* active_space = spaces.Find(spaces.active());
  for (auto* t : SidebarTabs(browser)) {
    const auto& td = OpenTabData::From(t);
    if (td.kind() == TabKind::kEssential &&
        (!t->IsSplit() || SplitPanes(t).front() == t) &&
        (!spaces.separate_essentials() ||
         (active_space && td.container() == active_space->container))) {
      ++essentials_count;
    }
    if (t != tab && !t->IsPinned() && td.Visible(spaces) &&
        t->GetURL() == tab_url) {
      ++duplicate_count;
    }
  }

  MenuItems items;
  auto add_sep = [&]() {
    if (!items.empty() &&
        items.back()->kind != mojom::MenuItemKind::kSeparator) {
      items.push_back(Sep());
    }
  };

  const auto targets = MenuTargetIds(browser, tab);
  // Section 1: New Tab Below / Pin to Folder / Split View
  items.push_back(ActionItem("new-tab-below", "New Tab Below"));
  if (!essential && !is_split && !otr && !spaces.Locked(spaces.active())) {
    MenuItems folder_items;
    const auto current_folder = data.folder();
    bool has_folder = false;
    for (const auto& f : spaces.folders()) {
      if (f.space != spaces.active() || f.is_live_folder)
        continue;
      if (targets.size() <= 1 && current_folder && *current_folder == f.id)
        continue;
      folder_items.push_back(
          ActionItem("folder-move:" + f.id, FolderMenuLabel(spaces, f)));
      has_folder = true;
    }
    if (has_folder)
      folder_items.push_back(Sep());
    folder_items.push_back(ActionItem("folder-new", "New Folder\xE2\x80\xA6"));
    if (current_folder) {
      folder_items.push_back(Sep());
      folder_items.push_back(ActionItem("folder-remove", "Remove from Folder"));
    }
    items.push_back(
        SubmenuItem("pin-to-folder", "Pin to Folder", std::move(folder_items)));
  }
  if (is_split) {
    items.push_back(ActionItem("split-separate", "Separate Tab from Split"));
  } else if (!essential) {
    items.push_back(ActionItem("split-add", "Add Split View..."));
  }

  add_sep();

  // Section 2: Reload / Mute / Essentials
  items.push_back(ActionItem("reload", "Reload Tab"));
  const bool muted = tab->GetContents()->IsAudioMuted();
  items.push_back(ActionItem("mute", muted ? "Unmute Tab" : "Mute Tab"));
  if (essential) {
    items.push_back(ActionItem("remove-essential", "Remove from Essentials"));
    items.push_back(ActionItem("move-pinned", "Move to Pinned Tabs"));
  } else if (!otr) {
    // Cocoa menus have no secondary text, so the count is part of the label.
    items.push_back(ActionItem("add-essential",
                               "Add to Essentials (" +
                                   base::NumberToString(essentials_count) +
                                   " / 12)",
                               essentials_count < 12));
  }

  add_sep();

  // Section 3: Change Label / Calendar Countdown
  if (!essential && browser->GetProfile()->GetPrefs()->GetBoolean(
                        "open.tabs.rename_tabs")) {
    items.push_back(ActionItem("change-label", "Change Label\xE2\x80\xA6"));
  }
  if (essential && CalendarAnchor(tab)) {
    items.push_back(ActionItem("calendar-pill", CalendarPill(tab)
                                                    ? "Hide Countdown"
                                                    : "Show Countdown"));
  }

  add_sep();

  // Section 4: Pin / Unload / Duplicate
  if (!essential) {
    items.push_back(ActionItem(pinned ? "unpin" : "pin",
                               pinned ? "Unpin Tab" : "Pin Tab", !otr));
  }
  items.push_back(ActionItem("unload", "Unload Tab", loaded));
  items.push_back(ActionItem("duplicate", "Duplicate Tab"));

  add_sep();

  // Section 5: Bookmark / Move Tab / Share / Containers / Select All
  items.push_back(ActionItem("bookmark", "Bookmark Tab\xE2\x80\xA6"));
  if (!essential && !targets.empty()) {
    MenuItems move_items;
    if (!otr) {
      for (const auto& s : spaces.all()) {
        if (s.id == spaces.active() || spaces.Locked(s.id))
          continue;
        move_items.push_back(
            ActionItem("move-space:" + s.id, SpaceMenuLabel(s)));
      }
    }
    if (!move_items.empty())
      move_items.push_back(Sep());
    move_items.push_back(ActionItem("move-new-window", "New Window"));
    for (auto* other : OtherMoveWindows(browser)) {
      move_items.push_back(ActionItem(
          "move-window:" + base::NumberToString(other->GetSessionID().id()),
          WindowMenuLabel(other)));
    }
    const std::string move_label =
        targets.size() > 1
            ? "Move " + base::NumberToString(targets.size()) + " Tabs"
            : "Move Tab";
    items.push_back(
        SubmenuItem("move-tab", move_label, std::move(move_items)));
  }
  {
    MenuItems share_items;
    share_items.push_back(ActionItem("share-copy-url", "Copy URL"));
    share_items.push_back(ActionItem("share-copy-md", "Copy URL as Markdown"));
    items.push_back(SubmenuItem("share", "Share", std::move(share_items)));
  }
  if (!otr) {
    MenuItems container_items;
    container_items.push_back(ActionItem("container:", "Default"));
    const auto& containers =
        browser->GetProfile()->GetPrefs()->GetDict(kContainersPref);
    for (const auto [cid, cname] : containers) {
      if (cname.is_string()) {
        container_items.push_back(
            ActionItem("container:" + cid, cname.GetString()));
      }
    }
    items.push_back(SubmenuItem("reopen-container",
                                "Open in New Container Tab",
                                std::move(container_items)));
  }
  items.push_back(ActionItem("select-all", "Select All Tabs"));

  add_sep();

  // Section 6: Close Tab / Close Duplicates / Close Multiple / Reopen Closed
  if (!essential) {
    const bool multi_close =
        targets.size() > 1 &&
        (!is_split ||
         browser->GetTabStripModel()->selection_model().size() !=
             SplitPanes(tab).size());
    items.push_back(ActionItem(
        "close",
        multi_close
            ? "Close " + base::NumberToString(targets.size()) + " Tabs"
            : "Close Tab"));
  }
  items.push_back(ActionItem(
      "close-duplicates",
      "Close Duplicate Tabs (" + base::NumberToString(duplicate_count) + ")",
      duplicate_count > 0));
  {
    MenuItems close_items;
    close_items.push_back(ActionItem("close-above", "Close Tabs Above"));
    close_items.push_back(ActionItem("close-below", "Close Tabs Below"));
    close_items.push_back(Sep());
    close_items.push_back(ActionItem("close-others", "Close Other Tabs"));
    items.push_back(SubmenuItem("close-multiple", "Close Multiple Tabs",
                                std::move(close_items)));
  }
  items.push_back(ActionItem(
      "reopen-closed", "Reopen Closed Tab",
      chrome::IsCommandEnabled(browser, IDC_RESTORE_TAB)));

  // Pinned / Essential extra section
  if (pinned || essential) {
    add_sep();
    items.push_back(ActionItem(
        "reset-pinned",
        essential ? "Reset Essential Tab" : "Reset Pinned Tab"));
  }

  if (!items.empty() &&
      items.back()->kind == mojom::MenuItemKind::kSeparator) {
    items.pop_back();
  }

  return items;
}

constexpr int kCmd = Event::kMetaKey;
constexpr int kShift = Event::kShiftKey;
constexpr int kAlt = Event::kAltKey;
constexpr int kCtrl = Event::kControlKey;
// Retain only window state while hidden. Each child owns a single WebContents.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
// The global binding belongs to the Profile of the last active regular
// browser, so it outlives that browser's windows. Linux
// deliberately uses the in-app binding only (prefs/zen/static.yaml:11-15).
class LittleShortcut final : public ui::GlobalAcceleratorListener::Observer,
                             public ProfileObserver {
 public:
  static LittleShortcut& Get() {
    static base::NoDestructor<LittleShortcut> shortcut;
    return *shortcut;
  }

  void SetProfile(Profile* profile) {
    if (base::CommandLine::ForCurrentProcess()->HasSwitch("headless"))
      return;
    auto* listener = ui::GlobalAcceleratorListener::GetInstance();
    if (!listener)
      return;
    profile_.Reset();
    if (!profile ||
        !profile->GetPrefs()->GetBoolean("open.keyboard.global_shortcuts")) {
      if (std::exchange(registered_, false))
        listener->UnregisterAccelerators(this);
      return;
    }
    profile_.Observe(profile);
    // The same chord as in the browser, also after the user changes it. While
    // shortcut handling is suspended this fails, and the next window activation
    // tries again.
    const auto binding = FindEffectiveShortcut(profile, "new-little-window");
    const ui::Accelerator key = binding ? binding->Key() : ui::Accelerator();
    if (registered_ && key != key_) {
      listener->UnregisterAccelerators(this);
      registered_ = false;
    }
    if (!registered_ && key.key_code() != ui::VKEY_UNKNOWN) {
      registered_ = listener->RegisterAccelerator(key, this);
      key_ = key;
    }
  }
  void OnKeyPressed(const ui::Accelerator&) override;
  void ExecuteCommand(const std::string&, const std::string&) override {}
  void OnProfileWillBeDestroyed(Profile*) override {
    profile_.Reset();
    if (std::exchange(registered_, false))
      ui::GlobalAcceleratorListener::GetInstance()->UnregisterAccelerators(
          this);
  }

 private:
  base::ScopedObservation<Profile, ProfileObserver> profile_{this};
  bool registered_ = false;
  ui::Accelerator key_;
  base::TimeTicks pressed_;
};
#endif

// Join opens the meeting, and the body opens the event. The click can come long
// after the reminder: its window can be gone, and another app can be in front.
void OnReminderClick(base::WeakPtr<Window> sender,
                     base::WeakPtr<Profile> profile,
                     const std::string& tab_id,
                     const std::string& container,
                     const std::string& event_id,
                     const GURL& meeting_url,
                     std::optional<int> button) {
  if (!profile)
    return;
  auto* tab = OpenTabData::Find(profile.get(), tab_id);
  auto* owner = tab ? tab->GetBrowserWindowInterface() : nullptr;
  const bool show_event =
      !button && tab && CalendarAnchor(tab) &&
      !WindowSpaces::From(owner).closing() &&
      !OpenTabData::From(tab).Locked(WindowSpaces::From(owner));
  auto* target = show_event ? owner : sender.get();
  if (!target || WindowSpaces::From(target).closing())
    target = RegularWindow(profile.get());
  if (!target)
    target = chrome::OpenEmptyWindow(profile.get(), false);
  if (!target)
    return;
  const auto alive = target->GetWeakPtr();
  if (show_event) {
    // The tab can change or close when it becomes active.
    const GURL event("https://calendar.google.com/calendar/u/" +
                     CalendarSlot(tab) + "/r/eventedit/" + event_id);
    const auto contents = tab->GetContents()->GetWeakPtr();
    ActivateInWindow(target, tab);
    if (!event_id.empty() && contents) {
      contents->GetController().LoadURL(event, content::Referrer(),
                                        ui::PAGE_TRANSITION_LINK,
                                        std::string());
    }
  } else if (meeting_url.is_valid()) {
    // A locked Space would hide the meeting.
    auto& spaces = WindowSpaces::From(target);
    std::string space = spaces.active();
    if (spaces.Locked(space)) {
      const auto open = std::ranges::find_if(
          spaces.all(),
          [&](const Space& other) { return !spaces.Locked(other.id); });
      if (open == spaces.all().end()) {
        OpenLittleWindow(profile.get(), meeting_url, container);
        return;
      }
      space = open->id;
    }
    auto insertion = spaces.SetInsertionSpace(space);
    NavigateParams params(target, meeting_url, ui::PAGE_TRANSITION_LINK);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.window_action = NavigateParams::WindowAction::kShowWindow;
    params.open_container = container;
    Navigate(&params);
  }
  if (!alive)
    return;
  auto* frame = target->GetWindow();
  if (frame->IsMinimized())
    frame->Restore();
  frame->Show();
  frame->Activate();
}

class Host : public views::View,
#if defined(USE_AURA)
             public aura::WindowObserver,
#endif
             public views::ViewTargeterDelegate,
             public views::FocusChangeListener,
             public views::WidgetObserver,
             public TabStripModelObserver,
             public SidebarOverlayDelegate,
             public PeekUndoHost,
             public mojom::ContextMenuHandler,
             public content::RenderWidgetHost::InputEventObserver,
             public content::RenderWidgetHostObserver,
             public content::WebContentsObserver {
  METADATA_HEADER(Host, views::View)
 public:
  explicit Host(BrowserView* view)
      : view_(view),
        sidebar_delegate_(window()->GetUnownedUserDataHost(), *this),
        peek_undo_(window()->GetUnownedUserDataHost(), *this),
        panels(view, this),
        reveal(view,
               prefs()->GetBoolean("open.compact") &&
                   !WindowSpaces::From(window()).little()) {
    SetID(kHost);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetLayoutManager(std::make_unique<views::FillLayout>());
    SetEventTargeter(std::make_unique<views::ViewTargeter>(this));
    focus_.Observe(view_->GetFocusManager());
    widget_.Observe(view_->GetWidget());
    window()->GetTabStripModel()->AddObserver(this);
    if (WindowSpaces::From(window()).little()) {
      close_field_ = AddChildView(std::make_unique<views::LabelButton>(
          base::BindRepeating([](Host* host) { host->GetWidget()->Close(); },
                              base::Unretained(this)),
          u"×"));
      close_field_->SetProperty(views::kViewIgnoredByLayoutKey, true);
      close_field_->SetID(kLittleCloseId);
      close_field_->SetTextSubpixelRenderingEnabled(false);
      close_field_->SetTooltipText(u"Close Little Open");
      close_field_->SetVisible(false);
    }
    changes.Init(prefs());
    changes.Add("open.view.enable_loading_indicator",
                base::BindRepeating(&Host::Progress, base::Unretained(this)));
    changes.Add("open.compact", base::BindRepeating(&Host::CompactChanged,
                                                    base::Unretained(this)));
    changes.Add(
        kShortcutConflictPref,
        base::BindRepeating(&Host::CancelOverride, base::Unretained(this)));
    changes.Add(
        kShortcutOverridesPref,
        base::BindRepeating(&Host::ShortcutsChanged, base::Unretained(this)));
#if BUILDFLAG(IS_MAC)
    SyncMenuBarShortcuts(window()->GetProfile());
#endif
    compact = prefs()->GetBoolean("open.compact") &&
              !WindowSpaces::From(window()).little();
    split_limit_sub_ = WindowSpaces::From(window()).ObserveSplitLimit(
        base::BindRepeating(
            &Host::Toast, base::Unretained(this), std::string("split-limit"),
            std::string("Can't add more panels to the split view!"),
            std::string()));
    if (auto* archive = Archive::For(window()->GetProfile())) {
      archive_changes_ = archive->Observe(base::BindRepeating(
          &Host::ShowArchiveNote, base::Unretained(this)));
    }
    crash_notice_sub_ = WindowSpaces::From(window()).Observe(
        base::BindRepeating(&Host::SyncCrashNotice, base::Unretained(this)));
  }
  ~Host() override { CancelKey(); }
#if defined(USE_AURA)
  // Handle shortcuts before Views accelerators and WebContents diverge. The
  // command bar keeps focus in the native omnibox, outside the page.
  void AddedToWidget() override {
    auto* native = GetWidget()->GetNativeWindow();
    native_.Observe(native);
    native->AddPreTargetHandler(this, ui::EventTarget::Priority::kSystem);
  }
  void OnWindowDestroying(aura::Window*) override { DetachInput(); }
  void DetachInput() {
    // Desktop Aura can destroy its native window before removing the views.
    if (native_.IsObserving()) {
      native_.GetSource()->RemovePreTargetHandler(this);
      native_.Reset();
    }
  }
  void OnKeyEvent(ui::KeyEvent* event) override {
    if (event->type() != ui::EventType::kKeyPressed || event->is_char())
      return;
    const bool was_open = bar() != nullptr;
    if (OverlayKey(view_, input::NativeWebKeyboardEvent(*event)))
      event->StopPropagation();
    else if (!was_open && bar())
      StartInput(event);
  }
  // This key opened the address bar. The input method saw it before the field
  // had the keyboard.
  void StartInput(ui::KeyEvent* event) {
#if BUILDFLAG(IS_LINUX)
    ui::KeyEvent again(*event);
    event->StopPropagation();
    std::ignore = GetWidget()->GetInputMethod()->DispatchKeyEvent(&again);
#elif BUILDFLAG(IS_WIN)
    // Windows gives the character of this key to the field. An input method
    // for these languages can no longer have it, and its bare letter would be
    // wrong. The field then starts empty.
    const auto language = PRIMARYLANGID(
        LOWORD(reinterpret_cast<uintptr_t>(::GetKeyboardLayout(0))));
    if (!event->IsControlDown() &&
        (language == LANG_CHINESE || language == LANG_JAPANESE ||
         language == LANG_KOREAN))
      event->StopPropagation();
#endif
  }
  void OnMouseEvent(ui::MouseEvent* event) override {
    if (event->type() != ui::EventType::kMousePressed &&
        event->type() != ui::EventType::kMouseMoved &&
        event->type() != ui::EventType::kMouseDragged &&
        event->type() != ui::EventType::kMouseExited)
      return;
    auto point = event->root_location();
    auto* native = GetWidget()->GetNativeWindow();
    aura::Window::ConvertPointToTarget(native->GetRootWindow(), native, &point);
    views::View::ConvertPointToTarget(GetWidget()->GetRootView(), view_, &point);
    OverlayPointer(view_, point, event->type() == ui::EventType::kMousePressed);
  }
  base::ScopedObservation<aura::Window, aura::WindowObserver> native_{this};
#endif
  void RemovedFromWidget() override {
    little_tasks_.InvalidateWeakPtrs();
    blur_.Stop();
#if defined(USE_AURA)
    DetachInput();
#endif
  }
  void OnWidgetDestroying(views::Widget*) override {
    menu_tasks_.InvalidateWeakPtrs();
    menu_.reset();
    widget_.Reset();
  }
  void OnWidgetVisibilityChanged(views::Widget*, bool) override {
    if (auto* lib = panels.Find("library"))
      lib->SyncDownloadsViewer();
  }
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& bounds) override {
    if (auto* lib = panels.Find("library"))
      lib->SyncDownloadsViewer();
    if (!panels.Find("little") || widget->IsMaximized() ||
        widget->IsMinimized() || widget->IsFullscreen())
      return;
    little_size_ = bounds.size();
  }
  void OnWidgetActivationChanged(views::Widget*, bool active) override {
    if (auto* lib = panels.Find("library"))
      lib->SyncDownloadsViewer();
    if (!active) {
      // A waiting shortcut must not run in the background. The queue can also
      // be draining here, with nothing pending.
      queued.clear();
      CancelKey();
      DismissOnBlur();
      reveal.PointerLost();
    } else {
      if (caller_activation_ != browser_activation)
        return_focus_.Reset();
      caller_activation_ = ++browser_activation;
      if (auto* little = panels.Find("little"))
        little->Update();
#if BUILDFLAG(IS_MAC)
      SyncMenuBarShortcuts(window()->GetProfile());
#endif
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
      if (WindowSpaces::From(window()).synced() &&
          !window()->GetProfile()->IsOffTheRecord())
        LittleShortcut::Get().SetProfile(window()->GetProfile());
#endif
      ShowArchiveNote();
    }
  }
  void OnWidgetClosing(views::Widget* widget) override {
    little_tasks_.InvalidateWeakPtrs();
    blur_.Stop();
    if (!little_size_.IsEmpty()) {
      prefs()->SetInteger("open.little.width", little_size_.width());
      prefs()->SetInteger("open.little.height", little_size_.height());
    }
    if (return_focus_ && caller_activation_ == browser_activation &&
        widget->IsActive())
      std::move(return_focus_).Run();
  }
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  void ShowShortcutNotice() {
    if (prefs()->GetBoolean("open.little.shortcut_notice_dismissed"))
      return;
    auto* row = AddChildView(std::make_unique<views::View>());
    notice_ = row;
    row->SetProperty(views::kViewIgnoredByLayoutKey, true);
    auto* text = row->AddChildView(std::make_unique<views::Label>(
        u"A global shortcut opened Little Open."));
    text->SetSubpixelRenderingEnabled(false);
    text->SetBounds(16, 0, 290, 36);
    auto action = [](Host* host, bool disable) {
      if (disable) {
        host->prefs()->SetBoolean("open.keyboard.global_shortcuts", false);
        LittleShortcut::Get().SetProfile(nullptr);
      }
      host->prefs()->SetBoolean("open.little.shortcut_notice_dismissed", true);
      host->view_->GetLocationBarView()->GetOmniboxView()->SetFocus(false);
      host->notice_->SetVisible(false);
      host->notice_ = nullptr;
      host->ScheduleFieldResize();
    };
    auto* disable = row->AddChildView(std::make_unique<views::LabelButton>(
        base::BindRepeating(action, base::Unretained(this), true),
        u"Turn Off"));
    disable->SetTooltipText(u"Turn off global shortcuts");
    disable->SetRequestFocusOnPress(false);
    disable->SetTextSubpixelRenderingEnabled(false);
    disable->SetBounds(310, 0, 84, 36);
    auto* dismiss = row->AddChildView(std::make_unique<views::LabelButton>(
        base::BindRepeating(action, base::Unretained(this), false),
        u"Dismiss"));
    dismiss->SetRequestFocusOnPress(false);
    dismiss->SetTextSubpixelRenderingEnabled(false);
    dismiss->SetBounds(398, 0, 84, 36);
    ScheduleFieldResize();
  }
#endif
  void ScheduleFieldResize() {
    // Measurements arrive inside Views layout. Use the latest measurement
    // even when the notice changes before this task runs.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&Host::ResizeField, little_tasks_.GetWeakPtr()));
  }
  void ResizeField() {
    if (!WindowSpaces::From(window()).urlbar_only() || GetWidget()->IsClosed())
      return;
    auto* widget = GetWidget();
    auto bounds = widget->GetWindowBoundsInScreen();
    const int desired = std::max(66, popup_height_ + 14) + (notice_ ? 38 : 0);
    if (desired == bounds.height())
      return;
    bounds.set_height(desired);
    bounds.AdjustToFit(display::Screen::Get()
                           ->GetDisplayNearestWindow(widget->GetNativeWindow())
                           .work_area());
    widget->SetBounds(bounds);
  }
  void UpdateNotice() {
    if (notice_) {
      notice_->SetVisible(WindowSpaces::From(window()).urlbar_only());
      notice_->SetBounds(0, height() - 38, width(), 36);
    }
  }
  void DismissOnBlur() {
    if (!WindowSpaces::From(window()).urlbar_only() || GetWidget()->IsClosed())
      return;
    // Omnibox acceptance changes focus before the navigation commits.
    blur_.Start(FROM_HERE, base::TimeDelta(), this, &Host::CheckBlur);
  }
  void CheckBlur() {
    if (WindowSpaces::From(window()).urlbar_only() && web_contents() &&
        !web_contents()->GetController().GetPendingEntry() &&
        (!GetWidget()->IsActive() ||
         (!view_->GetLocationBarView()->IsFocusWithin() &&
          !(notice_ &&
            notice_->Contains(GetFocusManager()->GetFocusedView())))))
      GetWidget()->Close();
  }
  void NewTab() override { RunAction(window(), "new-tab"); }
  void AttemptMove(std::string_view move,
                   content::WebContents* page) override {
    open_desktop::AttemptMove(window(), move, page);
  }
  void OpenMeetingUrl(const std::string& tab_id, const GURL& url) override {
    if (!url.is_valid() || !url.SchemeIs("https") || url.has_username() ||
        url.has_password()) {
      return;
    }
    NavigateParams params(window(), url, ui::PAGE_TRANSITION_LINK);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    if (auto* tab = OpenTabData::Find(window()->GetProfile(), tab_id)) {
      params.open_container = OpenTabData::From(tab).container();
    }
    Navigate(&params);
  }
  void NotifyCalendarEvent(const std::string& tab_id,
                           const std::string& event_key,
                           const std::string& title,
                           const std::string& body,
                           const std::string& event_id,
                           const GURL& meeting_url,
                           base::Time start) override {
    auto* profile = window()->GetProfile();
    auto* tab = OpenTabData::Find(profile, tab_id);
    if (!tab || !MarkCalendarReminderSent(profile, event_key, start)) {
      return;
    }
    auto* service = NotificationDisplayServiceFactory::GetForProfile(profile);
    if (!service) {
      return;
    }
    message_center::RichNotificationData rich;
    const bool has_meeting = meeting_url.is_valid() &&
                             meeting_url.SchemeIs("https") &&
                             !meeting_url.has_username() &&
                             !meeting_url.has_password();
    if (has_meeting) {
      rich.buttons.emplace_back(u"Join");
    }
    message_center::NotifierId notifier_id(
        message_center::NotifierType::SYSTEM_COMPONENT,
        "open_calendar_reminder");
    message_center::Notification notification(
        message_center::NOTIFICATION_TYPE_SIMPLE,
        "open-calendar-reminder:" + event_key, base::UTF8ToUTF16(title),
        base::UTF8ToUTF16(body), ui::ImageModel(), u"Google Calendar",
        GURL("https://calendar.google.com"), std::move(notifier_id), rich,
        base::MakeRefCounted<message_center::HandleNotificationClickDelegate>(
            base::BindRepeating(
                &OnReminderClick, window()->GetWeakPtr(), profile->GetWeakPtr(),
                tab_id, OpenTabData::From(tab).container(), event_id,
                has_meeting ? meeting_url : GURL())));
    service->Display(NotificationHandler::Type::TRANSIENT, notification,
                     nullptr);
  }
  bool IsDeveloperMode(content::WebContents* contents) override {
    return contents &&
           site_control::DeveloperMode(window()->GetProfile(), contents);
  }
  bool IsNewTabOpen() override { return bar() && bar()->newtab(); }
  bool IsSetupOpen() override { return panels.Find("welcome"); }
  void ToggleLibrary(const std::string& section,
                     bool allow_hidden,
                     bool keep_open) override {
    CloseMenu();
    DismissUrlbar();
    panels.ToggleLibrary(section, allow_hidden, keep_open);
  }
  bool OpenDownloadWarningBubble(const std::string& guid) override {
    CloseMenu();
    DismissUrlbar();
    auto* controller = DownloadToolbarUIController::From(window());
    auto* manager = view_->GetProfile()->GetDownloadManager();
    auto* item = manager ? manager->GetDownloadByGuid(guid) : nullptr;
    auto* bubble = controller ? controller->bubble_controller() : nullptr;
    if (!controller || !item || !bubble)
      return false;
    const auto content_id = OfflineItemUtils::GetContentIdForDownload(item);
    if (controller->IsShowingDetails()) {
      auto* contents = controller->bubble_contents_for_testing();
      if (contents &&
          contents->VisiblePage() == DownloadBubbleContentsView::Page::kSecurity &&
          contents->info().security_view_info().content_id() == content_id) {
        controller->HideDetails();
        return true;
      }
    }
    auto models = bubble->GetMainView();
    const bool in_bubble =
        std::ranges::any_of(models, [&](const auto& model) {
          return model && model->GetContentId() == content_id;
        });
    if (!in_bubble) {
      if (controller->IsShowingDetails())
        controller->HideDetails();
      return false;
    }
    if (controller->IsShowingDetails()) {
      if (auto* contents = controller->bubble_contents_for_testing())
        contents->info().UpdateModels(std::move(models));
    }
    controller->OpenSecurityDialog(content_id);
    return true;
  }
  void DismissUrlbar() override {
    if (bar())
      CloseUrlbar(view_, UrlbarClose::kDismiss);
  }
  void OpenTabMenu(const std::string& id, int x, int y) override {
    auto* tab = OpenTabData::Find(window()->GetProfile(), id);
    if (!tab)
      return;
    auto targets = MenuTargetIds(window(), tab);
    OpenMenu(TabMenuItems(window(), tab), SidebarPoint(x, y),
             base::BindOnce(&RunTabMenuItem, base::Unretained(view_), id,
                            std::move(targets)));
  }
  bool OpenSpaceColorPicker(const std::string& space_id,
                            std::optional<gfx::Point> sidebar_point) override {
    std::optional<gfx::Point> anchor;
    if (sidebar_point) {
      if (auto* sidebar = VisibleSidebar(view_)) {
        const gfx::Rect bounds = views::View::ConvertRectToTarget(
            sidebar, view_, sidebar->GetLocalBounds());
        const bool right = GetFrameMode(view_).right;
        anchor = gfx::Point(right ? bounds.x() : bounds.right(),
                            bounds.y() + sidebar_point->y());
      }
    }
    return space_color_picker.Open(space_id, anchor);
  }
  void BindMenu(mojo::PendingReceiver<mojom::ContextMenuHandler> receiver,
                content::WebContents* page) override {
    menu_pages_.Add(this, std::move(receiver), page->GetWeakPtr());
  }
  void ShowMenu(MenuItems items,
                int32_t x,
                int32_t y,
                ShowMenuCallback callback) override {
    OpenMenu(items, PagePoint(menu_pages_.current_context().get(), x, y),
             base::BindOnce(&ReplyWithGesture, menu_pages_.current_context(),
                            mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                                std::move(callback), std::string())));
  }
  // The menu opens in the Library or in the sidebar.
  gfx::Point PagePoint(content::WebContents* page, int x, int y) {
    for (views::View* child : children()) {
      auto* surface = views::AsViewClass<FloatingView>(child);
      if (surface && surface->web_contents() == page) {
        gfx::Point point(x, y);
        views::View::ConvertPointToScreen(surface, &point);
        return point;
      }
    }
    return SidebarPoint(x, y);
  }
  gfx::Point SidebarPoint(int x, int y) {
    gfx::Point point(x, y);
    if (auto* sidebar = VisibleSidebar(view_))
      views::View::ConvertPointToScreen(sidebar, &point);
    return point;
  }
  // The window closes. TabChanged() does not run without a tab, and there is no
  // page that could get the focus back.
  void TabStripEmpty() override {
    pending_progress.Stop();
    started_loading = {};
    if (auto* indicator = loading_bar())
      view_->RemoveChildViewT(indicator);
    translate_bars.DismissAll();
    space_color_picker.CommitAndClose();
    if (auto* open = bar())
      open->Retire();
  }
  void OnFocusManagerDestroying(views::FocusManager*) override {
    focus_.Reset();
  }
  bool RetainDraftOnBlur() {
    auto* popup = bar();
    if (popup && (popup->newtab() || popup->in_search_mode()))
      return false;
    auto* location = view_->GetLocationBarView();
    auto* model = location->GetOmniboxController()->edit_model();
    return GetFrameMode(view_).horizontal && !model->is_keyword_selected() &&
           !location->GetOmniboxView()->GetText().empty();
  }
  void OnDidChangeFocus(views::View* before, views::View* now) override {
#if BUILDFLAG(IS_MAC)
    if (!view_->browser_widget() || view_->browser_widget()->IsClosed())
      return;
#endif
    // A nested focus change can supersede this notification.
    if (now != focus_.GetSource()->GetFocusedView())
      return;
    auto* field = view_->GetLocationBarView();
    if (field && now == field->omnibox_view() && active() &&
        !Urlbar::CanOpen(window(), /*newtab=*/false)) {
      field->GetOmniboxView()->RevertAll();
      active()->GetContents()->Focus();
      return;
    }
    if (field &&
        (field->Contains(before) || (notice_ && notice_->Contains(before))) &&
        !field->Contains(now))
      DismissOnBlur();
    if (field && now == field->omnibox_view() && !bar() && active() &&
        !WindowSpaces::From(window()).urlbar_only() &&
        (WindowSpaces::From(window()).little() || !UsesSidebarLayout(view_)))
      Open(false);
    if (field && field->Contains(before) != field->Contains(now)) {
      if (auto* little = panels.Find("little"))
        little->Update();
    }
    // The omnibox keeps the keyboard for an open command bar, off-screen too.
    reveal.SetHold(Hold::kEditing,
                   view_->top_container()->Contains(now) && !bar());

    // Native focus can pass through null on the way to the page. Null by
    // itself also occurs on window deactivation, which keeps the popup open.
    if (!field || !now || field->Contains(now) ||
        WindowSpaces::From(window()).urlbar_only())
      return;
    const bool page =
        active() && view_->GetActiveContentsWebView()->Contains(now);
    if (bar()) {
      // Clicks inside the popup temporarily focus its WebView.
      if (page)
        CloseUrlbar(view_, UrlbarClose::kBlur);
      return;
    }
    auto* model = field->GetOmniboxController()->edit_model();
    const bool left_editor =
        field->Contains(before) || (page && model->user_input_in_progress());
    if (left_editor && !RetainDraftOnBlur())
      field->GetOmniboxView()->RevertAll();
  }
  bool DoesIntersectRect(const views::View*,
                         const gfx::Rect& rect) const override {
    // A floating surface can start after the native caption buttons. Match
    // ViewTargeterDelegate's child selection and use each child's coordinates.
    return std::ranges::any_of(children(), [&](views::View* child) {
      return child->GetVisible() && child->GetCanProcessEventsWithinSubtree() &&
             child->HitTestRect(
                 views::View::ConvertRectToTarget(this, child, rect));
    });
  }
  Window* window() const { return view_->browser(); }
  PrefService* prefs() const { return window()->GetProfile()->GetPrefs(); }
  tabs::TabInterface* active() const {
    return window()->GetTabStripModel()->GetActiveTab();
  }
  template <typename T>
  T* Find(int id) {
    return static_cast<T*>(GetViewByID(id));
  }
  Urlbar* bar() { return Find<Urlbar>(kHost + 1); }
  Toasts* toasts() { return Find<Toasts>(kHost + 3); }
  void SyncPopupHold() {
    reveal.SetHold(Hold::kPopup, menu_hold_ || !popover_holds_.empty() ||
                                     webui_popup_hold_);
  }
  void SidebarPageAttached() override {
    webui_popup_hold_ = false;
    SyncPopupHold();
    reveal.SetHold(Hold::kRenaming, false);
    reveal.SetHold(Hold::kDragging, false);
    reveal.PageAttached();
  }
  void SetSidebarHold(mojom::SidebarHold hold, bool enabled) override {
    switch (hold) {
      case mojom::SidebarHold::kPopup:
        webui_popup_hold_ = enabled;
        return SyncPopupHold();
      case mojom::SidebarHold::kRenaming:
        return reveal.SetHold(Hold::kRenaming, enabled);
      case mojom::SidebarHold::kDragging:
        return reveal.SetHold(Hold::kDragging, enabled);
    }
  }
  void DismissSidebar() override {
    reveal.SetHold(Hold::kUserShow, false);
    reveal.SetHold(Hold::kHover, false);
  }
  void DragOut(std::vector<std::string> ids,
               mojom::DragPicturePtr picture,
               base::OnceCallback<void(mojom::DragEnd)> on_drag_end) override {
    open_desktop::DragOut(view_, std::move(ids), std::move(picture),
                          std::move(on_drag_end));
  }
  mojom::DragOfferPtr CurrentDrag() override {
    return open_desktop::CurrentDrag(view_);
  }
  void OpenDropped(const MoveTarget& drop_target,
                   base::OnceCallback<void(std::string)> on_open) override {
    open_desktop::OpenDropped(view_, drop_target, std::move(on_open));
  }
  void SyncZOrder() {
    if (!view_)
      return;
    view_->ReorderChildView(this, view_->children().size() - 1);
#if BUILDFLAG(IS_MAC)
    // On macOS, NativeViewHostMac attaches each WebView's NSView directly to
    // the window's BridgedContentView; keep AppKit hit-testing z-order aligned
    // with the Views order (page, its surface, sidebar, then Host's surfaces).
    std::vector<content::WebContents*> front;
    if (surface())
      front.push_back(surface()->web_contents());
    translate_bars.AppendNativeViews(front);
    front.push_back(
        static_cast<views::WebView*>(view_->GetViewByID(kSidebarViewId))
            ->web_contents());
    for (views::View* child : children()) {
      if (auto* surface = views::AsViewClass<FloatingView>(child))
        front.push_back(surface->web_contents());
    }
    OrderNativeViews(front);
#endif
  }
  void OpenMenu(const MenuItems& items,
                const gfx::Point& screen,
                NativeMenu::Done on_menu_done) {
    CloseSiteControl();
    space_color_picker.CommitAndClose();
    DismissUrlbar();
    CloseMenu();
    menu_ = std::make_unique<NativeMenu>(items, std::move(on_menu_done));
    if (compact) {
      menu_hold_ = true;
      SyncPopupHold();
    }
    // An NSMenu runs its own loop. Leave the page's message first.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&Host::RunMenu, menu_tasks_.GetWeakPtr(), screen));
  }
  void RunMenu(const gfx::Point& screen) {
#if BUILDFLAG(IS_MAC)
    // The NSMenu loop would also stop the automation socket. Scenarios use
    // the same model through ReadMenu and ChooseMenuItem.
    if (base::CommandLine::ForCurrentProcess()->HasSwitch("automation-socket"))
      return;
#endif
    menu_->Run(GetWidget(), screen,
               base::BindRepeating(&Host::MenuClosed,
                                   menu_tasks_.GetWeakPtr()));
  }
  void MenuClosed() {
    // The runner is still on the stack.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&Host::FinishMenu, menu_tasks_.GetWeakPtr()));
  }
  void FinishMenu() {
    auto closed = std::move(menu_);
    CloseMenu();
    closed->Finish();
  }
  bool ChooseMenuItem(const std::string& id) {
    if (!menu_ || !menu_->Choose(id))
      return false;
    if (menu_->IsRunning())
      menu_->Cancel();
    else
      MenuClosed();
    return true;
  }
  void CloseMenu() override {
    menu_tasks_.InvalidateWeakPtrs();
    menu_.reset();
    if (std::exchange(menu_hold_, false))
      SyncPopupHold();
  }
  template <typename T>
  T* Add(int id, size_t position) {
    auto* surface = AddChildViewAt(std::make_unique<T>(view_), position);
    surface->SetID(id);
    surface->SetBoundsRect(GetLocalBounds());
    return surface;
  }
  void Toast(std::string id, std::string text, std::string keys) override {
    EnsureToasts().Show(id, text, keys);
  }
  Toasts& EnsureToasts() {
    if (!toasts())
      Add<Toasts>(kHost + 3, children().size())
          ->Load(GURL("chrome://open-sidebar/overlays/toast/toast.html"));
    return *toasts();
  }
  void ShowPeekUndo(const std::string& tab) override {
    EnsureToasts().Show(
        "peek-closed:" + tab, "Peek closed", {},
        base::BindOnce(
            [](base::WeakPtr<BrowserWindowInterface> window, std::string tab) {
              if (window)
                PeekStack::Undo(window.get(), tab);
            },
            window()->GetWeakPtr(), tab));
  }
  void HidePeekUndo(const std::string& tab) override {
    if (toasts())
      toasts()->Hide("peek-closed:" + tab);
  }
  // The only message about archived tabs. It waits for a window in use, so
  // nobody misses it.
  void ShowArchiveNote() {
    auto* archive = Archive::For(window()->GetProfile());
    if (!archive || !archive->HasNote() || !GetWidget() ||
        !GetWidget()->IsActive() || WindowSpaces::From(window()).little())
      return;
    auto ids = archive->TakeNote();
    const std::string text =
        ids.size() == 1
            ? "An unused tab moved to the Archive in the Library."
            : base::NumberToString(ids.size()) +
                  " unused tabs moved to the Archive in the Library.";
    // Nobody saw this note before. Give time to read it and to decide.
    EnsureToasts().Show(
        "archived", text, {},
        base::BindOnce(
            [](base::WeakPtr<Window> window, std::vector<std::string> ids) {
              if (window) {
                Archive::For(window->GetProfile())
                    ->Restore(window.get(), std::move(ids), {},
                              /*select=*/false, base::DoNothing());
              }
            },
            window()->GetWeakPtr(), std::move(ids)),
        /*undo_ms=*/12000);
  }
  void CloseSiteControl() {
    if (auto* site = site_control::SiteControlController::From(window()))
      site->Close();
  }
  void CompactChanged() {
    bool value = prefs()->GetBoolean("open.compact") &&
                 !WindowSpaces::From(window()).little();
    if (compact == value)
      return;
    CloseSiteControl();
    CloseMenu();
    compact = value;
    flash.Stop();
    reveal.SetCompact(value);
  }
  void Open(bool newtab) {
    CloseSiteControl();
    space_color_picker.CommitAndClose();
    CloseMenu();
    if (panels.Find("library"))
      panels.Dismiss();
    if (bar()) {
      const bool toggle = newtab == bar()->newtab();
      CloseUrlbar(view_,
                  toggle ? UrlbarClose::kDismiss : UrlbarClose::kReplace);
      if (toggle)
        return;
    }
    const auto& url = active()->GetURL();
    // The blank page's internal address is not something the user can edit.
    const bool blank = url == chrome::kChromeUINewTabURL ||
                       url == chrome::kChromeUINewTabPageURL;
    auto value = newtab  ? saved_query
                 : blank ? std::u16string()
                         : base::UTF8ToUTF16(url.spec());
    // Below the other surfaces, but above a bar that still plays its exit.
    size_t position = 0;
    for (size_t i = 0; i < children().size(); ++i) {
      if (views::IsViewClass<Urlbar>(children()[i]))
        position = i + 1;
    }
    AddChildViewAt(std::make_unique<Urlbar>(view_, newtab), position)
        ->SetID(kHost + 1);
    bar()->SetBoundsRect(GetLocalBounds());
    bar()->Open(value);
    RecordMove(window()->GetProfile(), kMoveBar);
    if (newtab)
      WindowSpaces::From(window()).NotifyChanged();
    SyncZOrder();
    if (auto* loc = view_->GetLocationBarView()) {
      loc->OnThemeChanged();
      loc->InvalidateLayout();
      loc->SchedulePaint();
      if (auto* omni = loc->omnibox_view())
        omni->SchedulePaint();
    }
  }
  void UpdateEmptyTab() {
    if (!web_contents())
      return;
    const auto& url = web_contents()->GetVisibleURL();
    reveal.SetHold(Hold::kEmptyTab,
                   url == chrome::kChromeUINewTabURL ||
                       url == chrome::kChromeUINewTabPageURL ||
                       ShowsStartPage(window(), web_contents()));
  }

  // Belongs to the page, so the sidebar and its header cover it.
  PageSurface* surface() {
    return static_cast<PageSurface*>(surface_.view());
  }
  PageSurface* EnsureSurface() {
    if (!surface()) {
      auto* page = view_->AddChildViewAt(
          std::make_unique<PageSurface>(view_),
          *view_->GetIndexOf(
              view_->vertical_tab_strip_region_view_for_testing()));
      surface_.SetView(page);
      page->SetProperty(views::kViewIgnoredByLayoutKey, true);
      page->SetBoundsRect(view_->GetLocalBounds());
      page->Position();
      page->Load(GURL("chrome://open-sidebar/page.html"));
      SyncZOrder();
    }
    return surface();
  }
  LoadingBar* loading_bar() {
    return static_cast<LoadingBar*>(loading_bar_.view());
  }
  LoadingBar* EnsureLoadingBar() {
    if (!loading_bar()) {
      size_t index = view_->children().size();
      if (auto* page = surface()) {
        index = view_->GetIndexOf(page).value_or(index);
      } else if (auto* strip =
                     view_->vertical_tab_strip_region_view_for_testing()) {
        index = view_->GetIndexOf(strip).value_or(index);
      } else if (auto host_index = view_->GetIndexOf(this)) {
        index = *host_index;
      }
      auto* indicator =
          view_->AddChildViewAt(std::make_unique<LoadingBar>(view_), index);
      loading_bar_.SetView(indicator);
      indicator->Position();
    }
    return loading_bar();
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
      if (auto* indicator = loading_bar())
        indicator->SetLoading(false, started_loading);
      return;
    }
    if (started_loading.is_null())
      started_loading = base::TimeTicks::Now();
    if (auto* indicator = loading_bar()) {
      pending_progress.Stop();
      indicator->SetLoading(true, started_loading);
    } else if (!pending_progress.IsRunning()) {
      // Avoid flashing the loading bar for loads that finish immediately.
      pending_progress.Start(
          FROM_HERE, base::Milliseconds(80),
          base::BindOnce(
              [](Host* host) {
                host->EnsureLoadingBar()->SetLoading(true,
                                                     host->started_loading);
              },
              base::Unretained(this)));
    }
  }
  void DidStartLoading() override { Progress(); }
  void DidStopLoading() override { Progress(); }
  void PageChanged() {
    drag.Attach(web_contents());
    if (auto* page = surface(); page && page->HasShare())
      view_->RemoveChildViewT(page);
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
  void ExpandField(base::WeakPtr<content::WebContents> committed) {
    if (committed && !GetWidget()->IsClosed() &&
        committed.get() ==
            window()->GetTabStripModel()->GetActiveWebContents() &&
        WindowSpaces::From(window()).urlbar_only())
      ExpandLittleWindow(window());
  }
  void PrimaryPageChanged(content::Page&) override {
    PageChanged();
    const auto& url = web_contents()->GetLastCommittedURL();
    if (WindowSpaces::From(window()).urlbar_only() && !url.is_empty() &&
        !url.IsAboutBlank() && url != chrome::kChromeUINewTabURL &&
        url != chrome::kChromeUINewTabPageURL) {
      // Leave the commit notification before moving a tab. Only the committing
      // tab may expand this field, and only while it still belongs to this
      // host.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&Host::ExpandField, little_tasks_.GetWeakPtr(),
                         web_contents()->GetWeakPtr()));
    }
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
    reveal.SetHold(Hold::kFlash, true);
    flash.Start(FROM_HERE, base::Milliseconds(800),
                base::BindOnce(&SidebarReveal::SetHold,
                               base::Unretained(&reveal), Hold::kFlash, false));
  }
  void TabChanged(content::WebContents* contents) {
    CloseMenu();
    page_hung_ = false;
    pending_progress.Stop();
    started_loading = {};
    Observe(contents);
    if (!WindowSpaces::From(window()).calendar_anchor.empty())
      CalendarPanel(window(), "close");
    if (auto* indicator = loading_bar())
      view_->RemoveChildViewT(indicator);
    if (surface())
      view_->RemoveChildViewT(surface());
    PageChanged();
    SyncCrashNotice();
    panels.TabChanged(contents);
    translate_bars.SyncPanes();
    UpdateEmptyTab();
    saved_query.clear();
    if (bar())
      CloseUrlbar(view_, UrlbarClose::kDiscard);
    CancelOverride();
    CancelKey();
  }
  void SyncCrashNotice() {
    auto& spaces = WindowSpaces::From(window());
    auto* current = active();
    // Every window that holds its page back says so. A locked Space has its own
    // page there.
    const bool want = spaces.crash_hold() && !spaces.restoring() &&
                      !spaces.Locked(spaces.active()) && current &&
                      OpenTabData::From(current).lock_tab();
    if (want) {
      auto* page = EnsureSurface();
      if (!page->IsCrashHold())
        page->ShowCrashHold(!spaces.crash_hold_tab().empty());
    } else if (auto* page = surface(); page && page->IsCrashHold()) {
      view_->RemoveChildViewT(page);
    }
  }
  void CancelOverride() {
    blocked.reset();
    if (toasts())
      toasts()->Hide("shortcut-blocked");
  }
  void ShortcutsChanged() {
    CancelOverride();
#if BUILDFLAG(IS_MAC)
    SyncMenuBarShortcuts(window()->GetProfile());
#endif
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
    if (WindowSpaces::From(window()).synced() &&
        !window()->GetProfile()->IsOffTheRecord())
      LittleShortcut::Get().SetProfile(window()->GetProfile());
#endif
  }

  std::string_view Policy(const Binding& binding) const {
    auto* value =
        prefs()->GetDict(kShortcutConflictPref).FindString(binding.action);
    return value && !binding.locked ? std::string_view(*value) : binding.policy;
  }
  bool Composing() {
#if BUILDFLAG(IS_MAC)
    return HasMarkedText(GetWidget());
#else
    auto* client = GetWidget()->GetInputMethod()->GetTextInputClient();
    return client && client->HasCompositionText();
#endif
  }
  bool FieldFocused() {
    for (views::View* v = GetFocusManager()->GetFocusedView(); v;
         v = v->parent()) {
      if (auto* web = views::AsViewClass<views::WebView>(v))
        return web->web_contents() &&
               web->web_contents()->IsFocusedElementEditable();
    }
    return GetWidget()->GetInputMethod()->GetTextInputType() !=
           ui::TEXT_INPUT_TYPE_NONE;
  }
  // Whether the input method or the field can use this key while it composes.
  static bool ComposingFieldUses(int code, int mods) {
#if BUILDFLAG(IS_MAC)
    // The input method sees the key after this. It has Control and Option
    // chords of its own.
    const bool command = mods & kCmd;
#else
    // The input method saw the key first and left it.
    const bool command = mods & (kCtrl | kAlt);
#endif
    return !command || IsTextEditingChord(code, mods);
  }
  // True for a key that writes, starts to write or pastes text.
  static bool StartsText(const input::NativeWebKeyboardEvent& event) {
#if BUILDFLAG(IS_MAC)
    constexpr int kPaste = kCmd;
    // Option writes text.
    constexpr int kCommands = kCmd | kCtrl;
#else
    constexpr int kPaste = kCtrl;
    constexpr int kCommands = kCmd | kCtrl | kAlt;
#endif
    const int code = event.windows_key_code;
    const int mods = event.GetModifiers() & (kCmd | kShift | kCtrl | kAlt);
    if (event.GetModifiers() & Event::kIsAutoRepeat)
      return false;
    if (code == ui::VKEY_V && mods == kPaste)
      return true;
    if (mods & kCommands)
      return false;
    const auto key = static_cast<ui::DomKey>(event.dom_key);
    return code == ui::VKEY_PROCESSKEY || key == ui::DomKey::PROCESS ||
           key.IsDeadKey() ||
           (key.IsCharacter() && !base::IsUnicodeWhitespace(key.ToCharacter()) &&
            !base::IsUnicodeControl(key.ToCharacter()));
  }
  // Order: composition text, then a text chord in the focused field, then
  // the shortcut table. In the table a small locked set never waits for the
  // page. Returning false lets the native event continue to the field.
  bool Key(const input::NativeWebKeyboardEvent& event) {
    // An open menu has the keyboard.
    if (menu_ && menu_->IsRunning())
      return false;
    int code = event.windows_key_code;
    int mods = event.GetModifiers() & (kCmd | kShift | kCtrl | kAlt);
    if (Composing() && ComposingFieldUses(code, mods))
      return false;
    if (code == ui::VKEY_ESCAPE && !mods) {
      if (CancelSplitPaneDrag(view_))
        return true;
      if (space_color_picker.IsOpen()) {
        if (space_color_picker.overlay()->Contains(
                GetFocusManager()->GetFocusedView())) {
          return false;
        }
        space_color_picker.Cancel();
        return true;
      }
      auto* ctrl = site_control::SiteControlController::From(window());
      if (ctrl && ctrl->IsOpen()) {
        // The focused WebUI gets first refusal for popovers and editing.
        if (ctrl->overlay()->Contains(GetFocusManager()->GetFocusedView()))
          return false;
        ctrl->Close();
        return true;
      }
    }
    if (code == ui::VKEY_RETURN && !mods &&
        WindowSpaces::From(window()).urlbar_only() &&
        view_->GetLocationBarView()->IsFocusWithin()) {
      auto* controller = view_->GetLocationBarView()->GetOmniboxController();
      const auto disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
      if (controller->IsPopupOpen()) {
        controller->edit_model()->OpenCurrentSelection(event.TimeStamp(),
                                                       disposition, true);
      } else {
        controller->edit_model()->OpenSelection(
            OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch,
                                  OmniboxPopupSelection::LineState::kNormal),
            event.TimeStamp(), disposition, true);
      }
      return true;
    }
    if (code == ui::VKEY_ESCAPE && !mods) {
      if (auto* lib = panels.Find("library");
          lib && lib->Contains(GetFocusManager()->GetFocusedView())) {
        return false;
      }
      if (panels.Escape())
        return true;
      if (translate_bars.HandleEscape())
        return true;
    }
    if (panels.Find("welcome"))
      return false;
#if !BUILDFLAG(IS_MAC)
    if (code == ui::VKEY_F && mods == kAlt &&
        !WindowSpaces::From(window()).little()) {
      CloseMenu();
      DismissUrlbar();
      if (panels.Find("app-menu"))
        panels.Dismiss();
      else
        panels.Show("app-menu");
      return true;
    }
#endif
    if (IsAddressBarAccelerator(code, mods)) {
      // Consume denied shortcuts too, or Views can focus its native field.
      RunAction(window(), "focusURLBar");
      return true;
    }
    if (bar() && bar()->Key(code, mods))
      return true;
    if (IsTextEditingChord(code, mods) && FieldFocused())
      return false;
    for (const auto& binding : EffectiveShortcuts(window()->GetProfile())) {
      if (!binding.code || binding.code != code || binding.modifiers != mods)
        continue;
      if (binding.action == "key_selectAll" &&
          !view_->GetActiveContentsWebView()->Contains(
              view_->GetFocusManager()->GetFocusedView()))
        return false;
      const auto policy = Policy(binding);
      const bool repeat = event.GetModifiers() & Event::kIsAutoRepeat;
      const bool from_bar = bar() != nullptr;
      if (repeat && (policy != "website" || from_bar || RunsBeforePage(binding)))
        return true;
      // These actions keep or reuse an open address bar. Others close it.
      if (from_bar && binding.action != "new-tab" &&
          binding.action != "focusURLBar" && binding.action != "focusURLBar2")
        CloseUrlbar(view_, UrlbarClose::kDismiss);
      if (RunsBeforePage(binding)) {
        RunAction(window(), binding.action);
        return true;
      }
      if (pending) {
        queued.push_back(event);
        waited_ = true;
        return true;
      }
      if (policy == "ask" && blocked && blocked->action == binding.action &&
          base::TimeTicks::Now() < deadline) {
        CancelOverride();
        RunAction(window(), binding.action);
        return true;
      }
      auto* web = active()->GetContents();
      // Closing the address bar moves focus to the page, but the key was not
      // typed there.
      if (policy == "browser" || from_bar || page_hung_ ||
          StartPageHasFocus(view_) ||
          !view_->GetActiveContentsWebView()->Contains(
              view_->GetFocusManager()->GetFocusedView()) ||
          !web->GetFocusedFrame()) {
        if (!repeat)
          RunAction(window(), binding.action);
        return true;
      }
      auto* page = web->GetFocusedFrame()->GetRenderWidgetHost();
      if (!page)
        return false;
      if (page->IsCurrentlyUnresponsive()) {
        if (!repeat)
          RunAction(window(), binding.action);
        return true;
      }
      target = page;
      pending = binding;
      pending_repeat_ = repeat;
      waited_ = true;
      timestamp = event.TimeStamp();
      target->AddObserver(this);
      target->AddInputEventObserver(this);
      input::NativeWebKeyboardEvent page_key(event);
      page_key.skip_if_unhandled = true;
      timeout.Start(FROM_HERE, base::Seconds(5),
                    base::BindOnce(&Host::PageTimedOut, base::Unretained(this)));
      target->ForwardKeyboardEvent(page_key);
      return true;
    }
#if !BUILDFLAG(IS_MAC)
    // Chromium retains its own accelerators even when the corresponding
    // Open action is unbound. Give custom bindings first refusal, then keep
    // native search/location commands from focusing a locked placeholder.
    if ((mods == kCtrl && (code == ui::VKEY_K || code == ui::VKEY_E ||
                           code == ui::VKEY_L)) ||
        (mods == kAlt && code == ui::VKEY_D)) {
      return !Urlbar::CanOpen(window(), /*newtab=*/false);
    }
    if (mods == kCtrl && code == ui::VKEY_T)
      return !Urlbar::CanOpen(window(), /*newtab=*/true);
#endif
    // The first letter, or a paste, opens the address bar. The same event then
    // goes on to its field, so the field gets it once and an input method can
    // start in it.
    if (!bar() && StartsText(event) && StartPageHasFocus(view_))
      OpenBarFromStart(window());
    return false;
  }
  void OnInputEventAck(const content::RenderWidgetHost&,
                       blink::mojom::InputEventResultSource,
                       blink::mojom::InputEventResultState result,
                       const Event& event) override {
    if (event.GetType() != Event::Type::kRawKeyDown ||
        event.TimeStamp() != timestamp)
      return;
    FinishKey(result == blink::mojom::InputEventResultState::kConsumed);
  }
  // A page that does not answer cannot claim the key. Run it and everything
  // that waited behind it, without asking the same page again.
  void PageTimedOut() {
    page_hung_ = true;
    FinishKey(false);
    page_hung_ = false;
  }
  void FinishKey(bool consumed) {
    // The user opened the address bar while these keys waited. They were typed
    // for the page behind it.
    if (bar()) {
      CancelKey();
      return;
    }
    const Binding binding = *pending;
    const bool repeat = pending_repeat_;
    // Detach the old widget before dispatch. An action can synchronously
    // switch tabs and cancel any outstanding acknowledgement.
    DetachKey();
    if (active() && !repeat) {
      if (!consumed) {
        RunAction(window(), binding.action);
      } else if (Policy(binding) == "ask") {
        blocked = binding;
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
    pending.reset();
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
  views::ViewTracker surface_;
  views::ViewTracker loading_bar_;
  WindowDrag drag{view_};
  ui::ScopedUnownedUserData<SidebarOverlayDelegate> sidebar_delegate_;
  ui::ScopedUnownedUserData<PeekUndoHost> peek_undo_;
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_{this};
  base::ScopedObservation<views::Widget, views::WidgetObserver> widget_{this};
  uint64_t caller_activation_ = 0;
  gfx::Size little_size_;
  int popup_height_ = 0;
  base::OnceClosure return_focus_;
  raw_ptr<views::View> notice_ = nullptr;
  raw_ptr<views::LabelButton> close_field_ = nullptr;
  base::OneShotTimer blur_;
  Panels panels;
  SpaceColorPickerHost space_color_picker{view_};
  translate::TranslateBarHost translate_bars{view_};
  PrefChangeRegistrar changes;
  SidebarReveal reveal;
  bool compact;
  bool menu_hold_ = false;
  std::unique_ptr<NativeMenu> menu_;
  mojo::ReceiverSet<mojom::ContextMenuHandler,
                    base::WeakPtr<content::WebContents>>
      menu_pages_;
  base::flat_set<PopoverOwner> popover_holds_;
  bool webui_popup_hold_ = false;
  base::CallbackListSubscription split_limit_sub_;
  base::CallbackListSubscription archive_changes_;
  base::CallbackListSubscription crash_notice_sub_;
  base::OneShotTimer flash;
  std::u16string saved_query;
  base::OneShotTimer clear_query;
  std::optional<Binding> pending;
  bool pending_repeat_ = false;
  // Set while a timed-out page's queue drains.
  bool page_hung_ = false;
  // The last key went to the page or waits behind one that did.
  bool waited_ = false;
  std::optional<Binding> blocked;
  base::TimeTicks deadline;
  base::TimeTicks quit_confirm_deadline;
  base::TimeTicks timestamp;
  raw_ptr<content::RenderWidgetHost> target = nullptr;
  base::OneShotTimer timeout;
  std::deque<input::NativeWebKeyboardEvent> queued;
  std::vector<base::OnceCallback<void(bool)>> done;
  base::WeakPtrFactory<Host> menu_tasks_{this};
  base::WeakPtrFactory<Host> little_tasks_{this};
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
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
void LittleShortcut::OnKeyPressed(const ui::Accelerator&) {
  // One press can arrive twice.
  const auto now = base::TimeTicks::Now();
  if (now - std::exchange(pressed_, now) < base::Milliseconds(50))
    return;
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (!window->GetWindow()->IsActive())
      continue;
    // This key replaces the in-app binding, so it uses the active window's
    // Profile. Popup and developer tools windows have no in-app binding.
    if (::open_desktop::Get(BrowserView::GetBrowserViewForBrowser(window)))
      RunAction(window, "new-little-window");
    else
      OpenLittleWindow(window->GetProfile(), GURL(), std::string());
    return;
  }
  if (auto* child = OpenExternalLittleWindow(profile_.GetSource(), GURL()))
    ::open_desktop::Get(BrowserView::GetBrowserViewForBrowser(child))
        ->ShowShortcutNotice();
}
#endif
}  // namespace

PageSurface* GetPageSurface(BrowserView* view) {
  auto* host = Get(view);
  return host ? host->surface() : nullptr;
}
LoadingIndicatorState GetLoadingIndicatorState(BrowserView* view) {
  auto* host = view ? Get(view) : nullptr;
  auto* indicator = host ? host->loading_bar() : nullptr;
  return {
      .visible = indicator && indicator->is_loading(),
      .long_load = indicator && indicator->is_long_load(),
  };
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

#if BUILDFLAG(IS_MAC)
int SurfaceHitTest(BrowserView* view, const gfx::Point& point) {
  auto* host = Get(view);
  if (!host || !host->IsDrawn() || !view->GetLocalBounds().Contains(point))
    return HTNOWHERE;

  // Only solid controls win over caption space. A transparent part of a
  // WebView must still let a click reach the address field or drag the frame.
  if (host->HitTestPoint(views::View::ConvertPointToTarget(view, host, point)))
    return HTCLIENT;

  auto* toolbar = view->toolbar();
  if (!toolbar || !toolbar->IsDrawn() ||
      !toolbar->GetCanProcessEventsWithinSubtree())
    return HTNOWHERE;
  const auto local = views::View::ConvertPointToTarget(view, toolbar, point);
  if (!toolbar->HitTestPoint(local))
    return HTNOWHERE;
  if (!toolbar->IsPositionInWindowCaption(local))
    return HTCLIENT;

  // Both kinds of Little window have a native close control, hidden on a
  // page. They have no visible tab strip to claim the remaining background.
  return host->close_field_ ? HTCAPTION : HTNOWHERE;
}
#endif

void PinPopover(BrowserView* view, PopoverOwner owner, bool pinned) {
  auto* host = Get(view);
  if (!host)
    return;  // Popups and web app windows have no sidebar to keep open.
  if (pinned)
    host->popover_holds_.insert(owner);
  else
    host->popover_holds_.erase(owner);
  host->SyncPopupHold();
}

int SidebarExtensionRowHeight(views::View* view) {
  auto* host = Get(view);
  if (!host || !host->view_ || !host->view_->toolbar())
    return 0;
  return host->view_->toolbar()->GetSidebarExtensionRowHeight();
}

void InvalidateSidebarHeader(BrowserView* view) {
  if (!view)
    return;
  if (auto* strip = view->vertical_tab_strip_region_view_for_testing())
    strip->InvalidateLayout();
  if (auto* toolbar = view->toolbar())
    toolbar->InvalidateLayout();
  view->InvalidateLayout();
}

views::View* GetSiteButtonAnchorView(BrowserView* view) {
  auto* bar = view ? view->GetLocationBarView() : nullptr;
  if (!bar)
    return nullptr;
  if (auto* button = bar->GetViewByID(kSiteButtonId))
    return button;
  return bar;
}

FrameMode GetFrameMode(views::View* view) {
  auto* host = Get(view);
  if (!host)
    return {};
  auto* prefs = host->prefs();
  const bool expanded = prefs->GetBoolean("open.view.sidebar_expanded");
  const bool single =
      expanded && prefs->GetBoolean("open.view.use_single_toolbar");
  auto* setup = host->panels.Find("welcome");
  const int library_width = host->panels.LibraryWidth();
  const auto* tab = host->window()->GetTabStripModel()->GetActiveTab();
  const auto* side_panel = host->view_->side_panel();
  FrameMode mode{prefs->GetBoolean("open.sidebar.on_right"),
                 !single,
                 WindowSpaces::From(host->window()).little(),
                 setup && !setup->settled(),
                 WindowSpaces::From(host->window()).urlbar_only(),
                 library_width,
                 tab && !tab->IsSplit() && !library_width &&
                     !(side_panel && side_panel->GetVisible()) &&
                     ShowsStartPage(host->window(), tab->GetContents()),
                 !expanded};
  mode.has_sidebar = true;
#if BUILDFLAG(IS_MAC)
  if (auto* little = host->panels.Find("little")) {
    mode.little_back = little->little_back();
    mode.little_actions = little->little_actions();
  }
#endif
  return mode;
}

void ResizeLittleField(Window* window, int height) {
  const auto* state = window ? WindowSpaces::MaybeFrom(window) : nullptr;
  if (!state || !state->urlbar_only() || state->closing())
    return;
  auto* host = Get(BrowserView::GetBrowserViewForBrowser(window));
  host->popup_height_ = height;
  host->ScheduleFieldResize();
}

void CancelLittleCaller(Window* window) {
  Get(BrowserView::GetBrowserViewForBrowser(window))->return_focus_.Reset();
}

#if BUILDFLAG(IS_MAC)
base::OnceClosure CaptureLittleCaller();
#endif

Window* OpenExternalLittleWindow(Profile* profile, const GURL& url) {
  // The global shortcut opens an empty field without routing a URL.
  std::string container;
  if (!url.is_empty()) {
    auto route = space_routing::ResolveExternalRoute(
        profile, RegularWindow(profile), url);
    if (!route || !route->open_in_little_window)
      return nullptr;
    container = std::move(route->target_container);
  }
  base::OnceClosure restore;
#if BUILDFLAG(IS_MAC)
  restore = CaptureLittleCaller();
#elif BUILDFLAG(IS_WIN)
  HWND previous = ::GetForegroundWindow();
  DWORD process = 0;
  if (previous && ::GetWindowThreadProcessId(previous, &process) &&
      process != ::GetCurrentProcessId()) {
    restore = base::BindOnce(
        [](HWND caller, DWORD expected) {
          DWORD current = 0;
          if (::GetWindowThreadProcessId(caller, &current) &&
              current == expected)
            ::SetForegroundWindow(caller);
        },
        previous, process);
  }
#endif
  auto* child = OpenLittleWindow(profile, url, container);
  if (child && WindowSpaces::From(child).little()) {
    auto* host = Get(BrowserView::GetBrowserViewForBrowser(child));
    host->caller_activation_ = browser_activation;
    host->return_focus_ = std::move(restore);
  }
  return child;
}

void InstallOverlays(BrowserView* view) {
  auto* host = view->AddChildView(std::make_unique<Host>(view));
  host->TabChanged(view->browser()->GetTabStripModel()->GetActiveWebContents());
}
void ShowSiteOverlay(BrowserView* view, std::unique_ptr<FloatingView> overlay) {
  auto* host = Get(view);
  host->DismissUrlbar();
  host->CloseMenu();
  host->AddChildView(std::move(overlay))->SetBoundsRect(host->GetLocalBounds());
  host->SyncZOrder();
}

void UpdateLibraryAnchor(BrowserView* view) {
  auto* strip = view ? view->vertical_tab_strip_region_view_for_testing()
                     : nullptr;
  auto* sidebar = view ? VisibleSidebar(view) : nullptr;
  if (!strip || !sidebar) {
    return;
  }
  auto* anchor = strip->GetViewByID(kLibraryAnchorId);
  if (!anchor) {
    return;
  }
  const int w = sidebar->width();
  const int h = sidebar->height();
  constexpr int kButton = 28;
  const int x =
      w < 72 ? (w - kButton) / 2 : (base::i18n::IsRTL() ? w - 7 - kButton : 7);
  const int y = std::max(0, h - 5 - kButton);
  const gfx::Rect local(x, y, kButton, kButton);
  anchor->SetBoundsRect(views::View::ConvertRectToTarget(sidebar, strip, local));
}

DownloadBubbleAnchor GetDownloadBubbleAnchor(BrowserView* view) {
  auto* host = view ? Get(view) : nullptr;
  if (!host) {
    return {};
  }
  const bool sidebar_shown =
      UsesSidebarLayout(view) && (!IsCompact(view) || host->reveal.revealed());
  if (sidebar_shown) {
    auto* strip = view->vertical_tab_strip_region_view_for_testing();
    auto* sidebar = VisibleSidebar(view);
    if (strip && sidebar && strip->IsDrawn() && sidebar->width() > 0 &&
        sidebar->height() > 0) {
      auto* anchor = strip->GetViewByID(kLibraryAnchorId);
      if (!anchor) {
        auto created = std::make_unique<views::View>();
        created->SetID(kLibraryAnchorId);
        created->SetProperty(views::kViewIgnoredByLayoutKey, true);
        created->SetCanProcessEventsWithinSubtree(false);
        created->SetFocusBehavior(views::View::FocusBehavior::NEVER);
        anchor = strip->AddChildView(std::move(created));
      }
      UpdateLibraryAnchor(view);
      return {
          .anchor_view = anchor,
          .anchor_rect = anchor->GetAnchorBoundsInScreen(),
          .arrow = GetFrameMode(view).right ? views::BubbleBorder::BOTTOM_RIGHT
                                            : views::BubbleBorder::BOTTOM_LEFT,
          .valid = true,
      };
    }
  }
  // Compact Mode with hidden sidebar (or a window without a sidebar): anchor
  // to the page's bottom left with no sidebar anchor view so SidebarReveal
  // does not move the sidebar.
  const gfx::Rect contents = view->contents_container()->GetBoundsInScreen();
  return {
      .anchor_view = nullptr,
      .anchor_rect = gfx::Rect(contents.x() + 12, contents.bottom() - 12, 0, 0),
      .arrow = views::BubbleBorder::BOTTOM_LEFT,
      .valid = true,
  };
}

namespace {
struct AutoShownWarningData : public base::SupportsUserData::Data {
  download::DownloadDangerType danger_type =
      download::DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS;
  download::DownloadItem::InsecureDownloadStatus insecure_status =
      download::DownloadItem::InsecureDownloadStatus::UNKNOWN;
};
int kAutoShownWarningKey = 0;
}  // namespace

bool CanAutoShowDownloadBubble(BrowserView* view, download::DownloadItem* item) {
  if (!view || !item)
    return false;
  auto* widget = view->GetWidget();
  if (!widget || !widget->IsVisible() || widget->IsMinimized())
    return false;
  auto* profile = Profile::FromBrowserContext(
      content::DownloadItemUtils::GetBrowserContext(item));
  if (view->GetProfile() != profile)
    return false;

  auto* contents = content::DownloadItemUtils::GetWebContents(item);
  auto* tab =
      contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
  auto* item_browser = tab ? tab->GetBrowserWindowInterface() : nullptr;
  const bool from_little =
      item_browser && WindowSpaces::From(item_browser).little();

  BrowserWindowInterface* best = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (!browser || browser->GetProfile() != profile)
          return true;
        const bool is_little = WindowSpaces::From(browser).little();
        if (from_little ? (browser != item_browser) : is_little)
          return true;
        auto* bv = BrowserView::GetBrowserViewForBrowser(browser);
        auto* w = bv ? bv->GetWidget() : nullptr;
        if (!bv || !w || !w->IsVisible() || w->IsMinimized())
          return true;
        best = browser;
        return false;
      });
  return best == view->browser();
}

bool WasDownloadWarningAutoShown(const download::DownloadItem* item) {
  if (!item)
    return false;
  auto* data = static_cast<const AutoShownWarningData*>(
      item->GetUserData(&kAutoShownWarningKey));
  return data && data->danger_type == item->GetDangerType() &&
         data->insecure_status == item->GetInsecureDownloadStatus();
}

void MarkDownloadWarningAutoShown(download::DownloadItem* item) {
  if (!item)
    return;
  auto data = std::make_unique<AutoShownWarningData>();
  data->danger_type = item->GetDangerType();
  data->insecure_status = item->GetInsecureDownloadStatus();
  item->SetUserData(&kAutoShownWarningKey, std::move(data));
}

void ClearDownloadWarningAutoShown(download::DownloadItem* item) {
  if (item)
    item->RemoveUserData(&kAutoShownWarningKey);
}

void LayoutOverlays(BrowserView* view) {
  if (auto* host = Get(view)) {
    host->SetBoundsRect(view->GetLocalBounds());
    host->UpdateNotice();
    if (auto* close = host->close_field_.get()) {
      close->SetVisible(WindowSpaces::From(host->window()).urlbar_only());
      close->SetBounds(view->width() - 42, 8, 34, 34);
    }
    if (auto* indicator = host->loading_bar())
      indicator->Position();
    if (auto* surface = host->surface()) {
      surface->SetBoundsRect(view->GetLocalBounds());
      surface->Position();
    }
    host->translate_bars.SyncPanes();
    host->space_color_picker.Relayout();
    host->reveal.Layout();
    UpdateLibraryAnchor(view);
    host->SyncZOrder();
  }
}
void OverlayTabChanged(BrowserView* view, content::WebContents* contents) {
  if (auto* host = Get(view))
    host->TabChanged(contents);
}
bool UsesSidebarLayout(BrowserView* view) {
#if BUILDFLAG(IS_MAC)
  // Layout can precede window registration and outlive the tab strip.
  // Read the frame policy directly from this view's widget.
  auto* widget = view->browser_widget();
  if (!widget || widget->IsClosed())
    return false;
  if (!widget->IsFullscreen())
    return true;
  auto* frame = widget->GetFrameView();
  return frame && view->GetIsNormalType() &&
         !frame->ShouldHideTopUIInFullscreen();
#else
  return !view->IsFullscreen();
#endif
}
bool IsCompact(views::View* view) {
  auto* host = Get(view);
  return host && host->compact && UsesSidebarLayout(host->view_) &&
         !WindowSpaces::From(host->window()).little();
}
SidebarPlacement GetSidebarPlacement(views::View* view) {
  auto* host = Get(view);
  return host ? host->reveal.placement() : SidebarPlacement();
}
Urlbar* FloatingUrlbar(BrowserView* view) {
  auto* host = view ? Get(view) : nullptr;
  return host ? host->bar() : nullptr;
}
views::WebView* FloatingToasts(BrowserView* view) {
  auto* host = view ? Get(view) : nullptr;
  return host ? host->toasts() : nullptr;
}
views::WebView* FloatingSpaceColorPicker(BrowserView* view) {
  auto* host = view ? Get(view) : nullptr;
  return host ? host->space_color_picker.overlay() : nullptr;
}
bool OpenSpaceColorPicker(BrowserView* view,
                          std::string space_id,
                          std::optional<gfx::Point> anchor) {
  auto* host = view ? Get(view) : nullptr;
  return host && host->space_color_picker.Open(space_id, anchor);
}
bool IsFloatingUrlbarOpen(Window* window) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* host = view ? Get(view) : nullptr;
  return host && host->bar() != nullptr;
}
bool OpenTabContextMenu(BrowserView* view,
                        const std::string& tab_id,
                        int x,
                        int y) {
  auto* host = Get(view);
  auto* tab = OpenTabData::Find(view->browser()->GetProfile(), tab_id);
  if (!host || !tab)
    return false;
  gfx::Point screen(x, y);
  views::View::ConvertPointToScreen(view, &screen);
  auto targets = MenuTargetIds(host->window(), tab);
  host->OpenMenu(TabMenuItems(host->window(), tab), screen,
                 base::BindOnce(&RunTabMenuItem, base::Unretained(view),
                                tab_id, std::move(targets)));
  return true;
}
std::optional<base::ListValue> ReadMenu(BrowserView* view) {
  auto* host = Get(view);
  if (!host || !host->menu_)
    return std::nullopt;
  return host->menu_->Describe();
}
bool ChooseMenuItem(BrowserView* view, const std::string& id) {
  auto* host = Get(view);
  return host && host->ChooseMenuItem(id);
}
void CloseTabContextMenu(BrowserView* view) {
  if (auto* host = Get(view))
    host->CloseMenu();
}
views::WebView* VisibleSidebar(BrowserView* view) {
  auto* host = Get(view);
  if (IsCompact(view) && !host->reveal.revealed())
    return nullptr;
  return static_cast<views::WebView*>(view->GetViewByID(kSidebarViewId));
}
bool BeginTabEdit(BrowserView* view, tabs::TabInterface* tab, bool new_folder) {
  auto* host = view ? Get(view) : nullptr;
  if (!host || !tab)
    return false;
  auto* browser = view->browser();
  auto& spaces = WindowSpaces::From(browser);
  const auto& data = OpenTabData::From(tab);
  if (spaces.little() || data.kind() == TabKind::kEssential ||
      data.lock_tab() || data.parent()) {
    return false;
  }
  if (!new_folder &&
      !browser->GetProfile()->GetPrefs()->GetBoolean("open.tabs.rename_tabs")) {
    return false;
  }
  if (new_folder &&
      (browser->GetProfile()->IsOffTheRecord() || tab->IsSplit() ||
       spaces.Locked(spaces.active()) || !SidebarRefusal(browser).empty())) {
    return false;
  }
  if (tab->GetBrowserWindowInterface() != browser) {
    ActivateInWindow(browser, tab);
  }
  auto* sidebar =
      static_cast<views::WebView*>(view->GetViewByID(kSidebarViewId));
  auto* ui = sidebar && sidebar->GetWebContents()
                 ? SidebarUI::ForContents(sidebar->GetWebContents())
                 : nullptr;
  if (!ui)
    return false;
  if (IsCompact(view))
    host->reveal.SetHold(Hold::kRenaming, true);
  sidebar->GetWebContents()->Focus();
  ui->BeginTabEdit(OpenTabData::Id(tab), new_folder);
  return true;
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
bool OpenBarFromStart(Window* window) {
  auto* host = Get(BrowserView::GetBrowserViewForBrowser(window));
  if (!host || !host->active() || host->panels.Find("welcome") ||
      !Urlbar::CanOpen(window, /*newtab=*/true))
    return false;
  if (!host->bar())
    host->Open(/*newtab=*/true);
  return true;
}
void CloseUrlbar(BrowserView* view, UrlbarClose reason) {
  auto* host = Get(view);
  auto* field = view->GetLocationBarView()->GetOmniboxView();
  host->saved_query.clear();
  const bool newtab = host->IsNewTabOpen();
  const bool retain = reason == UrlbarClose::kBlur && host->RetainDraftOnBlur();
  if (newtab &&
      (reason == UrlbarClose::kDismiss || reason == UrlbarClose::kBlur)) {
    host->saved_query = host->bar()->typed();
    host->clear_query.Start(
        FROM_HERE,
        base::Milliseconds(
            host->prefs()->GetInteger("open.urlbar.wait_to_clear")),
        base::BindOnce([](Host* host) { host->saved_query.clear(); },
                       base::Unretained(host)));
  }
  // A draft that stays in the address pill keeps only what the user typed.
  if (retain && field->GetText() != host->bar()->typed())
    field->SetUserText(host->bar()->typed(), false);
  auto* bar = host->bar();
  bar->Retire();
  if (reason == UrlbarClose::kReplace) {
    auto removed = host->RemoveChildViewT(bar);
  }
  if (newtab)
    WindowSpaces::From(host->window()).NotifyChanged();
  host->SyncZOrder();
  if (!retain)
    field->RevertAll();
  if (auto* loc = view->GetLocationBarView()) {
    loc->OnThemeChanged();
    loc->InvalidateLayout();
    loc->SchedulePaint();
    if (auto* omni = loc->omnibox_view())
      omni->SchedulePaint();
  }
  // Replacing a popup must not send a page focus request that can arrive
  // after the new editor has taken focus.
  if (reason != UrlbarClose::kReplace && host->active() &&
      !view->GetActiveContentsWebView()->Contains(
          view->GetFocusManager()->GetFocusedView()))
    host->active()->GetContents()->Focus();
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
       id == "compact-mode-show-sidebar" || id == "rename-tab"))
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
  if (id == "key_quitApplication" &&
      window->GetProfile()->GetPrefs()->GetBoolean("open.warn_on_quit_shortcut")) {
    const auto now = base::TimeTicks::Now();
    if (now >= host->quit_confirm_deadline) {
      host->quit_confirm_deadline = now + base::Seconds(2);
      ShowToast(view, "quit-confirm", " again to quit", binding->Chord(true));
      return true;
    }
    host->quit_confirm_deadline = {};
    if (host->toasts())
      host->toasts()->Hide("quit-confirm");
  }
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
    host->ToggleLibrary("", /*allow_hidden=*/false, /*keep_open=*/false);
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
    Unsplit(strip, *active->GetSplit());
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
    const auto* layout = id == "split-view-grid"         ? "grid"
                         : id == "split-view-horizontal" ? "hsep"
                                                         : "vsep";
    const auto error = panes.size() == 1 || id == "new-empty-split-view"
                           ? SplitWithNewTab(std::move(panes), layout)
                           : CreateSplit(std::move(panes), layout);
    if (error.empty())
      RecordMove(window->GetProfile(), kMoveSplit);
    return error.empty();
  }
  if (id == "compact-mode-toggle") {
    RecordMove(window->GetProfile(), kMoveCompact);
    host->prefs()->SetBoolean("open.compact", !host->compact);
  } else if (id == "compact-mode-show-sidebar") {
    if (!IsCompact(view))
      return false;
    host->reveal.SetHold(Hold::kUserShow,
                         !host->reveal.Holds(Hold::kUserShow));
  } else if (id == "new-tab" || id == "focusURLBar" || id == "focusURLBar2") {
    if (!Urlbar::CanOpen(window, id == "new-tab"))
      return false;
    if (id == "new-tab" &&
        (host->panels.Find("welcome") ||
         !host->prefs()->GetBoolean("open.urlbar.replace_newtab")))
      return chrome::ExecuteCommand(window, IDC_NEW_TAB);
    host->Open(id == "new-tab");
  } else if (id == "toggle-pin-tab") {
    return SetTabKind(host->active(), host->active()->IsPinned()
                                          ? TabKind::kNormal
                                          : TabKind::kPinned)
        .empty();
  } else if (id == "rename-tab") {
    return BeginTabEdit(view, active, /*new_folder=*/false);
  } else
    return Urlbar::Run(view, id);
  return true;
}
#if BUILDFLAG(IS_MAC)
Window* MenuTargetWindow(Profile* profile) {
  if (profile->IsGuestSession())
    profile = profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  Window* found = nullptr;
  bool last_active = true;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation([&](Window* window) {
    if (window->GetProfile() != profile)
      return true;
    const bool first = std::exchange(last_active, false);
    if (window->GetType() != Window::TYPE_NORMAL)
      return true;
    const auto& spaces = WindowSpaces::From(window);
    if (spaces.closing() || (spaces.little() && !first))
      return true;
    found = window;
    return false;
  });
  return found;
}
bool CanOpenNewTab(Window* window) {
  auto* host = Get(BrowserView::GetBrowserViewForBrowser(window));
  return host && host->active() && !host->panels.Find("welcome") &&
         Urlbar::CanOpen(window, /*newtab=*/true);
}
bool CanRunNewTabItem(gfx::NativeWindow window) {
  auto* view = BrowserView::GetBrowserViewForNativeWindow(window);
  if (!view)
    return false;
  if (view->GetIsNormalType())
    return chrome::IsCommandEnabled(view->browser(), IDC_NEW_TAB) &&
           CanOpenNewTab(view->browser());
  auto* target = MenuTargetWindow(view->browser()->GetProfile());
  return !target || CanOpenNewTab(target);
}
void RunNewTabItem(gfx::NativeWindow window) {
  auto* source = BrowserView::GetBrowserViewForNativeWindow(window)->browser();
  auto* target = source->GetType() == Window::TYPE_NORMAL
                     ? source
                     : MenuTargetWindow(source->GetProfile());
  if (!target) {
    chrome::NewEmptyWindow(source->GetProfile());
    return;
  }
  target->GetWindow()->Activate();
  RunAction(target, "new-tab");
}
bool IsTranslateFeatureAvailable() {
  return translate::IsFeatureAvailable();
}
#endif
bool OverlayKey(BrowserView* view, const input::NativeWebKeyboardEvent& key) {
  auto* host = Get(view);
  if (!host || !host->active())
    return false;
  host->waited_ = false;
  return host->Key(key);
}
void OverlayPointer(BrowserView* view, gfx::Point point, bool pressed) {
  auto* host = Get(view);
  if (!host)
    return;
  if (pressed) {
    if (auto* ctrl = site_control::SiteControlController::From(view->browser()))
      ctrl->OutsidePress(point);
    host->space_color_picker.OutsidePress(point);
  }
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
      CloseUrlbar(view, UrlbarClose::kBlur);
  } else if (pressed && !host->bar() && host->active()) {
    // A page press can clear native focus before Views reports the page as
    // focused. Finish the inline edit before that gap, without taking the
    // click away from the page or treating a window blur as a dismissal.
    auto* field = view->GetLocationBarView();
    if (field && field->IsFocusWithin() &&
        !WindowSpaces::From(host->window()).urlbar_only() &&
        !host->RetainDraftOnBlur() &&
        view->GetActiveContentsWebView()->Contains(
            view->GetEventHandlerForPoint(point)))
      field->GetOmniboxView()->RevertAll();
  }
  host->reveal.Pointer(point);
}
void AfterShortcut(BrowserView* view, base::OnceCallback<void(bool)> done) {
  auto* host = Get(view);
  if (host && host->pending && host->waited_)
    host->done.push_back(std::move(done));
  else
    std::move(done).Run(true);
}
base::ListValue TakeRevealFrames(BrowserView* view) {
  auto* host = Get(view);
  return host ? host->reveal.TakeFrames() : base::ListValue();
}
void ReadOverlays(BrowserView* view, base::DictValue& state) {
  auto* host = Get(view);
  if (!host) {
    state.Set("missing", base::ListValue().Append("compact"));
    return;
  }
  auto* sidebar = state.FindDict("sidebar");
  if (IsCompact(view))
    sidebar->Set("visible", host->reveal.revealed());
  sidebar->Set("reveal", host->reveal.State());
  state.Set("compact",
            base::DictValue()
                .Set("enabled", IsCompact(view))
                .Set("sidebar_held", host->reveal.Holds(Hold::kUserShow)));
  if (host->bar())
    state.Set("urlbar", host->bar()->State());
  if (host->toasts())
    host->toasts()->Append(*state.FindList("toasts"));
  state.Set("space_color",
            base::DictValue().Set("open", host->space_color_picker.IsOpen()));
  auto* page = host->surface();
  state.Set("crash_hold",
            base::DictValue()
                .Set("visible", page && page->HasCrashHold())
                .Set("tab", WindowSpaces::From(host->window()).crash_hold_tab()));
}
}  // namespace open_desktop
