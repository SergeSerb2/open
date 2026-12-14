#include "open/automation/commands.h"

#include <algorithm>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/json/string_escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/version_info/version_info.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_types.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "open/chromium_revision.h"
#include "open/sidebar_ui.h"
#include "open/surfaces.h"
#include "open/tab_actions.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/compositor/compositor.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/events/keycodes/keyboard_code_conversion.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace open_desktop::automation {
namespace {

using Window = BrowserWindowInterface;
using ModelTab = tabs::TabInterface;
using Dict = base::DictValue;
using List = base::ListValue;
using Value = base::Value;

struct Command {
  std::string_view name;
  std::string_view arguments;
};

// Required and optional argument types are validated before model lookup.
constexpr Command kCommands[] = {
    {"hello", ""},
    {"app.quit", ""},
    {"events.subscribe", "names:l"},
    {"window.list", ""},
    {"window.new", "synced:b?"},
    {"window.focus", "window:i"},
    {"window.close", "window:i"},
    {"sidebar.tree", "window:i"},
    {"ui.layout", "window:i"},
    {"ui.state", "window:i"},
    {"dialog.list", "window:i?"},
    {"tab.set_kind", "tab:s kind:s"},
    {"tab.move", "tab:s space:s"},
    {"space.create", "window:i name:s icon:s? container:s?"},
    {"space.activate", "window:i space:s"},
    {"folder.create", "tabs:l name:s parent:s?"},
    {"folder.set_collapsed", "folder:s collapsed:b"},
    {"session.status", "tab:s"},
    {"shortcuts.list", ""},
    {"tab.get", "tab:s window:i? history:b?"},
    {"tab.open", "window:i url:s space:s? container:s? foreground:b?"},
    {"tab.activate", "window:i tab:s"},
    {"tab.close", "tab:s"},
    {"tab.navigate", "tab:s url:s"},
    {"page.nonce.set", "tab:s"},
    {"page.nonce.get", "tab:s"},
    {"page.eval", "target:d js:s"},
#if BUILDFLAG(IS_MAC)
    {"input.key", "window:i chord:s repeat:i?"},
    {"input.type", "window:i text:s"},
    {"input.click", "window:i target:d modifiers:l? button:s? count:i?"},
#endif
};

constexpr std::string_view kPending[] = {
    "pref.set",
    "extensions.list",
    "split.create",
    "container.create",
    "command.run",
    "extensions.load_unpacked",
    "extensions.install_from_store",
    "extensions.open_popup",
    "dialog.respond",
    "capture.window",
#if !BUILDFLAG(IS_MAC)
    "input.key",
    "input.type",
    "input.click",
#endif
};

bool Valid(const Dict& args, std::string_view schema) {
  size_t found = 0;
  while (!schema.empty()) {
    auto field = schema.substr(0, schema.find(' '));
    schema.remove_prefix(std::min(field.size() + 1, schema.size()));
    const size_t colon = field.find(':');
    const auto* v = args.Find(field.substr(0, colon));
    if (!v) {
      if (field.back() == '?') {
        continue;
      }
      return false;
    }
    const char type = field[colon + 1];
    if ((type == 'i' && !v->is_int()) || (type == 's' && !v->is_string()) ||
        (type == 'l' && !v->is_list()) || (type == 'b' && !v->is_bool()) ||
        (type == 'd' && !v->is_dict())) {
      return false;
    }
    ++found;
  }
  return found == args.size();
}

Dict Hello() {
  List implemented;
  for (auto& command : kCommands) {
    implemented.Append(command.name);
  }
  implemented.Append("app.ready");
  implemented.Append("tab.load_finished");
  const auto version = version_info::GetVersionNumber();
  return Dict()
      .Set("protocol", 1)
      .Set("product", "Open Desktop")
      .Set("version", version)
      .Set("engine",
           Dict().Set("version", version).Set("commit", kChromiumRevision))
      .Set("os", version_info::GetOSType())
#if defined(ARCH_CPU_ARM64)
      .Set("arch", "arm64")
#elif defined(ARCH_CPU_X86_64)
      .Set("arch", "x64")
#endif
      .Set("implemented", std::move(implemented));
}

std::string Chord(const ui::Accelerator& accelerator) {
  std::string result;
  int modifiers = accelerator.modifiers();
  if (modifiers & ui::EF_PLATFORM_ACCELERATOR) {
    result += "Accel+";
    modifiers &= ~ui::EF_PLATFORM_ACCELERATOR;
  }
  if (modifiers & ui::EF_CONTROL_DOWN) {
    result += "Ctrl+";
  }
  if (modifiers & ui::EF_ALT_DOWN) {
    result += "Alt+";
  }
  if (modifiers & ui::EF_SHIFT_DOWN) {
    result += "Shift+";
  }
  if (modifiers & ui::EF_COMMAND_DOWN) {
    result += "Meta+";
  }
  if (accelerator.key_code() >= ui::VKEY_A &&
      accelerator.key_code() <= ui::VKEY_Z) {
    result += static_cast<char>('A' + accelerator.key_code() - ui::VKEY_A);
    return result;
  }
  ui::DomKey key;
  ui::KeyboardCode code;
  if (!ui::DomCodeToUsLayoutDomKey(
          ui::UsLayoutKeyboardCodeToDomCode(accelerator.key_code()), 0, &key,
          &code)) {
    return {};
  }
  return result + ui::KeycodeConverter::DomKeyToKeyString(key);
}

List Shortcuts() {
  // Map registered browser commands to the protocol's action names.
  // Unsupported commands have no binding to report.
  constexpr struct {
    std::string_view action;
    int command;
  } actions[] = {
      {"close-tab", IDC_CLOSE_TAB},
      {"close-window", IDC_CLOSE_WINDOW},
      {"new-tab", IDC_NEW_TAB},
      {"back", IDC_BACK},
      {"forward", IDC_FORWARD},
      {"next-tab", IDC_SELECT_NEXT_TAB},
      {"previous-tab", IDC_SELECT_PREVIOUS_TAB},
      {"duplicate-tab", IDC_DUPLICATE_TAB},
      {"key_savePage", IDC_SAVE_PAGE},
      {"openFileKb", IDC_OPEN_FILE},
      {"key_newNavigator", IDC_NEW_WINDOW},
      {"key_privatebrowsing", IDC_NEW_INCOGNITO_WINDOW},
      {"key_restoreLastClosedTabOrWindowOrSession", IDC_RESTORE_TAB},
      {"focusURLBar", IDC_FOCUS_LOCATION},
      {"key_quitApplication", IDC_EXIT},
      {"key_find", IDC_FIND},
      {"key_reload", IDC_RELOAD},
      {"key_preferences", IDC_OPTIONS},
      {"addBookmarkAsKb", IDC_BOOKMARK_THIS_TAB},
      {"key_openAddons", IDC_MANAGE_EXTENSIONS},
      {"printKb", IDC_PRINT},
  };
  auto entry = [](std::string_view action, List chords,
                  std::string_view conflict, bool locked) {
    return Dict()
        .Set("action", action)
        .Set("chords", std::move(chords))
        .Set("conflict", conflict)
        .Set("locked", locked);
  };
  List shortcuts;
  const auto mappings = GetAcceleratorList();
  for (const auto& [action, command] : actions) {
    List chords;
    auto add = [&](const ui::Accelerator& accelerator) {
      auto chord = Chord(accelerator);
      if (!chord.empty() && !std::ranges::contains(chords, Value(chord))) {
        chords.Append(std::move(chord));
      }
    };
#if BUILDFLAG(IS_MAC)
    ui::Accelerator accelerator;
    if (GetAcceleratorForCommandId(command, &accelerator)) {
      add(accelerator);
    }
#endif
    for (const auto& mapping : mappings) {
      if (mapping.command_id == command) {
        add(ui::Accelerator(mapping.keycode, mapping.modifiers));
      }
    }
    if (!chords.empty()) {
      shortcuts.Append(
          entry(action, std::move(chords),
                IsReservedCommand(command) ? "browser" : "website",
                command == IDC_CLOSE_TAB || command == IDC_CLOSE_WINDOW));
    }
  }
  const auto [select, cycle] = GetSpaceShortcutModifiers();
  for (int i = 1; i <= 10; ++i) {
    auto key = static_cast<ui::KeyboardCode>(ui::VKEY_0 + i % 10);
    shortcuts.Append(entry("space-switch-" + base::NumberToString(i),
                           List().Append(Chord(ui::Accelerator(key, select))),
                           "browser", false));
  }
  shortcuts.Append(
      entry("space-forward",
            List().Append(Chord(ui::Accelerator(ui::VKEY_RIGHT, cycle))),
            "browser", false));
  shortcuts.Append(
      entry("space-backward",
            List().Append(Chord(ui::Accelerator(ui::VKEY_LEFT, cycle))),
            "browser", false));
  return shortcuts;
}

int Id(Window* window) {
  return window->GetSessionID().id();
}

Window* FindWindow(int id) {
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (Id(window) == id) {
      return window;
    }
  }
  return nullptr;
}

ModelTab* FindTab(Window* scope, const std::string& id) {
  auto* tab = OpenTabData::Find(id);
  if (!tab) {
    return nullptr;
  }
  auto* owner = tab->GetBrowserWindowInterface();
  return owner && (!scope || owner == scope) &&
                 owner->GetTabStripModel()->ContainsTab(tab->GetHandle())
             ? tab
             : nullptr;
}

Window* FindFolderWindow(const std::string& id) {
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (WindowSpaces::From(window).FindFolder(id)) {
      return window;
    }
  }
  return nullptr;
}

Dict CreateFolderCommand(const Dict& args) {
  const auto& name = *args.FindString("name");
  const auto* parent_id = args.FindString("parent");
  Window* window = parent_id ? FindFolderWindow(*parent_id) : nullptr;
  if (parent_id && !window) {
    return Error("no_such_folder", *parent_id);
  }
  std::vector<ModelTab*> tabs;
  base::flat_set<std::string> seen;
  for (const auto& id : *args.FindList("tabs")) {
    if (!id.is_string() || !seen.insert(id.GetString()).second) {
      return Error("invalid_args", "Expected unique tab IDs");
    }
    auto* tab = FindTab(nullptr, id.GetString());
    if (!tab) {
      return Error("no_such_tab", id.GetString());
    }
    tabs.push_back(tab);
    if (!window) {
      window = tab->GetBrowserWindowInterface();
    }
  }
  if (!window || name.size() > 400) {
    return Error("invalid_args", "Expected a name and a tab or parent");
  }
  const auto* parent =
      parent_id ? WindowSpaces::From(window).FindFolder(*parent_id) : nullptr;
  auto result = CreateFolder(window, tabs, name, parent);
  if (!result.has_value()) {
    return Error("rejected", "Cannot create folder",
                 Dict().Set("reason", result.error()));
  }
  return Success(Value(Dict().Set("folder", *result)));
}

void SessionStatus(ModelTab* tab, Reply reply) {
  auto* service = SessionServiceFactory::GetForProfileIfExisting(
      tab->GetBrowserWindowInterface()->GetProfile());
  if (!service) {
    std::move(reply).Run(
        Success(Value(Dict().Set("save_seq", 0).Set("saved", Value()))));
    return;
  }
  service->ReadSavedTab(
      sessions::SessionTabHelper::IdForTab(tab->GetContents()),
      base::BindOnce(
          [](Reply done, int save_seq, const sessions::SessionTab* restored) {
            Value saved;
            if (restored) {
              List entries;
              for (const auto& nav : restored->navigations) {
                entries.Append(Dict().Set("url", nav.virtual_url().spec()));
              }
              saved = Value(
                  Dict()
                      .Set("entries", std::move(entries))
                      .Set("index", restored->normalized_navigation_index()));
            }
            std::move(done).Run(
                Success(Value(Dict()
                                  .Set("save_seq", save_seq)
                                  .Set("saved", std::move(saved)))));
          },
          std::move(reply)));
}

Dict Bounds(const gfx::Rect& rect) {
  return Dict()
      .Set("x", rect.x())
      .Set("y", rect.y())
      .Set("width", rect.width())
      .Set("height", rect.height());
}

bool Live(content::WebContents* contents) {
  return contents->GetPrimaryMainFrame()->IsRenderFrameLive();
}

Dict Describe(ModelTab* tab, bool history) {
  auto* contents = tab->GetContents();
  auto& controller = contents->GetController();
  const int window = Id(tab->GetBrowserWindowInterface());
  const auto& data = OpenTabData::From(tab);
  const bool essential = data.kind() == TabKind::kEssential;
  const auto& pin = data.pinned_entry();
  auto result =
      Dict()
          .Set("id", OpenTabData::Id(tab))
          .Set("window", window)
          .Set("live_in_window", window)
          .Set("kind", essential ? "essential"
                       : pin     ? "pinned"
                                 : "normal")
          .Set("space", essential ? Value() : Value(data.space()))
          .Set("folder", data.folder() ? Value(*data.folder()) : Value())
          .Set("container", "")
          .Set("title", contents->GetTitle())
          .Set("url", contents->GetLastCommittedURL().spec())
          .Set("active", tab->IsActivated())
          .Set("loaded", Live(contents))
          .Set("loading", contents->IsLoading())
          .Set("chrome_tab_id",
               sessions::SessionTabHelper::IdForTab(contents).id())
          .Set("glance_parent", Value())
          .Set("glance", Value());
  List missing;
  result.Set("pinned_url", pin ? Value(pin->virtual_url().spec()) : Value());
  result.Set("pinned_changed", data.Changed(tab->GetURL()));
  if (tab->IsSplit()) {
    missing.Append("split");
  } else {
    result.Set("split", Value());
  }
  if (!missing.empty()) {
    result.Set("missing", std::move(missing));
  }
  if (history) {
    List entries;
    for (int i = 0; i < controller.GetEntryCount(); ++i) {
      auto* entry = controller.GetEntryAtIndex(i);
      entries.Append(Dict()
                         .Set("url", entry->GetURL().spec())
                         .Set("title", entry->GetTitle()));
    }
    result.Set("history",
               Dict()
                   .Set("entries", std::move(entries))
                   .Set("index", controller.GetLastCommittedEntryIndex()));
  }
  return result;
}

bool HasRevealedTab(const PinnedItem& item, const Folder& folder) {
  return item.tab ? folder.revealed.contains(OpenTabData::Id(item.tab))
                  : std::ranges::any_of(item.children, [&](const auto& child) {
                      return HasRevealedTab(child, folder);
                    });
}

Dict PinnedNode(const PinnedItem& item, int level, const Folder* hidden_by) {
  if (item.tab) {
    return Dict()
        .Set("type", "tab")
        .Set("visible", !hidden_by || hidden_by->revealed.contains(
                                          OpenTabData::Id(item.tab)))
        .Set("tab", Describe(item.tab, false));
  }
  const auto& folder = *item.folder;
  const auto* ancestor = hidden_by          ? hidden_by
                         : folder.collapsed ? &folder
                                            : nullptr;
  List children;
  for (const auto& child : item.children) {
    children.Append(PinnedNode(child, level + 1, ancestor));
  }
  return Dict()
      .Set("type", "folder")
      .Set("id", folder.id)
      .Set("name", folder.name)
      .Set("collapsed", folder.collapsed)
      .Set("level", level)
      .Set("has_active", folder.collapsed && HasRevealedTab(item, folder))
      .Set("children", std::move(children));
}

Dict Tree(Window* window) {
  const auto& model = WindowSpaces::From(window);
  List spaces, essentials;
  for (const auto& space : model.all()) {
    List pinned, normal;
    for (auto* tab : *window->GetTabStripModel()) {
      const auto& data = OpenTabData::From(tab);
      if (data.kind() == TabKind::kEssential) {
        if (space.id == model.active()) {
          essentials.Append(Describe(tab, false));
        }
      } else if (data.kind() == TabKind::kNormal && data.space() == space.id) {
        normal.Append(Dict()
                          .Set("type", "tab")
                          .Set("visible", true)
                          .Set("tab", Describe(tab, false)));
      }
    }
    for (const auto& item : PinnedItems(window, space.id)) {
      pinned.Append(PinnedNode(item, 0, nullptr));
    }
    spaces.Append(Dict()
                      .Set("id", space.id)
                      .Set("name", space.name)
                      .Set("active", space.id == model.active())
                      .Set("icon", space.icon ? Value(*space.icon) : Value())
                      .Set("container", "")
                      .Set("pinned", std::move(pinned))
                      .Set("tabs", std::move(normal)));
  }
  return Dict()
      .Set("window", Id(window))
      .Set("active_space", model.active())
      .Set("spaces", std::move(spaces))
      .Set("essentials", std::move(essentials));
}

gfx::Rect ClientBounds(BrowserView* view, views::View* child) {
  auto bounds = child->GetBoundsInScreen();
  bounds.Offset(
      -view->GetWidget()->GetClientAreaBoundsInScreen().OffsetFromOrigin());
  return bounds;
}

void Layout(Window* window, Reply reply) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* widget = view->GetWidget();
  const auto client = widget->GetClientAreaBoundsInScreen();
  Dict regions;
  auto add = [&](std::string_view name, views::View* child) {
    if (child) {
      auto bounds = ClientBounds(view, child);
      regions.Set(name, Bounds(bounds).Set(
                            "visible", child->IsDrawn() && !bounds.IsEmpty()));
    }
  };
  add("sidebar", view->vertical_tab_strip_region_view_for_testing());
  add("toolbar", view->toolbar());
  add("urlbar", view->GetLocationBarView());
  add("content", view->GetActiveContentsWebView());
  if (ModelTab* active = window->GetTabStripModel()->GetActiveTab()) {
    add("pane:" + OpenTabData::Id(active), view->GetActiveContentsWebView());
  }
  auto reply_layout =
      Dict()
          .Set("scale", widget->GetCompositor()->device_scale_factor())
          .Set("client", Dict()
                             .Set("width", client.width())
                             .Set("height", client.height()))
          .Set("regions", std::move(regions));
  auto* sidebar =
      static_cast<views::WebView*>(view->GetViewByID(kSidebarViewId));
  auto* web_ui = sidebar ? sidebar->web_contents()->GetWebUI() : nullptr;
  if (!web_ui) {
    reply_layout.Set("missing", List().Append("regions.tab:*"));
    std::move(reply).Run(Success(Value(std::move(reply_layout))));
    return;
  }
  const auto sidebar_bounds = ClientBounds(view, sidebar);
  web_ui->GetController()->GetAs<SidebarUI>()->GetRowBounds(
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(
              [](Reply done, Dict layout, gfx::Rect bounds, bool drawn,
                 std::vector<mojom::SidebarRegionPtr> rows) {
                auto& row_regions = *layout.FindDict("regions");
                for (const auto& row : rows) {
                  row_regions.Set(row->id,
                                  Dict()
                                      .Set("x", bounds.x() + row->x)
                                      .Set("y", bounds.y() + row->y)
                                      .Set("width", row->width)
                                      .Set("height", row->height)
                                      .Set("visible", drawn && row->visible));
                }
                std::move(done).Run(Success(Value(std::move(layout))));
              },
              std::move(reply), std::move(reply_layout), sidebar_bounds,
              sidebar->IsDrawn()),
          std::vector<mojom::SidebarRegionPtr>()));
}

Dict State(Window* window) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* sidebar = view->vertical_tab_strip_region_view_for_testing();
  auto* bar = view->GetLocationBarView();
  ModelTab* active = window->GetTabStripModel()->GetActiveTab();
  auto state =
      Dict()
          .Set("window", Id(window))
          .Set("active_space", WindowSpaces::From(window).active())
          .Set("sidebar",
               Dict()
                   .Set("visible", sidebar && sidebar->IsDrawn())
                   .Set("width", sidebar ? sidebar->width() : 0)
                   .Set("expanded",
                        sidebar &&
                            !tabs::VerticalTabStripStateController::From(window)
                                 ->IsCollapsed())
                   .Set("side", "left"))
          .Set("urlbar",
               Dict()
                   .Set("open", bar && bar->IsFocusWithin())
                   .Set("floating", false)
                   .Set("newtab", false)
                   .Set("query", bar ? bar->GetOmniboxView()->GetText()
                                     : std::u16string()))
          .Set("glance", Value())
          .Set("missing", List()
                              .Append("compact")
                              .Append("toasts")
                              .Append("urlbar.search_mode")
                              .Append("urlbar.results"));
  const auto* focused = view->GetFocusManager()->GetFocusedView();
  const bool page =
      active && view->GetActiveContentsWebView()->Contains(focused);
  const char* area = bar && bar->IsFocusWithin()             ? "urlbar"
                     : sidebar && sidebar->Contains(focused) ? "sidebar"
                     : page                                  ? "page"
                                                             : "none";
  state.Set("focus",
            Dict()
                .Set("area", area)
                .Set("tab", page ? Value(OpenTabData::Id(active)) : Value()));
  if (active && active->IsSplit()) {
    state.FindList("missing")->Append("split");
  } else {
    state.Set("split", Value());
  }
  if (active) {
    state.Set("content", Dict()
                             .Set("tab", OpenTabData::Id(active))
                             .Set("live", Live(active->GetContents())));
  }
  return state;
}

Dict OpenTab(Window* window, const Dict& args) {
  const auto* space = args.FindString("space");
  auto& spaces = WindowSpaces::From(window);
  if (space && !spaces.Find(*space)) {
    return Error("no_such_space", *space);
  }
  const auto* container = args.FindString("container");
  if (container && !container->empty()) {
    return Error("not_implemented", "Containers",
                 Dict().Set("arg", "container").Set("value", *container));
  }
  GURL url(*args.FindString("url"));
  if (!url.is_valid()) {
    return Error("invalid_args", "Invalid URL");
  }
  // Assign a tab to its destination before selecting it. An intermediate
  // activation would replace the source Space's last selected tab.
  const bool foreground = args.FindBool("foreground").value_or(true);
  const bool other_space = space && *space != spaces.active();
  NavigateParams params(window, url, ui::PAGE_TRANSITION_TYPED);
  params.disposition =
      foreground && !other_space
          ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
          : ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  Navigate(&params);
  if (!params.navigated_or_inserted_contents) {
    return Error("rejected", "Tab was not opened",
                 Dict().Set("reason", "navigation"));
  }
  auto* tab = ModelTab::GetFromContents(params.navigated_or_inserted_contents);
  if (other_space) {
    MoveTab(tab, *spaces.Find(*space));
    if (foreground) {
      ActivateTab(tab);
    }
  }
  return Success(Value(Dict().Set("tab", OpenTabData::Id(tab))));
}

Dict TabCommand(std::string_view cmd, ModelTab* tab, const Dict& args) {
  auto* window = tab->GetBrowserWindowInterface();
  if (cmd == "tab.get") {
    return Success(
        Value(Describe(tab, args.FindBool("history").value_or(false))));
  }
  if (cmd == "tab.activate") {
    ActivateTab(tab);
  } else if (cmd == "tab.close") {
    CloseTab(tab);
  } else if (cmd == "tab.set_kind") {
    const auto& kind = *args.FindString("kind");
    if (kind != "pinned" && kind != "normal" && kind != "essential") {
      return Error("invalid_args", "Invalid kind");
    }
    auto reason = SetTabKind(tab, kind == "pinned"      ? TabKind::kPinned
                                  : kind == "essential" ? TabKind::kEssential
                                                        : TabKind::kNormal);
    if (!reason.empty()) {
      return Error("rejected", "Cannot change tab kind",
                   Dict().Set("reason", reason));
    }
  } else if (cmd == "tab.move") {
    const auto& id = *args.FindString("space");
    auto* space = WindowSpaces::From(window).Find(id);
    if (!space) {
      return Error("no_such_space", id);
    }
    if (tab->IsSplit() ||
        OpenTabData::From(tab).kind() == TabKind::kEssential) {
      return Error(
          "rejected", "Cannot move tab",
          Dict().Set("reason", tab->IsSplit() ? "split" : "essential"));
    }
    MoveTab(tab, *space);
  } else if (cmd == "tab.navigate") {
    GURL url(*args.FindString("url"));
    if (!url.is_valid()) {
      return Error("invalid_args", "Invalid URL");
    }
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = ui::PAGE_TRANSITION_TYPED;
    tab->GetContents()->GetController().LoadURLWithParams(params);
  }
  return Success();
}

// The renderer resolves geometry only. Dispatch goes through the owning
// browser window, including its hit testing and accelerator policy.
#if BUILDFLAG(IS_MAC)
void ClickAt(base::WeakPtr<Window> window,
             base::WeakPtr<ModelTab> tab,
             Dict args,
             Reply reply,
             Value geometry) {
  if (!window || !tab ||
      !window->GetTabStripModel()->ContainsTab(tab->GetHandle())) {
    return std::move(reply).Run(Error("no_such_tab", "Tab left window"));
  }
  if (geometry.is_none()) {
    return std::move(reply).Run(
        Error("no_such_element", "No matching element"));
  }
  auto* view = BrowserView::GetBrowserViewForBrowser(window.get());
  const bool sidebar =
      *args.FindDict("target")->FindString("surface") == "sidebar";
  auto* target = sidebar ? view->GetViewByID(kSidebarViewId)
                         : view->GetActiveContentsWebView();
  if (!target || !target->IsDrawn() || (!sidebar && !tab->IsActivated()) ||
      !geometry.is_dict()) {
    return std::move(reply).Run(Error("not_visible", "No visible target"));
  }
  auto bounds = ClientBounds(view, target);
  gfx::Point point = bounds.origin();
  point.Offset(geometry.GetDict().FindInt("x").value(),
               geometry.GetDict().FindInt("y").value());
  if (!bounds.Contains(point)) {
    return std::move(reply).Run(
        Error("not_visible", "Center outside viewport"));
  }
  std::move(reply).Run(SendClick(window.get(), point, args));
}

void Click(Window* window, ModelTab* tab, const Dict& args, Reply reply) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  const auto& target = *args.FindDict("target");
  const auto& surface = *target.FindString("surface");
  content::WebContents* contents = tab->GetContents();
  std::string selector;
  if (surface == "sidebar") {
    if (!OpenTabData::From(tab).Visible(WindowSpaces::From(window).active())) {
      return std::move(reply).Run(Error("not_visible", "Tab in another Space"));
    }
    auto* sidebar =
        static_cast<views::WebView*>(view->GetViewByID(kSidebarViewId));
    if (!sidebar || !sidebar->IsDrawn()) {
      return std::move(reply).Run(Error("not_visible", "Sidebar hidden"));
    }
    contents = sidebar->web_contents();
    selector = "[role=tab][data-id='" + OpenTabData::Id(tab) + "']";
  } else if (!tab->IsActivated()) {
    return std::move(reply).Run(
        Error("not_visible", "Tab has no visible pane"));
  } else if (!Live(contents)) {
    return std::move(reply).Run(Error("not_loaded", "Page unloaded"));
  } else if (surface == "pane") {
    auto bounds = ClientBounds(view, view->GetActiveContentsWebView());
    return std::move(reply).Run(SendClick(window, bounds.CenterPoint(), args));
  } else if (surface == "page" && target.FindString("selector")) {
    selector = *target.FindString("selector");
  } else {
    return std::move(reply).Run(Error("invalid_args", "Expected click target"));
  }
  std::string script = base::StrCat(
      {"(() => { const el = document.querySelector(",
       base::GetQuotedJSONString(selector),
       "); if (!el) return null; const r = el.getBoundingClientRect();"
       "if (!r.width || !r.height || !el.checkVisibility()) return false;"
       "return {x: Math.floor(r.x+r.width/2), y: Math.floor(r.y+r.height/2)}; "
       "})()"});
  contents->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      base::UTF8ToUTF16(script),
      base::BindOnce(&ClickAt, window->GetWeakPtr(), tab->GetWeakPtr(),
                     args.Clone(), std::move(reply)),
      ISOLATED_WORLD_ID_OPEN_AUTOMATION);
}
#endif

void RunScript(ModelTab* tab,
               std::string_view cmd,
               const Dict& args,
               Reply reply) {
  if (!Live(tab->GetContents())) {
    return std::move(reply).Run(Error("not_loaded", "Page unloaded"));
  }
  std::string script;
  if (cmd == "page.eval") {
    script = *args.FindString("js");
  } else if (cmd == "page.nonce.set") {
    script = "({nonce: document.documentElement.dataset.openNonce = '" +
             base::Uuid::GenerateRandomV4().AsLowercaseString() + "'})";
  } else {
    script =
        "document.documentElement.hasAttribute('data-open-nonce') ? "
        "({nonce: document.documentElement.dataset.openNonce}) : null";
  }
  tab->GetContents()->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      base::UTF8ToUTF16(script),
      base::BindOnce(
          [](Reply done, Value result) {
            std::move(done).Run(Success(std::move(result)));
          },
          std::move(reply)),
      ISOLATED_WORLD_ID_OPEN_AUTOMATION);
}

}  // namespace

Dict Success(Value result) {
  return Dict().Set("ok", true).Set("result", std::move(result));
}

Dict Error(std::string_view code, std::string_view message, Dict data) {
  return Dict()
      .Set("ok", false)
      .Set("error", Dict()
                        .Set("code", code)
                        .Set("message", message)
                        .Set("data", std::move(data)));
}

List Windows() {
  List windows;
  auto* focused = GlobalBrowserCollection::GetInstance()->GetActiveBrowser();
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    auto* active = window->GetTabStripModel()->GetActiveTab();
    auto* frame = window->GetWindow();
    windows.Append(Dict()
                       .Set("id", Id(window))
                       .Set("kind", window->GetType() == Window::TYPE_NORMAL
                                        ? "normal"
                                        : "popup")
                       .Set("synced", false)
                       .Set("focused", window == focused)
                       .Set("active_space", WindowSpaces::From(window).active())
                       .Set("active_tab",
                            active ? Value(OpenTabData::Id(active)) : Value())
                       .Set("bounds", Bounds(frame->GetBounds())));
  }
  return windows;
}

void Dispatch(std::string_view cmd, const Dict& args, Reply reply) {
  auto it = std::ranges::find(kCommands, cmd, &Command::name);
  if (it == std::end(kCommands)) {
    return std::move(reply).Run(Error(std::ranges::contains(kPending, cmd)
                                          ? "not_implemented"
                                          : "unknown_command",
                                      cmd));
  }
  if (!Valid(args, it->arguments)) {
    return std::move(reply).Run(Error("invalid_args", cmd));
  }
  if (cmd == "hello") {
    return std::move(reply).Run(Success(Value(Hello())));
  }
  if (cmd == "window.list") {
    return std::move(reply).Run(Success(Value(Windows())));
  }
  if (cmd == "folder.create") {
    return std::move(reply).Run(CreateFolderCommand(args));
  }
  if (cmd == "folder.set_collapsed") {
    const auto& id = *args.FindString("folder");
    auto* owner = FindFolderWindow(id);
    if (!owner) {
      return std::move(reply).Run(Error("no_such_folder", id));
    }
    WindowSpaces::From(owner).SetFolderCollapsed(owner, id,
                                                 *args.FindBool("collapsed"));
    return std::move(reply).Run(Success());
  }
  if (cmd == "shortcuts.list") {
    return std::move(reply).Run(Success(Value(Shortcuts())));
  }
  if (cmd == "window.new") {
    if (args.FindBool("synced").value_or(true)) {
      return std::move(reply).Run(
          Error("not_implemented", "Window sync",
                Dict().Set("arg", "synced").Set("value", true)));
    }
    auto* created =
        chrome::OpenEmptyWindow(ProfileManager::GetLastUsedProfile(), false);
    if (!created) {
      return std::move(reply).Run(Error("rejected", "Cannot open window",
                                        Dict().Set("reason", "window")));
    }
    return std::move(reply).Run(
        Success(Value(Dict().Set("window", Id(created)))));
  }

  Window* window = nullptr;
  if (auto id = args.FindInt("window")) {
    window = FindWindow(*id);
    if (!window) {
      return std::move(reply).Run(
          Error("no_such_window", cmd, Dict().Set("window", *id)));
    }
  }
  if (cmd == "dialog.list") {
    // Identify the empty state from the owning window and its tab-modal UI.
    // Do not invent IDs for dialogs that lack automation adapters.
    for (auto* owner : GetAllBrowserWindowInterfaces()) {
      if (window && owner != window) {
        continue;
      }
      auto* view = BrowserView::GetBrowserViewForBrowser(owner);
      for (views::Widget* widget : views::Widget::GetAllOwnedWidgets(
               view->GetWidget()->GetNativeView())) {
        if (widget->IsVisible() &&
            widget->widget_delegate()->AsDialogDelegate()) {
          return std::move(reply).Run(
              Error("not_implemented", "Dialog details"));
        }
      }
      for (auto* tab : *owner->GetTabStripModel()) {
        if (tab->IsBlocked()) {
          return std::move(reply).Run(
              Error("not_implemented", "Tab dialog details"));
        }
      }
    }
    return std::move(reply).Run(Success(Value(List())));
  }
  if (cmd == "space.create") {
    const auto& name = *args.FindString("name");
    const auto* icon = args.FindString("icon");
    std::optional<std::string> glyph;
    if (icon) {
      glyph = *icon;
    }
    if (!ValidSpace(name, glyph)) {
      return std::move(reply).Run(Error("invalid_args", "Invalid Space"));
    }
    if (auto* container = args.FindString("container");
        container && !container->empty()) {
      return std::move(reply).Run(
          Error("not_implemented", "Containers",
                Dict().Set("arg", "container").Set("value", *container)));
    }
    if (window->GetProfile()->IsOffTheRecord()) {
      return std::move(reply).Run(
          Error("rejected", "Private window",
                Dict().Set("reason", "private-window")));
    }
    auto id = WindowSpaces::From(window).Create(window, name, glyph);
    return std::move(reply).Run(Success(Value(Dict().Set("space", id))));
  }
  if (cmd == "space.activate") {
    const auto& id = *args.FindString("space");
    auto* space = WindowSpaces::From(window).Find(id);
    if (!space) {
      return std::move(reply).Run(Error("no_such_space", id));
    }
    ActivateSpace(window, *space);
    return std::move(reply).Run(Success());
  }
  if (cmd == "window.focus") {
    window->GetWindow()->Activate();
    return std::move(reply).Run(Success());
  }
  if (cmd == "window.close") {
    window->GetWindow()->Close();
    return std::move(reply).Run(Success());
  }
  if (cmd == "sidebar.tree") {
    return std::move(reply).Run(Success(Value(Tree(window))));
  }
  if (cmd == "ui.layout") {
    return Layout(window, std::move(reply));
  }
  if (cmd == "ui.state") {
    return std::move(reply).Run(Success(Value(State(window))));
  }
  if (cmd == "tab.open") {
    return std::move(reply).Run(OpenTab(window, args));
  }
#if BUILDFLAG(IS_MAC)
  if (cmd == "input.key") {
    return std::move(reply).Run(SendKey(window, args));
  }
  if (cmd == "input.type") {
    return std::move(reply).Run(SendText(window, *args.FindString("text")));
  }
#endif
  const auto* target = args.FindDict("target");
  if (target) {
    if (cmd == "page.eval" && target->FindString("popup")) {
      return std::move(reply).Run(Error("not_implemented", "Extension popup"));
    }
    if (!Valid(*target,
               cmd == "page.eval" ? "tab:s" : "surface:s tab:s selector:s?")) {
      return std::move(reply).Run(Error("invalid_args", "Invalid target"));
    }
  }
  const auto& id = *(target ? *target : args).FindString("tab");
  auto* tab = FindTab(window, id);
  if (!tab) {
    return std::move(reply).Run(
        Error("no_such_tab", cmd, Dict().Set("tab", id)));
  }
  if (cmd == "session.status") {
    return SessionStatus(tab, std::move(reply));
  }
#if BUILDFLAG(IS_MAC)
  if (cmd == "input.click") {
    return Click(window, tab, args, std::move(reply));
  }
#endif
  if (cmd.starts_with("page.")) {
    return RunScript(tab, cmd, args, std::move(reply));
  }
  std::move(reply).Run(TabCommand(cmd, tab, args));
}

}  // namespace open_desktop::automation
