#include "open/automation/commands.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "chrome/browser/browser_process.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_features.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/universal_optout/prefs.h"
#include "open/automation/frame_activity.h"
#include "open/device_sync.h"
#include "open/page_surface.h"
#include "open/share.h"
#include "open/sidebar_import.h"
#include "open/urlbar.h"
#include "open/window_drag.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/string_escape.h"
#include "base/memory/raw_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/version_info/version_info.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/view_ids.h"
#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/exclusive_access/browser_view_exclusive_access_context.h"
#endif
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/sessions/session_restore.h"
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
#include "chrome/browser/ui/views/app_menu/action_app_menu.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/browser/ui/views/infobars/infobar_container_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/views/extensions/extensions_toolbar_desktop.h"
#include "chrome/browser/ui/views/toolbar/app_menu_control.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/command_storage_manager.h"
#include "components/sessions/core/command_storage_read_status.h"
#include "components/sessions/core/session_service_commands.h"
#include "components/sessions/core/session_types.h"
#include "components/tabs/public/tab_interface.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/open_frame_activity.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "open/agents/agents.h"
#include "open/agents/prompt.h"
#include "open/automation/extensions.h"
#include "open/boosts.h"
#include "open/chrome_views.h"
#include "open/chromium_revision.h"
#include "open/live_folders.h"
#include "open/media_controls.h"
#include "open/archive.h"
#include "open/overlays.h"
#include "open/panels.h"
#include "open/peek.h"
#include "open/protected_media.h"
#include "open/shortcuts.h"
#include "open/sidebar_file.h"
#include "open/sidebar_store.h"
#include "open/sidebar_ui.h"
#include "open/site_control.h"
#include "open/space_routing.h"
#include "open/start_page.h"
#include "open/surfaces.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "open/tab_drag.h"
#include "open/translate/backends.h"
#include "open/translate/config.h"
#include "open/translate/controller.h"
#include "open/translate/prefs.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/ax_enum_util.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/platform/ax_platform_node.h"
#include "ui/accessibility/platform/ax_platform_node_delegate.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/ime/composition_text.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/events/keycodes/keyboard_code_conversion.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/menu/menu_item_view.h"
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
    {"pref.set", "name:s value:v"},
    {"archive.advance", "seconds:n jump:b?"},
    {"archive.wake", ""},
    {"archive.keeps", "tab:s"},
    {"archive.list",
     "window:i text:s? space:s? reason:n? offset:n? limit:n?"},
    {"archive.restore", "window:i ids:l space:s? select:b?"},
    {"archive.delete", "window:i ids:l"},
    {"archive.clear", "window:i"},
    {"library.toggle", "window:i tab:s?"},
    {"library.state", "window:i"},
    {"library.customize", "window:i enabled:b"},
    {"library.set_tab_hidden", "window:i tab:s hidden:b"},
    {"library.history_items", "window:i closed_tabs:b?"},
    {"library.history_restore", "window:i url:s"},
    {"library.rendered", "window:i selector:s"},
    {"downloads.bubble_state", "window:i"},
    {"downloads.allow_automatic", "window:i url:s"},
    {"little_window.open", "url:s? container:s?"},
    {"little_window.state", "window:i"},
    {"little_window.open_in_space", "window:i space:s?"},
    {"welcome.state", "window:i"},
    {"welcome.advance", "window:i select_essentials:v?"},
    {"welcome.activate", "window:i id:s"},
    {"welcome.back", "window:i"},
    {"welcome.import", "window:i"},
    {"settings.open", "pane:s?"},
    {"settings.state", ""},
    {"settings.filter", "query:s"},
    {"settings.select_layout", "layout:s"},
    {"settings.set_recommended_perf", "enabled:b"},
    {"settings.close", "native_button:b?"},
    {"settings.rendered", "selector:s"},
    {"settings.capture", "path:s"},
    {"popover.open", "window:i kind:s"},
    {"popover.state", "window:i"},
    {"about.stage_update", ""},
    {"about.open", ""},
    {"about.state", ""},
    {"about.copy_info", ""},
    {"about.close", "native_button:b?"},
    {"command.run", "window:i action:s"},
    {"window.list", ""},
    {"window.new", "synced:b?"},
    {"window.focus", "window:i"},
    {"window.close", "window:i"},
    {"sidebar.tree", "window:i"},
    {"ui.layout", "window:i"},
#if BUILDFLAG(IS_MAC)
    {"sidebar.minimum_width", "window:i restore:b?"},
    {"input.sidebar_move", "window:i x:i y:i"},
    {"input.menubar_progress", "window:i percent:i"},
    {"input.caption_drag", "window:i x:i y:i dx:i dy:i"},
#endif
    {"ui.reveal_frames", "window:i"},
    {"ui.state", "window:i"},
    {"ui.accessible", "window:i"},
    {"urlbar.notify", "window:i title:s description:s buttons:l"},
    {"migration.import_bookmarks", "window:i tree:l"},
    {"migration.import_arc_sidebar", "window:i sidebar_json:d profile_id:s?"},
    {"share.serialize_space", "window:i space:s"},
    {"share.parse_url", "url:s"},
    {"share.validate_document", "document:d"},
    {"share.overlay_state", "tab:s"},
    {"share.overlay_accept", "tab:s"},
    {"device_sync.project", "uploaded:d? profile:s?"},
    {"device_sync.apply", "records:l profile:s uploaded:d?"},
    {"sidebar.store", "window:i?"},
    {"sidebar.fault", "step:s count:i"},
    {"window_drag.drag_content", "window:i tab:s x:i y:i dx:i dy:i"},
    {"ui.rename_tab", "window:i tab:s text:s commit:b?"},
    {"ui.loading_indicator", "window:i"},
    {"ui.show_toast", "window:i kind:s"},
    {"integrations.show_panel", "window:i tab:s"},
    {"integrations.panel_action", "window:i action:s"},
    {"integrations.panel_state", "window:i"},
    {"integrations.set_pill", "tab:s enabled:b"},
    {"perf.idle_state", "window:i"},
    {"security.defaults", ""},
    {"ui.menu_bar", "window:i item:s"},
    {"ui.app_menu", "window:i item:s"},
    {"ui.context_menu", "window:i tab:s? action:s? id:s?"},
    {"dialog.list", "window:i?"},
    {"dialog.respond", "dialog:s button:s"},
    {"extensions.list", ""},
    {"extensions.load_unpacked", "path:s"},
    {"extensions.install_from_store", "id:s"},
    {"extensions.open_popup", "id:s window:i"},
    {"extensions.open_popup_api", "id:s window:i"},
    {"extensions.close_popup", "window:i"},
    {"extensions.pin", "id:s pinned:b"},
    {"extensions.move_pinned", "id:s index:i"},
    {"extensions.set_incognito", "id:s allowed:b"},
    {"extensions.row_state", "window:i"},
    {"tab.set_kind", "tab:s kind:s"},
    {"tab.move", "tab:s space:s"},
    {"sidebar.move",
     "window:i ids:l section:s space:s? folder:s? neighbor:s? before:b?"},
    {"split.create", "tabs:l layout:s"},
    {"space.create", "window:i name:s icon:s? container:s?"},
    {"space.activate", "window:i space:s"},
    {"folder.create", "tabs:l name:s parent:s?"},
    {"folder.set_collapsed", "folder:s collapsed:b"},
    {"container.create", "name:s"},
    {"capture.window", "window:i path:s"},
    {"capture.tab_drag", "window:i tab:s path:s"},
    {"session.restore", "window:i"},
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
    {"input.key", "window:i chord:s repeat:i? surface:s?"},
    {"input.type", "window:i text:s surface:s? composition:b?"},
    {"input.click", "window:i target:d modifiers:l? button:s? count:i?"},
    {"input.drag",
     "window:i from_x:i from_y:i to_x:i to_y:i steps:i? cancel:b?"},
    {"space_routing.set_rules", "rules:l default_external:s?"},
    {"space_routing.list_rules", ""},
    {"space_routing.match", "url:s from_external:b?"},
    {"space_routing.open_external", "window:i url:s"},
    {"boosts.create",
     "domain:s name:s? custom_css:s? enable_color_boost:b? smart_invert:b? "
     "zap_selectors:l? focus_selectors:l? font_family:s? text_case_override:s? "
     "auto_theme:b? size_override:n? dot_angle_deg:n? "
     "secondary_dot_angle_deg_delta:n? "
     "brightness:n? saturation:n? contrast:n? active:b?"},
    {"boosts.update",
     "domain:s id:s custom_css:s? enable_color_boost:b? smart_invert:b? "
     "zap_selectors:l? focus_selectors:l? font_family:s? text_case_override:s? "
     "auto_theme:b? size_override:n? dot_angle_deg:n? "
     "secondary_dot_angle_deg_delta:n? "
     "brightness:n? saturation:n? contrast:n? active:b?"},
    {"boosts.state", "domain:s"},
    {"boosts.import_shared", "domain:s custom_css:s zap_selectors:l?"},
    {"live_folder.create", "window:i type:s url:s name:s?"},
    {"live_folder.get", "folder:s"},
    {"live_folder.refresh", "folder:s"},
    {"site_control.open", "window:i"},
    {"site_control.close", "window:i"},
    {"site_control.state", "window:i"},
    {"site_control.copied_boost", "window:i id:s"},
    {"site_control.rendered", "window:i selector:s"},
    {"site_control.set_permission", "tab:s permission:s state:s"},
    {"site_control.toggle_permission", "window:i permission:s"},
    {"protected_media.state", "tab:s"},
    {"protected_media.respond", "tab:s button:s"},
    {"protected_media.set_enabled", "enabled:b"},
    {"agents.state", ""},
    {"agents.respond", "button:s level:s? remember:b?"},
    {"media.state", "window:i"},
    {"media.action", "window:i tab:s action:s"},
    {"essentials.list", "window:i"},
    {"translate.state", "tab:s"},
    {"translate.action", "tab:s action:s source:s? target:s? enabled:b?"},
    {"translate.models", "window:i action:s pair:s?"},
    {"translate.crash_engine", "window:i teardown:b?"},
};

std::vector<std::string> Strings(const List& list) {
  std::vector<std::string> strings;
  for (const auto& item : list) {
    if (item.is_string())
      strings.push_back(item.GetString());
  }
  return strings;
}

std::string_view TranslateStateName(mojom::TranslateState state) {
  switch (state) {
    case mojom::TranslateState::kNone:
      return "none";
    case mojom::TranslateState::kOffered:
      return "offered";
    case mojom::TranslateState::kNeedsDownload:
      return "needs_download";
    case mojom::TranslateState::kDownloading:
      return "downloading";
    case mojom::TranslateState::kTranslating:
      return "translating";
    case mojom::TranslateState::kTranslated:
      return "translated";
    case mojom::TranslateState::kFailed:
      return "failed";
  }
}

std::string_view TranslateErrorName(mojom::TranslateErrorCode code) {
  switch (code) {
    case mojom::TranslateErrorCode::kNone:
      return "none";
    case mojom::TranslateErrorCode::kFeatureDisabled:
      return "feature_disabled";
    case mojom::TranslateErrorCode::kUnsupportedPair:
      return "unsupported_pair";
    case mojom::TranslateErrorCode::kOfflineOrNetwork:
      return "offline_or_network";
    case mojom::TranslateErrorCode::kSignatureInvalid:
      return "signature_invalid";
    case mojom::TranslateErrorCode::kHashMismatch:
      return "hash_mismatch";
    case mojom::TranslateErrorCode::kDiskQuotaExceeded:
      return "disk_quota_exceeded";
    case mojom::TranslateErrorCode::kEngineCrashed:
      return "engine_crashed";
    case mojom::TranslateErrorCode::kCancelled:
      return "cancelled";
    case mojom::TranslateErrorCode::kUnknown:
      return "unknown";
  }
}

Dict TranslateStateDict(ModelTab* tab) {
  auto* contents = tab->GetContents();
  auto* window = tab->GetBrowserWindowInterface();
  auto* profile = window ? window->GetProfile() : nullptr;
  auto* controller =
      contents ? translate::TranslateController::FromWebContents(contents)
               : nullptr;
  auto* store = translate::GetModelBackend(profile);
  Dict out;
  out.Set("available", translate::IsFeatureAvailable());
  out.Set("command_enabled",
          window && chrome::SupportsCommand(window, IDC_SHOW_TRANSLATE) &&
              chrome::IsCommandEnabled(window, IDC_SHOW_TRANSLATE));
  out.Set("manifest_serial",
          store ? static_cast<double>(store->CachedManifestSerialForTesting())
                : 0.0);
  out.Set("last_manifest_error",
          store ? store->LastManifestErrorForTesting() : std::string());
  if (!controller) {
    out.Set("state", "none");
    out.Set("bar_open", false);
    return out;
  }
  auto model = controller->BuildBarModel();
  out.Set("state", TranslateStateName(model->state));
  out.Set("bar_open", controller->bar_open());
  out.Set("detected_lang", model->detected_lang);
  out.Set("source_lang", model->source_lang);
  out.Set("target_lang", model->target_lang);
  out.Set("page_host", model->page_host);
  out.Set("can_translate", model->can_translate);
  out.Set("download_bytes", static_cast<double>(model->download_bytes));
  out.Set("disk_bytes", static_cast<double>(model->disk_bytes));
  out.Set("downloaded_bytes", static_cast<double>(model->downloaded_bytes));
  out.Set("download_progress", static_cast<double>(model->download_progress));
  out.Set("translated_pieces", static_cast<int>(model->translated_pieces));
  out.Set("total_pieces", static_cast<int>(model->total_pieces));
  out.Set("always_translate_lang", model->always_translate_lang);
  out.Set("never_translate_lang", model->never_translate_lang);
  out.Set("never_translate_site", model->never_translate_site);
  out.Set("is_private_window", model->is_private_window);
  out.Set("error_code", TranslateErrorName(model->error_code));
  out.Set("error_message", model->error_message);
  out.Set("using_pivot", model->using_pivot);
  return out;
}

// Drives the Archive of the last used profile. `advance` moves the clock that
// decides when a tab is unused; real time and history keep theirs. With `jump`,
// that clock is set and no time passes.
void ArchiveCommand(std::string_view cmd,
                    Window* window,
                    const Dict& args,
                    Reply reply) {
  auto* archive = Archive::For(
      window ? window->GetProfile() : ProfileManager::GetLastUsedProfile());
  if (!archive) {
    return std::move(reply).Run(Error("rejected", "No Archive here",
                                      Dict().Set("reason", "private-window")));
  }
  if (cmd == "archive.advance") {
    archive->AdvanceForTesting(base::Seconds(*args.FindDouble("seconds")),
                               args.FindBool("jump").value_or(false));
    return std::move(reply).Run(Success());
  }
  if (cmd == "archive.wake") {
    archive->OnSuspend();
    archive->OnResume();
    return std::move(reply).Run(Success());
  }
  if (cmd == "archive.keeps") {
    auto* tab = OpenTabData::Find(*args.FindString("tab"));
    if (!tab)
      return std::move(reply).Run(Error("no_such_tab", "Unknown tab"));
    return std::move(reply).Run(Success(Value(
        Dict()
            .Set("reason", Archive::Keeps(tab))
            .Set("unused_seconds",
                 (UseClock() - OpenTabData::From(tab).last_used())
                     .InSecondsF()))));
  }
  if (cmd == "archive.list") {
    ArchiveQuery query;
    if (const auto* text = args.FindString("text"))
      query.text = base::UTF8ToUTF16(*text);
    if (const auto* space = args.FindString("space"))
      query.space = *space;
    query.reason = args.FindInt("reason").value_or(-1);
    query.offset = args.FindInt("offset").value_or(0);
    query.limit = args.FindInt("limit").value_or(100);
    return archive->Query(
        std::move(query), window,
        base::BindOnce([](ArchiveResult result) {
          List rows;
          for (const auto& row : result.rows) {
            rows.Append(Dict()
                            .Set("id", row.id)
                            .Set("title", row.title)
                            .Set("url", row.url)
                            .Set("space", row.space)
                            .Set("container", row.container)
                            .Set("has_icon", !row.icon.empty())
                            .Set("reason", static_cast<int>(row.reason)));
          }
          return Success(Value(Dict()
                                   .Set("total", result.total)
                                   .Set("all", result.all)
                                   .Set("rows", std::move(rows))));
        }).Then(std::move(reply)));
  }
  if (cmd == "archive.restore") {
    const auto* space = args.FindString("space");
    return archive->Restore(
        window, Strings(*args.FindList("ids")), space ? *space : std::string(),
        args.FindBool("select").value_or(false),
        base::BindOnce([](Archive::Restored restored) {
          List homeless;
          for (auto& id : restored.homeless)
            homeless.Append(std::move(id));
          List damaged;
          for (auto& id : restored.damaged)
            damaged.Append(std::move(id));
          return Success(Value(Dict()
                                   .Set("restored", restored.count)
                                   .Set("homeless", std::move(homeless))
                                   .Set("damaged", std::move(damaged))));
        }).Then(std::move(reply)));
  }
  auto done = base::BindOnce(std::move(reply), Success());
  if (cmd == "archive.delete")
    return archive->Delete(Strings(*args.FindList("ids")), std::move(done));
  archive->Clear(window, base::Time(), std::move(done));
}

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
        (type == 'n' && !v->is_int() && !v->is_double() && !v->is_string()) ||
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
  implemented.Append("dialog.opened");
  const auto version = version_info::GetVersionNumber();
  return Dict()
      .Set("protocol", 1)
      .Set("product", "Open Desktop")
      .Set("version", kOpenDesktopVersion)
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

List Shortcuts() {
  List shortcuts;
  for (const auto& item : ListShortcuts(ProfileManager::GetLastUsedProfile())) {
    List chords;
    for (const auto& chord : item.chords) {
      chords.Append(chord);
    }
    shortcuts.Append(Dict()
                         .Set("action", item.action)
                         .Set("chords", std::move(chords))
                         .Set("conflict", item.conflict)
                         .Set("locked", item.locked));
  }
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
  auto* tab = scope ? OpenTabData::Find(scope->GetProfile(), id)
                    : OpenTabData::Find(id);
  if (!tab) {
    return nullptr;
  }
  auto* owner = tab->GetBrowserWindowInterface();
  if (owner && (OpenTabData::From(tab).lock_tab() ||
                OpenTabData::From(tab).Locked(WindowSpaces::From(owner)))) {
    return nullptr;
  }
  return owner &&
                 (!scope || owner == scope ||
                  std::ranges::contains(SidebarTabs(scope), tab)) &&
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

Dict Describe(ModelTab* tab, Window* scope, bool history) {
  auto* contents = tab->GetContents();
  auto& controller = contents->GetController();
  auto* owner = tab->GetBrowserWindowInterface();
  const bool local = !scope || scope == owner;
  const auto& data = OpenTabData::From(tab);
  const bool essential = data.kind() == TabKind::kEssential;
  const auto& pin = data.pinned_entry();
  auto result =
      Dict()
          .Set("id", OpenTabData::Id(tab))
          .Set("window", Id(scope ? scope : owner))
          .Set("live_in_window", Id(owner))
          .Set("kind", essential ? "essential"
                       : pin     ? "pinned"
                                 : "normal")
          .Set("space", essential ? Value() : Value(data.space()))
          .Set("folder", data.folder() ? Value(*data.folder()) : Value())
          .Set("container", data.container())
          .Set("title", data.Title(tab))
          .Set("url", contents->GetLastCommittedURL().spec())
          .Set("active", IsActiveInWindow(scope ? scope : owner, tab))
          .Set("loaded", local && Live(contents))
          .Set("loading", local && contents->IsLoading())
          .Set("chrome_tab_id",
               sessions::SessionTabHelper::IdForTab(contents).id())
          .Set("glance_parent",
               data.parent() ? Value(OpenTabData::Id(data.parent())) : Value())
          .Set("glance",
               data.glance() ? Value(OpenTabData::Id(data.glance())) : Value());
  if (essential)
    result.Set("icon", data.icon());
  result.Set("pinned_url", pin ? Value(pin->virtual_url().spec()) : Value());
  result.Set("pinned_changed", data.Changed(tab));
  if (auto split = tab->GetSplit()) {
    auto panes = SplitPanes(tab);
    result.Set(
        "split",
        Dict()
            .Set("id", split->ToString())
            .Set("index", static_cast<int>(std::ranges::find(panes, tab) -
                                           panes.begin())));
  } else {
    result.Set("split", Value());
  }
  if (history) {
    List entries;
    for (int i = 0; i < controller.GetEntryCount(); ++i) {
      auto* entry = controller.GetEntryAtIndex(i);
      // Session serialization records the user-facing navigation URL. This
      // differs from the implementation URL for pages such as New Tab.
      entries.Append(Dict()
                         .Set("url", entry->GetVirtualURL().spec())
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

Dict PinnedNode(Window* window,
                const PinnedItem& item,
                int level,
                const Folder* hidden_by) {
  if (item.tab && item.tab->IsSplit()) {
    List members;
    for (auto* pane : SplitPanes(item.tab)) {
      members.Append(Describe(pane, window, false));
    }
    return Dict()
        .Set("type", "split")
        .Set("id", item.tab->GetSplit()->ToString())
        .Set("layout", SplitLayout(item.tab))
        .Set("tabs", std::move(members));
  }
  if (item.tab) {
    return Dict()
        .Set("type", "tab")
        .Set("visible", !hidden_by || hidden_by->revealed.contains(
                                          OpenTabData::Id(item.tab)))
        .Set("tab", Describe(item.tab, window, false));
  }
  const auto& folder = *item.folder;
  const auto* ancestor = hidden_by          ? hidden_by
                         : folder.collapsed ? &folder
                                            : nullptr;
  List children;
  for (const auto& child : item.children) {
    if (!child.tab || !child.tab->IsSplit() ||
        SplitPanes(child.tab).front() == child.tab) {
      children.Append(PinnedNode(window, child, level + 1, ancestor));
    }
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
  auto tabs = SidebarTabs(window);
  for (const auto& space : model.all()) {
    List pinned, normal;
    for (auto* tab : tabs) {
      const auto& data = OpenTabData::From(tab);
      if (data.parent()) {
        continue;
      }
      if (data.kind() == TabKind::kEssential) {
        if (space.id == model.active() && data.Visible(model)) {
          essentials.Append(Describe(tab, window, false));
        }
      } else if (data.kind() == TabKind::kNormal && data.space() == space.id &&
                 !data.Locked(model)) {
        auto& section = normal;
        if (auto split = tab->GetSplit()) {
          auto panes = SplitPanes(tab);
          if (panes.front() == tab) {
            List members;
            for (auto* pane : panes) {
              members.Append(Describe(pane, window, false));
            }
            section.Append(Dict()
                               .Set("type", "split")
                               .Set("id", split->ToString())
                               .Set("layout", SplitLayout(tab))
                               .Set("tabs", std::move(members)));
          }
        } else {
          section.Append(Dict()
                             .Set("type", "tab")
                             .Set("visible", true)
                             .Set("tab", Describe(tab, window, false)));
        }
      }
    }
    if (!model.Locked(space.id)) {
      for (const auto& item : PinnedItems(window, space.id)) {
        if (!item.tab || !item.tab->IsSplit() ||
            SplitPanes(item.tab).front() == item.tab) {
          pinned.Append(PinnedNode(window, item, 0, nullptr));
        }
      }
    }
    spaces.Append(Dict()
                      .Set("id", space.id)
                      .Set("name", space.name)
                      .Set("active", space.id == model.active())
                      .Set("lock_enabled",
                           model.lock() && model.lock()->Enabled(space.id))
                      .Set("locked", model.Locked(space.id))
                      .Set("icon", space.icon ? Value(*space.icon) : Value())
                      .Set("container", space.container)
                      .Set("theme", space.theme_json)
                      .Set("pinned", std::move(pinned))
                      .Set("tabs", std::move(normal)));
  }
  return Dict()
      .Set("window", Id(window))
      .Set("active_space", model.active())
      .Set("spaces", std::move(spaces))
      .Set("essentials", std::move(essentials));
}

// What the system gives to a screen reader, from `native` down.
Dict AccessibleTree(gfx::NativeViewAccessible native) {
  Dict tree;
  auto* node = ui::AXPlatformNode::FromNativeViewAccessible(native);
  if (!node)
    return tree;
  auto* delegate = node->GetDelegate();
  const auto& data = delegate->GetData();
  tree.Set("role", ui::ToString(data.role));
  for (const auto& [key, attribute] :
       {std::pair("name", ax::mojom::StringAttribute::kName),
        std::pair("description", ax::mojom::StringAttribute::kDescription),
        std::pair("keys", ax::mojom::StringAttribute::kKeyShortcuts)}) {
    if (data.HasStringAttribute(attribute))
      tree.Set(key, data.GetStringAttribute(attribute));
  }
  List children;
  for (size_t i = 0; i < delegate->GetChildCount(); ++i) {
    auto child = delegate->ChildAtIndex(i);
    auto* child_node = ui::AXPlatformNode::FromNativeViewAccessible(child);
    // A hidden view stays in the tree, and a screen reader skips it.
    if (child_node && !child_node->GetDelegate()->IsInvisibleOrIgnored())
      children.Append(AccessibleTree(child));
  }
  tree.Set("children", std::move(children));
  return tree;
}

gfx::Rect ClientBounds(BrowserView* view, views::View* child) {
  auto bounds = child->GetBoundsInScreen();
  bounds.Offset(
      -view->GetWidget()->GetClientAreaBoundsInScreen().OffsetFromOrigin());
  return bounds;
}

void Layout(Window* window, Reply reply) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* widget = view ? view->GetWidget() : nullptr;
  if (!widget || widget->IsClosed() || !view->browser_widget())
    return std::move(reply).Run(Error("no_such_window", "Window closed"));
  widget->LayoutRootViewIfNecessary();
  const auto client = widget->GetClientAreaBoundsInScreen();
  Dict regions;
  auto add = [&](std::string_view name, views::View* child) {
    if (child) {
      auto bounds = ClientBounds(view, child);
      regions.Set(name, Bounds(bounds).Set(
                            "visible", child->IsDrawn() && !bounds.IsEmpty()));
    }
  };
  // A hidden Compact Mode sidebar keeps its final bounds.
  auto* sidebar =
      static_cast<views::WebView*>(view->GetViewByID(kSidebarViewId));
  if (!sidebar || !view->vertical_tab_strip_region_view_for_testing() ||
      !view->toolbar()) {
    return std::move(reply).Run(Error("not_visible", "No sidebar layout"));
  }
  const bool sidebar_visible = sidebar->IsDrawn() && VisibleSidebar(view);
  add("sidebar", view->vertical_tab_strip_region_view_for_testing());
  regions.FindDict("sidebar")->Set("visible", sidebar_visible);
  // The address toolbar is the row containing the native URL field.
  if (auto* field = view->GetLocationBarView())
    add("toolbar", field->parent());
  else
    add("toolbar", view->toolbar());
  add("urlbar", view->GetLocationBarView());
  if (auto* ext_row = view->toolbar()->extensions_container_for_testing()) {
    add("extensions_row", ext_row);
    if (auto* model = ToolbarActionsModel::Get(window->GetProfile())) {
      for (const auto& id : model->pinned_action_ids()) {
        add("extension:" + id, ext_row->GetViewForId(id));
      }
    }
  }
#if BUILDFLAG(IS_MAC)
  auto* toolbar = view->toolbar();
  add("sidebar_body", sidebar);
  if (auto* menu = toolbar->GetViewByID(VIEW_ID_APP_MENU)) {
    add("menu", menu);
    regions.FindDict("menu")->Set("inner_width", menu->GetContentsBounds().width());
  }
  add("toggle", toolbar->GetViewByID(kToggleButtonId));
  add("back", toolbar->GetViewByID(kBackButtonId));
  add("forward", toolbar->GetViewByID(kForwardButtonId));
  add("reload", toolbar->GetViewByID(kReloadButtonId));
#endif
  add("glance", view->GetViewByID(kGlanceFrameId));
  add("content", view->multi_contents_view());
  add("infobar", view->infobar_container());
  add("side_panel", view->side_panel());
  for (auto* pane : view->GetAllVisibleContentsWebViews()) {
    if (auto* contents = pane->web_contents()) {
      views::View* container =
          pane->parent() ? pane->parent() : static_cast<views::View*>(pane);
      add("pane:" + OpenTabData::Id(contents), container);
      if (auto* pane_container =
              view->multi_contents_view()->GetContentsContainerViewFor(contents))
        add("header:" + OpenTabData::Id(contents), pane_container->split_pane_header());
    }
  }
  auto reply_layout =
      Dict()
          .Set("scale", widget->GetCompositor()->device_scale_factor())
          .Set("client", Dict()
                             .Set("width", client.width())
                             .Set("height", client.height()))
          .Set("regions", std::move(regions));
#if BUILDFLAG(IS_MAC)
  if (auto* page = view->multi_contents_view()->GetActiveContentsView();
      page && page->layer()) {
    const auto& radii = page->GetBackgroundRadii();
    reply_layout.Set("page_corners", List()
                                         .Append(radii.upper_left())
                                         .Append(radii.upper_right())
                                         .Append(radii.lower_right())
                                         .Append(radii.lower_left()));
  }
  reply_layout.Set("buttons", WindowButtonFrames(widget));
  reply_layout.Set("fullscreen", view->IsFullscreen());
  reply_layout.Set("screen", MacScreenGeometry(view));
  if (auto* access = BrowserViewExclusiveAccessContext::From(window))
    reply_layout.Set("exit_notice", access->IsExclusiveAccessBubbleDisplayed());
  auto* focused_view = view->GetFocusManager()->GetFocusedView();
  const bool side_panel_focused = view->side_panel() && focused_view &&
                                  view->side_panel()->Contains(focused_view);
  reply_layout.Set("side_panel_focused", side_panel_focused);
  reply_layout.Set("toolbar_in_window", view->toolbar()->GetWidget() == widget);
  reply_layout.Set("anchors_in_window", view->GetWidgetForAnchoring() == widget);
#endif
  auto* ui = SidebarUI::ForContents(sidebar->web_contents());
  if (!ui) {
    reply_layout.Set("missing", List().Append("regions.tab:*"));
    std::move(reply).Run(Success(Value(std::move(reply_layout))));
    return;
  }
  const auto sidebar_bounds = ClientBounds(view, sidebar);
  using Rows = std::optional<std::vector<mojom::SidebarRegionPtr>>;
  ui->GetRowBounds(mojo::WrapCallbackWithDefaultInvokeIfNotRun(
      base::BindOnce(
          [](Reply done, Dict layout, gfx::Rect bounds, bool drawn, Rows rows) {
            auto& row_regions = *layout.FindDict("regions");
            if (!rows) {
              layout.Set("missing", List().Append("regions.tab:*"));
              return std::move(done).Run(Success(Value(std::move(layout))));
            }
            for (const auto& row : *rows) {
              std::string_view id(row->id);
              const bool named = id == "space_switcher" ||
                                 id == "media_controls" || id == "new_tab";
              const bool uuid_row =
                  (id.starts_with("tab:") || id.starts_with("folder:")) &&
                  base::Uuid::ParseLowercase(id.substr(id.find(':') + 1))
                      .is_valid();
              if ((!named && !uuid_row) || !std::isfinite(row->x) ||
                  !std::isfinite(row->y) || !std::isfinite(row->width) ||
                  !std::isfinite(row->height) || row->width < 0 ||
                  row->height < 0) {
                return std::move(done).Run(
                    Error("internal", "Invalid sidebar bounds"));
              }
              // An element with no CSS box has no position to translate.
              const bool has_box = row->width || row->height;
              row_regions.Set(row->id,
                              Dict()
                                  .Set("x", has_box ? bounds.x() + row->x : 0)
                                  .Set("y", has_box ? bounds.y() + row->y : 0)
                                  .Set("width", row->width)
                                  .Set("height", row->height)
                                  .Set("visible", drawn && row->visible));
            }
            std::move(done).Run(Success(Value(std::move(layout))));
          },
          std::move(reply), std::move(reply_layout), sidebar_bounds,
          sidebar_visible),
      Rows()));
}

bool WriteSnapshotPng(base::FilePath path, SkBitmap bitmap) {
  auto png = gfx::PNGCodec::EncodeBGRASkBitmap(bitmap, false);
  if (!png) {
    return false;
  }
  if (!path.DirName().empty() && !base::CreateDirectory(path.DirName())) {
    return false;
  }
  return base::WriteFile(path, *png);
}

void CaptureTabDrag(base::WeakPtr<Window> owner,
                    std::string id,
                    std::string path,
                    Reply reply,
                    Dict layout) {
  if (!layout.FindBool("ok").value())
    return std::move(reply).Run(std::move(layout));
  if (!owner || !FindTab(owner.get(), id))
    return std::move(reply).Run(Error("no_such_tab", "Tab closed"));
  auto* view = BrowserView::GetBrowserViewForBrowser(owner.get());
  const auto* row = layout.FindDictByDottedPath("result.regions.tab:" + id);
  if (!view || !row || !row->FindBool("visible").value_or(false))
    return std::move(reply).Run(Error("not_visible", "No visible tab row"));
  // Layout reports CSS pixels as doubles. Match dragOut's rounding.
  SkBitmap picture = TabDragPictureForTesting(
      view, id, base::ClampRound(row->FindDouble("width").value()),
      base::ClampRound(row->FindDouble("height").value()));
  if (picture.drawsNothing())
    return std::move(reply).Run(Error("not_visible", "No drag picture"));
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&WriteSnapshotPng, base::FilePath::FromUTF8Unsafe(path),
                     std::move(picture)),
      base::BindOnce(
          [](Reply done, bool wrote) {
            std::move(done).Run(wrote ? Success()
                                      : Error("internal", "Failed to write PNG"));
          },
          std::move(reply)));
}

void CaptureLayout(base::WeakPtr<Window> owner,
                   std::string path,
                   Reply reply,
                   Dict layout) {
  if (!layout.FindBool("ok").value())
    return std::move(reply).Run(std::move(layout));
  if (!owner)
    return std::move(reply).Run(Error("no_such_window", "Window closed"));
  auto* window = owner.get();
  if (path.empty()) {
    return std::move(reply).Run(Error("invalid_args", "Empty capture path"));
  }
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* widget = view->GetWidget();
  widget->LayoutRootViewIfNecessary();
  auto* layer = widget->GetLayer();
  auto* compositor = widget->GetCompositor();
  if (!layer || !compositor) {
    return std::move(reply).Run(Error("internal", "No compositor layer"));
  }
  const double scale = compositor->device_scale_factor();
  auto request = std::make_unique<viz::CopyOutputRequest>(
      viz::CopyOutputRequest::ResultFormat::RGBA,
      viz::CopyOutputRequest::ResultDestination::kSystemMemory,
      base::BindOnce(
          [](base::WeakPtr<Window> window, std::string path, double scale,
             Value layout, Reply reply,
             std::unique_ptr<viz::CopyOutputResult> result) {
            if (!window) {
              return std::move(reply).Run(
                  Error("no_such_window", "Window closed"));
            }
            if (!result || result->IsEmpty()) {
              return std::move(reply).Run(
                  Error("internal", "Empty compositor snapshot"));
            }
            auto scoped = result->ScopedAccessSkBitmap();
            SkBitmap source = scoped.GetOutScopedBitmap();
            if (!source.readyToDraw()) {
              return std::move(reply).Run(
                  Error("internal", "Invalid snapshot bitmap"));
            }
            SkBitmap copy;
            if (!copy.tryAllocPixels(source.info()) ||
                !source.readPixels(copy.info(), copy.getPixels(),
                                   copy.rowBytes(), 0, 0)) {
              return std::move(reply).Run(
                  Error("internal", "Failed to copy snapshot bitmap"));
            }
            auto file = base::FilePath::FromUTF8Unsafe(path);
            base::ThreadPool::PostTaskAndReplyWithResult(
                FROM_HERE, {base::MayBlock()},
                base::BindOnce(&WriteSnapshotPng, std::move(file),
                               std::move(copy)),
                base::BindOnce(
                    [](base::WeakPtr<Window> window, std::string path,
                       double scale, Value layout, Reply reply, bool wrote) {
                      if (!wrote) {
                        return std::move(reply).Run(
                            Error("internal", "Failed to write PNG"));
                      }
                      if (!window) {
                        return std::move(reply).Run(
                            Error("no_such_window", "Window closed"));
                      }
                      std::move(reply).Run(Success(
                          Value(Dict()
                                    .Set("path", std::move(path))
                                    .Set("scale", scale)
                                    .Set("layout", std::move(layout)))));
                    },
                    window, std::move(path), scale, std::move(layout),
                    std::move(reply)));
          },
          window->GetWeakPtr(), path, scale, std::move(*layout.Find("result")),
          std::move(reply)));
#if defined(USE_AURA) || BUILDFLAG(IS_MAC)
  // The render pass can include layers outside the window, such as the
  // offscreen sidebar in Compact Mode.
  request->set_area(
      gfx::Rect(gfx::ScaleToRoundedSize(layer->bounds().size(), scale)));
#endif
  request->set_result_task_runner(
      base::SequencedTaskRunner::GetCurrentDefault());
  layer->RequestCopyOfOutput(std::move(request));
  compositor->ScheduleFullRedraw();
}

// A transient blank is not an addressable Open tab.
Value SelectedTabId(ModelTab* tab) {
  return tab && !OpenTabData::From(tab).lock_tab() ? Value(OpenTabData::Id(tab))
                                                   : Value();
}

Dict State(Window* window) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* sidebar = view->vertical_tab_strip_region_view_for_testing();
  auto* bar = view->GetLocationBarView();
  ModelTab* active = window->GetTabStripModel()->GetActiveTab();
  auto& spaces = WindowSpaces::From(window);
  auto* vertical = tabs::VerticalTabStripStateController::From(window);
  const bool sidebar_visible = sidebar && sidebar->IsDrawn();
  const int sidebar_width = sidebar_visible ? sidebar->width()
                            : vertical      ? vertical->GetUncollapsedWidth()
                                            : 0;
  // Read-only observations for real OS prompt checkpoints. Authentication
  // and lock state transitions have no socket command.
  auto* lock = spaces.lock();
  auto state =
      Dict()
          .Set("window", Id(window))
          .Set("active_space", spaces.active())
          .Set("space_lock",
               Dict()
                   .Set("supported", lock != nullptr)
                   .Set("enabled", lock && lock->Enabled(spaces.active()))
                   .Set("locked", spaces.Locked(spaces.active()))
                   .Set("blank", active &&
                                     OpenTabData::From(active).lock_tab() &&
                                     active->GetContents()
                                         ->GetLastCommittedURL()
                                         .is_empty() &&
                                     spaces.placeholder_tab().empty())
                   .Set("pending", lock && lock->pending())
                   .Set("settling", spaces.lock_state.settle.IsRunning())
                   .Set("auth_error", lock && lock->auth_error())
                   .Set("requests", lock ? lock->requests() : 0))
          .Set("sidebar",
               Dict()
                   .Set("visible", sidebar_visible)
                   .Set("width", sidebar_width)
                   .Set("expanded", vertical && !vertical->IsCollapsed())
                   .Set("side", GetFrameMode(view).right ? "right" : "left"))
          .Set("urlbar",
               Dict()
                   .Set("open", bar && bar->IsFocusWithin())
                   .Set("floating", false)
                   .Set("newtab", false)
                   .Set("query", bar ? bar->GetOmniboxView()->GetText()
                                     : std::u16string()))
          .Set("glance", Value());
  state.FindDict("urlbar")->Set("search_mode", Value());
  state.FindDict("urlbar")->Set("results", List());
  auto* parent = active ? OpenTabData::From(active).parent() : nullptr;
  if (parent) {
    state.Set("glance",
              Dict()
                  .Set("tab", OpenTabData::Id(active))
                  .Set("parent", OpenTabData::Id(parent))
                  .Set("parent_interactive",
                       GlanceParentInteractive(view->multi_contents_view()))
                  .Set("depth", static_cast<int>(
                                    OpenTabData::From(parent).peeks().size())));
  }
  const auto* focused = view->GetFocusManager()->GetFocusedView();
  const bool page =
      active && view->GetActiveContentsWebView()->Contains(focused);
  const char* area = bar && bar->IsFocusWithin()             ? "urlbar"
                     : sidebar && sidebar->Contains(focused) ? "sidebar"
                     : page && parent                        ? "glance"
                     : page                                  ? "page"
                                                             : "none";
  state.Set("focus", Dict()
                         .Set("area", area)
                         .Set("tab", page ? SelectedTabId(active) : Value()));
  List toasts;
  state.Set("toasts", std::move(toasts));
  List bubbles;
  if (auto* widget = view->GetWidget()) {
    for (views::Widget* owned :
         views::Widget::GetAllOwnedWidgets(widget->GetNativeView())) {
      if (owned->IsVisible() && owned->widget_delegate() &&
          owned->widget_delegate()->AsBubbleDialogDelegate()) {
        bubbles.Append(
            base::UTF16ToUTF8(owned->widget_delegate()->GetWindowTitle()));
      }
    }
  }
  state.Set("bubbles", std::move(bubbles));
  ReadOverlays(view, state);
  ReadStartPage(view, state);
  auto* split_tab = parent ? parent : active;
  if (split_tab && split_tab->IsSplit()) {
    List panes;
    for (auto* pane : SplitPanes(split_tab)) {
      panes.Append(Dict()
                       .Set("tab", OpenTabData::Id(pane))
                       .Set("active", pane == split_tab));
    }
    state.Set("split", Dict()
                           .Set("id", split_tab->GetSplit()->ToString())
                           .Set("layout", SplitLayout(split_tab))
                           .Set("panes", std::move(panes)));
  } else {
    state.Set("split", Value());
  }
  const auto& placeholder = spaces.placeholder_tab();
  if (!placeholder.empty()) {
    auto* preview = view->GetViewByID(kSyncPreviewId);
    CHECK(preview && preview->GetVisible());
    state.Set("split", Value());
    state.Set("glance", Value());
    state.Set("focus", Dict().Set("area", "none").Set("tab", Value()));
    state.Set("content", Dict().Set("tab", placeholder).Set("live", false));
  } else if (active) {
    state.Set("content", Dict()
                             .Set("tab", SelectedTabId(active))
                             .Set("live", Live(active->GetContents())));
  }
  return state;
}

// Commands that look at a sidebar while it loads, or that change no sidebar.
constexpr std::string_view kNeverWait[] = {
    "app.quit",    "events.subscribe", "window.list", "window.focus",
    "window.new",  "ui.layout",        "ui.state",
};

std::string_view Name(SidebarStore::State state) {
  switch (state) {
    case SidebarStore::State::kLoading:
      return "loading";
    case SidebarStore::State::kReady:
      return "ready";
    case SidebarStore::State::kAdding:
      return "adding";
    case SidebarStore::State::kReadOnly:
      return "read-only";
  }
}

// Null for another command. Without a window, the last used profile answers.
std::optional<Dict> StoreCommand(std::string_view cmd, const Dict& args) {
  if (cmd == "sidebar.fault") {
    using Fault = SidebarFile::Fault;
    constexpr std::pair<std::string_view, Fault> kSteps[] = {
        {"none", Fault::kNone},
        {"backup", Fault::kBackup},
        {"write", Fault::kWrite},
        {"crash-after-backup", Fault::kCrashAfterBackup},
        // For the next profile that opens.
        {"slow-read", Fault::kSlowRead},
        // Each one holds the tabs of an import back for a second.
        {"slow-add", Fault::kSlowAdd},
        {"slow-next-batch", Fault::kSlowNextBatch},
        {"omit-rows", Fault::kOmitRows},
    };
    auto step = std::ranges::find(kSteps, *args.FindString("step"),
                                  &std::pair<std::string_view, Fault>::first);
    if (step == std::end(kSteps))
      return Error("invalid_args", "Unknown step");
    SidebarFile::SetFaultForAutomation(step->second, *args.FindInt("count"));
    return Success();
  }
  if (cmd != "sidebar.store")
    return std::nullopt;
  const auto id = args.FindInt("window");
  auto* window = id ? FindWindow(*id) : nullptr;
  if (id && !window)
    return Error("no_such_window", cmd);
  auto* profile = window ? window->GetProfile()
                         : ProfileManager::GetLastUsedProfileIfLoaded();
  auto* store = profile ? SidebarStore::For(profile) : nullptr;
  if (!store)
    return Error("rejected", "No sidebar store",
                 Dict().Set("reason", "private-window"));
  const auto* file = SidebarFile::Get(profile);
  return Success(Value(
      Dict()
          .Set("state", Name(store->state()))
          .Set("settled", store->Settled())
          .Set("id", store->id())
          .Set("durable", store->durable())
          .Set("dirty", base::NumberToString(file->dirty_generation()))
          .Set("committed", base::NumberToString(file->committed_generation()))
          .Set("notice", store->Notice())));
}

Dict OpenTab(Window* window, const Dict& args) {
  const auto* space = args.FindString("space");
  auto& spaces = WindowSpaces::From(window);
  auto* target = spaces.Find(space ? *space : spaces.active());
  if (!target) {
    return Error("no_such_space", space ? *space : spaces.active());
  }
  if (spaces.Locked(target->id))
    return Error("rejected", "Space locked",
                 Dict().Set("reason", "space-locked"));
  const auto* container = args.FindString("container");
  if (container && !container->empty() &&
      !HasContainer(window->GetProfile(), *container)) {
    return Error("invalid_args", "Unknown container");
  }
  GURL url(*args.FindString("url"));
  if (!url.is_valid()) {
    return Error("invalid_args", "Invalid URL");
  }
  // Navigate constructs the TabModel synchronously. Consume the requested
  // Space there so creation and activation already use the final index.
  NavigateParams params(window, url, ui::PAGE_TRANSITION_TYPED);
  params.disposition =
      args.FindBool("foreground").value_or(true)
          ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
          : ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  if (container) {
    params.open_container = *container;
  } else if (space) {
    params.open_container = target->container;
  }
  params.open_skip_space_routing = (space != nullptr);
  auto insertion = spaces.SetInsertionSpace(target->id);
  Navigate(&params);
  if (!params.navigated_or_inserted_contents) {
    return Error("rejected", "Tab was not opened",
                 Dict().Set("reason", "navigation"));
  }
  auto* tab = ModelTab::GetFromContents(params.navigated_or_inserted_contents);
  return Success(Value(Dict().Set("tab", OpenTabData::Id(tab))));
}

Dict TabCommand(std::string_view cmd, ModelTab* tab, const Dict& args) {
  auto* window = tab->GetBrowserWindowInterface();
  if (cmd == "tab.get") {
    return Success(Value(Describe(
        tab,
        args.FindInt("window") ? FindWindow(*args.FindInt("window")) : window,
        args.FindBool("history").value_or(false))));
  }
  if (OpenTabData::From(tab).parent() &&
      (cmd == "tab.move" || cmd == "tab.set_kind")) {
    return Error("rejected", "Attached preview",
                 Dict().Set("reason", "glance"));
  }
  if (cmd == "tab.activate") {
    ActivateInWindow(FindWindow(*args.FindInt("window")), tab);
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
    if (!MoveTab(tab, *space))
      return Error("rejected", "Cannot move tab",
                   Dict().Set("reason", "space-locked"));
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
views::View* PageTarget(BrowserView* view, ModelTab* tab) {
  // Split promotion reuses both hosts. Resolve their new frames before
  // hit-testing a click that follows the model change in the same turn.
  view->GetWidget()->LayoutRootViewIfNecessary();
  auto* pane = view->GetContentsContainerViewFor(tab->GetContents());
  return pane && pane->IsDrawn() ? pane->contents_view() : nullptr;
}

Dict SidebarTimeout(std::string_view what) {
  return Error("timeout", "Sidebar did not acknowledge input",
               Dict().Set("what", what));
}

Panel* InputPanel(Window* window, std::string_view kind) {
  if (kind == "about")
    return FindDialog(window->GetProfile(), "about");
  if (kind == "welcome" || kind == "app-menu" || kind == "little") {
    auto* panels = GetPanels(window);
    return panels ? panels->Find(std::string(kind)) : nullptr;
  }
  return nullptr;
}

void ClickAt(base::WeakPtr<Window> window,
             base::WeakPtr<ModelTab> tab,
             Dict args,
             Reply reply,
             Value geometry) {
  if (!window || !tab ||
      FindTab(window.get(), OpenTabData::Id(tab.get())) != tab.get()) {
    return std::move(reply).Run(Error("no_such_tab", "Tab left window"));
  }
  if (geometry.is_none()) {
    return std::move(reply).Run(
        Error("no_such_element", "No matching element"));
  }
  auto* view = BrowserView::GetBrowserViewForBrowser(window.get());
  const auto& surface = *args.FindDict("target")->FindString("surface");
  const bool sidebar = surface == "sidebar";
  if (!view)
    return std::move(reply).Run(Error("not_visible", "Target window closed"));
  auto* panel = InputPanel(window.get(), surface);
  views::View* target = panel;
  if (surface == "site") {
    auto* site = site_control::SiteControlController::From(window.get());
    if (site)
      target = site->overlay();
  } else if (surface == "urlbar") {
    target = FloatingUrlbar(view);
  } else if (surface == "space-color") {
    target = FloatingSpaceColorPicker(view);
  } else if (surface == "toast") {
    target = FloatingToasts(view);
  } else if (sidebar) {
    target = VisibleSidebar(view);
  } else if (surface == "page") {
    target = PageTarget(view, tab.get());
  }
  if (geometry.is_string() && geometry.GetString() == "obscured") {
    return std::move(reply).Run(
        Error("not_visible", "Target element is obscured"));
  }
  if (!target || !target->IsDrawn() || !geometry.is_dict()) {
    return std::move(reply).Run(Error("not_visible", "No visible target"));
  }
  const bool direct = panel && panel->kind() == "about";
  auto bounds = direct ? panel->GetLocalBounds() : ClientBounds(view, target);
  gfx::Point point = bounds.origin();
  point.Offset(geometry.GetDict().FindInt("x").value(),
               geometry.GetDict().FindInt("y").value());
  if (!bounds.Contains(point)) {
    return std::move(reply).Run(
        Error("not_visible", "Center outside viewport"));
  }
  // A picker can be laid out before its next animation frame publishes the
  // native input region. Do not click through it to the page underneath.
  if ((panel || surface == "urlbar" || surface == "toast" ||
       surface == "space-color") &&
      !target->HitTestPoint(point - bounds.OffsetFromOrigin()))
    return std::move(reply).Run(
        Error("not_visible", "Outside panel input region"));
  if (direct) {
    // About has its own widget. Embedded panels go through window hit testing.
    if (!Live(panel->web_contents()))
      return std::move(reply).Run(
          Error("not_loaded", "Dialog renderer exited"));
    // Send the same mouse sequence as the content-drag endpoint.
    if (args.contains("modifiers") || args.contains("button") ||
        args.contains("count"))
      return std::move(reply).Run(
          Error("invalid_args", "Expected primary click"));
    auto* host =
        panel->web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost();
    using Input = blink::WebInputEvent;
    using Mouse = blink::WebMouseEvent;
    for (auto type : {Input::Type::kMouseDown, Input::Type::kMouseUp})
      host->ForwardMouseEvent(Mouse(
          type, gfx::PointF(point), gfx::PointF(point), Mouse::Button::kLeft, 1,
          type == Input::Type::kMouseUp ? 0 : Input::kLeftButtonDown,
          base::TimeTicks::Now()));
    return std::move(reply).Run(
        Success(Value(Dict().Set("x", point.x()).Set("y", point.y()))));
  }
  auto result = SendClick(window.get(), point, args);
  if (!sidebar || !result.FindBool("ok").value()) {
    return std::move(reply).Run(std::move(result));
  }
  if (!window || !tab) {
    return std::move(reply).Run(Error("no_such_tab", "Target closed"));
  }
  WindowSpaces::From(window.get())
      .AwaitSidebar(OpenTabData::Id(tab.get()),
                    base::BindOnce(
                        [](Reply reply, Dict result, bool acted) {
                          std::move(reply).Run(acted
                                                   ? std::move(result)
                                                   : SidebarTimeout("action"));
                        },
                        std::move(reply), std::move(result)));
}

void Click(Window* window,
           ModelTab* tab,
           const Dict& args,
           Reply reply,
           bool rendered = false) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  if (!view)
    return std::move(reply).Run(Error("not_visible", "Window closed"));
  const auto& target = *args.FindDict("target");
  const auto& surface = *target.FindString("surface");
  content::WebContents* contents = tab->GetContents();
  std::string selector;
  if (surface == "sidebar") {
    // This endpoint acknowledges row activation and split selection. A
    // context menu does neither, so reject it before dispatching input.
    if (const auto* button = args.FindString("button");
        button && *button != "left")
      return std::move(reply).Run(
          Error("not_implemented", "Sidebar mouse button",
                Dict().Set("arg", "button").Set("value", *button)));
    if (!OpenTabData::From(tab).Visible(WindowSpaces::From(window))) {
      return std::move(reply).Run(Error("not_visible", "Tab in another Space"));
    }
    auto* sidebar = VisibleSidebar(view);
    if (!sidebar || !sidebar->IsDrawn()) {
      return std::move(reply).Run(Error("not_visible", "Sidebar hidden"));
    }
    if (OpenTabData::From(tab).parent()) {
      return std::move(reply).Run(Error("not_visible", "No preview row"));
    }
    if (!rendered) {
      // Force a fresh projection even if batched tab events are still queued.
      return WindowSpaces::From(window).AwaitSidebar(
          {},
          base::BindOnce(
              [](base::WeakPtr<Window> window, base::WeakPtr<ModelTab> tab,
                 Dict args, Reply reply, bool ready) {
                if (!window || !tab || !ready) {
                  return std::move(reply).Run(SidebarTimeout("model"));
                }
                // The model acknowledgement precedes the compositor's
                // hit-test data on the first frame after session restore.
                // Dispatch only once the real sidebar has presented it.
                auto* sidebar = VisibleSidebar(
                    BrowserView::GetBrowserViewForBrowser(window.get()));
                if (!sidebar || !sidebar->IsDrawn())
                  return std::move(reply).Run(
                      Error("not_visible", "Sidebar hidden"));
                sidebar->web_contents()
                    ->GetPrimaryMainFrame()
                    ->InsertVisualStateCallback(base::BindOnce(
                        [](base::WeakPtr<Window> owner,
                           base::WeakPtr<ModelTab> target, Dict request,
                           Reply done, bool presented) {
                          if (!owner || !target || !presented)
                            return std::move(done).Run(SidebarTimeout("frame"));
                          auto* sb = VisibleSidebar(
                              BrowserView::GetBrowserViewForBrowser(
                                  owner.get()));
                          if (!sb || !sb->IsDrawn())
                            return std::move(done).Run(
                                Error("not_visible", "Sidebar hidden"));
                          content::NotifyOpenReadyForInput(
                              sb->web_contents()
                                  ->GetPrimaryMainFrame()
                                  ->GetRenderWidgetHost(),
                              base::BindOnce(
                                  [](base::WeakPtr<Window> w,
                                     base::WeakPtr<ModelTab> t, Dict req,
                                     Reply rep, bool ready) {
                                    if (!w || !t || !ready)
                                      return std::move(rep).Run(
                                          SidebarTimeout("input"));
                                    Click(w.get(), t.get(), req,
                                          std::move(rep), true);
                                  },
                                  owner, target, std::move(request),
                                  std::move(done)));
                        },
                        window, tab, std::move(args), std::move(reply)));
              },
              window->GetWeakPtr(), tab->GetWeakPtr(), args.Clone(),
              std::move(reply)));
    }
    contents = sidebar->web_contents();
    selector = "[role=tab][data-id='" + OpenTabData::Id(tab) + "']";
  } else if (auto* input_panel = InputPanel(window, surface)) {
    if (!input_panel->IsDrawn() || !target.FindString("selector"))
      return std::move(reply).Run(Error("not_visible", "Panel not visible"));
    contents = input_panel->web_contents();
    selector = *target.FindString("selector");
  } else if (surface == "urlbar" && target.FindString("selector")) {
    auto* popup = FloatingUrlbar(view);
    if (!popup || !popup->web_contents())
      return std::move(reply).Run(Error("not_visible", "No address popup"));
    contents = popup->web_contents();
    selector = *target.FindString("selector");
  } else if (surface == "space-color" && target.FindString("selector")) {
    auto* picker = FloatingSpaceColorPicker(view);
    if (!picker || !picker->web_contents())
      return std::move(reply).Run(Error("not_visible", "No space color picker"));
    contents = picker->web_contents();
    selector = *target.FindString("selector");
  } else if (surface == "urlbar") {
    auto* bar = view->GetLocationBarView();
    view->GetWidget()->LayoutRootViewIfNecessary();
    if (!bar || !bar->IsDrawn() || bar->size().IsEmpty())
      return std::move(reply).Run(Error("not_visible", "Address bar hidden"));
    return std::move(reply).Run(
        SendClick(window, ClientBounds(view, bar).CenterPoint(), args));
  } else if (surface == "start") {
    auto* pane = PageTarget(view, tab);
    auto* line = pane ? pane->GetViewByID(kStartLineId) : nullptr;
    if (!line || !line->IsDrawn())
      return std::move(reply).Run(Error("not_visible", "No start page"));
    return std::move(reply).Run(
        SendClick(window, ClientBounds(view, line).CenterPoint(), args));
  } else if (surface == "bubble") {
    // The default button of a native bubble.
    for (views::Widget* owned : views::Widget::GetAllOwnedWidgets(
             view->GetWidget()->GetNativeView())) {
      auto* bubble = owned->IsVisible() && owned->widget_delegate()
                         ? owned->widget_delegate()->AsBubbleDialogDelegate()
                         : nullptr;
      if (!bubble || !bubble->GetOkButton())
        continue;
      auto bounds = bubble->GetOkButton()->GetBoundsInScreen();
      bounds.Offset(-owned->GetClientAreaBoundsInScreen().OffsetFromOrigin());
      return std::move(reply).Run(SendClickNative(owned->GetNativeWindow(),
                                                  bounds.CenterPoint(), args));
    }
    return std::move(reply).Run(Error("not_visible", "No bubble"));
  } else if (surface == "little-close") {
    auto* close = view->GetViewByID(kLittleCloseId);
    if (!close || !close->IsDrawn())
      return std::move(reply).Run(Error("not_visible", "No field close button"));
    return std::move(reply).Run(
        SendClick(window, ClientBounds(view, close).CenterPoint(), args));
  } else if (surface == "site-button") {
    auto* bar = view->GetLocationBarView();
    bar->OnOmniboxHovered(true);
    view->GetWidget()->LayoutRootViewIfNecessary();
    auto* button = bar->GetViewByID(kSiteButtonId);
    if (!button || !button->IsDrawn() || button->size().IsEmpty())
      return std::move(reply).Run(
          Error("not_visible", "Sliders button hidden"));
    auto result =
        SendClick(window, ClientBounds(view, button).CenterPoint(), args);
    bar->OnOmniboxHovered(false);
    return std::move(reply).Run(std::move(result));
  } else if (surface == "toast" && target.FindString("selector")) {
    auto* toasts = FloatingToasts(view);
    if (!toasts || !toasts->web_contents())
      return std::move(reply).Run(Error("not_visible", "No toast"));
    contents = toasts->web_contents();
    selector = *target.FindString("selector");
  } else if (surface == "site" && target.FindString("selector")) {
    auto* ctrl = site_control::SiteControlController::From(window);
    auto* panel = ctrl ? ctrl->overlay() : nullptr;
    if (!panel || !panel->IsDrawn())
      return std::move(reply).Run(Error("not_visible", "Site Control closed"));
    contents = panel->web_contents();
    selector = *target.FindString("selector");
  } else if (!PageTarget(view, tab)) {
    return std::move(reply).Run(
        Error("not_visible", "Tab has no visible pane"));
  }
  if (!Live(contents)) {
    return std::move(reply).Run(Error("not_loaded", "Page unloaded"));
  }
  if (!rendered) {
    return contents->GetPrimaryMainFrame()->InsertVisualStateCallback(
        base::BindOnce(
            [](base::WeakPtr<content::WebContents> clicked,
               base::WeakPtr<Window> owner, base::WeakPtr<ModelTab> target,
               Dict request, Reply done, bool presented) {
              if (!clicked || !owner || !target || !presented) {
                return std::move(done).Run(
                    Error("not_visible", "Page frame not presented"));
              }
              content::NotifyOpenReadyForInput(
                  clicked.get()->GetPrimaryMainFrame()->GetRenderWidgetHost(),
                  base::BindOnce(
                      [](base::WeakPtr<Window> w, base::WeakPtr<ModelTab> t,
                         Dict req, Reply rep, bool ready) {
                        if (!w || !t || !ready) {
                          return std::move(rep).Run(
                              Error("not_visible", "Page not ready for input"));
                        }
                        Click(w.get(), t.get(), req, std::move(rep), true);
                      },
                      owner, target, std::move(request), std::move(done)));
            },
            contents->GetWeakPtr(), window->GetWeakPtr(), tab->GetWeakPtr(),
            args.Clone(), std::move(reply)));
  }
  if (surface == "pane") {
    auto bounds = ClientBounds(view, PageTarget(view, tab));
    auto weak = contents->GetWeakPtr();
    auto result = SendClick(window, bounds.CenterPoint(), args);
    if (!result.FindBool("ok").value() || !weak) {
      return std::move(reply).Run(std::move(result));
    }
    return weak->GetPrimaryMainFrame()->InsertVisualStateCallback(
        base::BindOnce(
            [](Reply reply, Dict result, bool presented) {
              std::move(reply).Run(std::move(result));
            },
            std::move(reply), std::move(result)));
  } else if (surface == "page" && target.FindString("selector")) {
    selector = *target.FindString("selector");
  } else if (selector.empty()) {
    return std::move(reply).Run(Error("invalid_args", "Expected click target"));
  }
  std::string script = base::StrCat(
      {"(() => { const el = document.querySelector(",
       base::GetQuotedJSONString(selector),
       "); if (!el) return null; const r = el.getBoundingClientRect();"
       "if (!r.width || !r.height || !el.checkVisibility()) return false;"
       "const x = Math.floor(r.x + r.width / 2);"
       "const y = Math.floor(r.y + r.height / 2);"
       "const hit = document.elementFromPoint(x, y);"
       "if (!hit || (hit !== el && !el.contains(hit))) return 'obscured';"
       "return {x, y}; "
       "})()"});
  contents->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      base::UTF8ToUTF16(script),
      base::BindOnce(&ClickAt, window->GetWeakPtr(), tab->GetWeakPtr(),
                     args.Clone(), std::move(reply)),
      ISOLATED_WORLD_ID_OPEN_AUTOMATION);
}

void ClickSidebarSelectorAt(base::WeakPtr<Window> window,
                            Dict args,
                            Reply reply,
                            Value geometry) {
  if (!window) {
    return std::move(reply).Run(Error("no_such_window", "Window closed"));
  }
  if (geometry.is_none()) {
    return std::move(reply).Run(
        Error("no_such_element", "No matching sidebar element"));
  }
  if (geometry.is_string() && geometry.GetString() == "obscured") {
    return std::move(reply).Run(
        Error("not_visible", "Sidebar target element is obscured"));
  }
  auto* view = BrowserView::GetBrowserViewForBrowser(window.get());
  auto* sidebar = VisibleSidebar(view);
  if (!sidebar || !sidebar->IsDrawn() || !geometry.is_dict()) {
    return std::move(reply).Run(Error("not_visible", "Sidebar element hidden"));
  }
  auto bounds = ClientBounds(view, sidebar);
  gfx::Point point = bounds.origin();
  point.Offset(geometry.GetDict().FindInt("x").value(),
               geometry.GetDict().FindInt("y").value());
  if (!bounds.Contains(point)) {
    return std::move(reply).Run(
        Error("not_visible", "Center outside sidebar viewport"));
  }
  if (const auto* button = args.FindString("button");
      !button || *button == "left") {
    sidebar->RequestFocus();
  }
  auto result = SendClick(window.get(), point, args);
  if (!result.FindBool("ok").value() || !window) {
    return std::move(reply).Run(std::move(result));
  }
  auto* current_sidebar =
      VisibleSidebar(BrowserView::GetBrowserViewForBrowser(window.get()));
  if (!current_sidebar || !current_sidebar->web_contents()) {
    return std::move(reply).Run(std::move(result));
  }
  current_sidebar->web_contents()
      ->GetPrimaryMainFrame()
      ->InsertVisualStateCallback(base::BindOnce(
          [](Reply done, Dict click_result, bool) {
            std::move(done).Run(std::move(click_result));
          },
          std::move(reply), std::move(result)));
}

void ClickSidebarSelector(Window* window,
                          const Dict& args,
                          Reply reply,
                          bool rendered = false) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* sidebar = VisibleSidebar(view);
  if (!sidebar || !sidebar->IsDrawn() || !sidebar->web_contents()) {
    return std::move(reply).Run(Error("not_visible", "Sidebar hidden"));
  }
  if (!rendered) {
    return WindowSpaces::From(window).AwaitSidebar(
        {},
        base::BindOnce(
            [](base::WeakPtr<Window> owner, Dict request, Reply done,
               bool ready) {
              if (!owner || !ready) {
                return std::move(done).Run(SidebarTimeout("model"));
              }
              auto* sb = VisibleSidebar(
                  BrowserView::GetBrowserViewForBrowser(owner.get()));
              if (!sb || !sb->IsDrawn() || !sb->web_contents()) {
                return std::move(done).Run(
                    Error("not_visible", "Sidebar hidden"));
              }
              sb->web_contents()
                  ->GetPrimaryMainFrame()
                  ->InsertVisualStateCallback(base::BindOnce(
                      [](base::WeakPtr<Window> w, Dict req, Reply cb,
                         bool presented) {
                        if (!w || !presented) {
                          return std::move(cb).Run(SidebarTimeout("frame"));
                        }
                        auto* current = VisibleSidebar(
                            BrowserView::GetBrowserViewForBrowser(w.get()));
                        if (!current || !current->IsDrawn() ||
                            !current->web_contents()) {
                          return std::move(cb).Run(
                              Error("not_visible", "Sidebar hidden"));
                        }
                        content::NotifyOpenReadyForInput(
                            current->web_contents()
                                ->GetPrimaryMainFrame()
                                ->GetRenderWidgetHost(),
                            base::BindOnce(
                                [](base::WeakPtr<Window> win, Dict r, Reply c,
                                   bool input_ready) {
                                  if (!win || !input_ready) {
                                    return std::move(c).Run(
                                        SidebarTimeout("input"));
                                  }
                                  ClickSidebarSelector(win.get(), r,
                                                       std::move(c), true);
                                },
                                w, std::move(req), std::move(cb)));
                      },
                      owner, std::move(request), std::move(done)));
            },
            window->GetWeakPtr(), args.Clone(), std::move(reply)));
  }
  const std::string& selector = *args.FindDict("target")->FindString("selector");
  std::string script = base::StrCat(
      // Every Space keeps its list in the page. The pages that a switch does
      // not show are inert, so a match in the current one comes first.
      {"(() => { const all = [...document.querySelectorAll(",
       base::GetQuotedJSONString(selector),
       ")]; const el = all.find(e => !e.closest('[inert]')) ?? all[0];"
       "if (!el) return null; const r = el.getBoundingClientRect();"
       "if (!r.width || !r.height || !el.checkVisibility()) return false;"
       "const x = Math.floor(r.x + r.width / 2);"
       "const y = Math.floor(r.y + r.height / 2);"
       "const hit = document.elementFromPoint(x, y);"
       "if (!hit || (hit !== el && !el.contains(hit))) return 'obscured';"
       "return {x, y}; "
       "})()"});
  sidebar->web_contents()
      ->GetPrimaryMainFrame()
      ->ExecuteJavaScriptInIsolatedWorld(
          base::UTF8ToUTF16(script),
          base::BindOnce(&ClickSidebarSelectorAt, window->GetWeakPtr(),
                         args.Clone(), std::move(reply)),
          ISOLATED_WORLD_ID_OPEN_AUTOMATION);
}

FloatingView* FindPanelBySurface(Window* window, const std::string& kind) {
  if (kind == "settings")
    return FindDialog(ProfileManager::GetLastUsedProfile(), "settings");
  if (kind == "library" && window) {
    auto* panels = GetPanels(window);
    return panels ? panels->Find("library") : nullptr;
  }
  if (kind == "page-surface" && window) {
    auto* view = BrowserView::GetBrowserViewForBrowser(window);
    return view ? GetPageSurface(view) : nullptr;
  }
  return nullptr;
}

// Holds a reply until the page has handled the input that the command sent, or
// until the page is gone. The next command then finds the result of the input.
class InputAck : public content::RenderWidgetHost::InputEventObserver,
                 public content::RenderWidgetHostObserver {
 public:
  // Call before sending the input. Counts events of `type` only: a move can be
  // merged into another one and then gets no answer of its own.
  static Reply Hold(content::RenderFrameHost* frame,
                    blink::WebInputEvent::Type type,
                    Reply reply) {
    return base::BindOnce(
        [](std::unique_ptr<InputAck> ack, Dict result) {
          ack->result_ = std::move(result);
          ack.release()->Check();
        },
        std::make_unique<InputAck>(frame->GetRenderWidgetHost(), type,
                                   std::move(reply)));
  }

  InputAck(content::RenderWidgetHost* host,
           blink::WebInputEvent::Type type,
           Reply reply)
      : host_(host), type_(type), reply_(std::move(reply)) {
    host_->AddInputEventObserver(this);
    host_->AddObserver(this);
  }
  ~InputAck() override {
    if (host_) {
      host_->RemoveInputEventObserver(this);
      host_->RemoveObserver(this);
    }
  }

 private:
  void OnInputEvent(const content::RenderWidgetHost&,
                    const blink::WebInputEvent& event,
                    InputEventSource) override {
    pending_ += event.GetType() == type_;
  }
  void OnInputEventAck(const content::RenderWidgetHost&,
                       blink::mojom::InputEventResultSource,
                       blink::mojom::InputEventResultState,
                       const blink::WebInputEvent& event) override {
    pending_ -= event.GetType() == type_;
    Check();
  }
  void RenderWidgetHostDestroyed(content::RenderWidgetHost*) override {
    host_->RemoveInputEventObserver(this);
    host_->RemoveObserver(this);
    host_ = nullptr;
    pending_ = 0;
    Check();
  }

  // Deletes this when nothing is left to wait for.
  void Check() {
    if (!result_ || pending_)
      return;
    std::unique_ptr<InputAck> self(this);
    std::move(reply_).Run(std::move(*result_));
  }

  raw_ptr<content::RenderWidgetHost> host_;
  const blink::WebInputEvent::Type type_;
  int pending_ = 0;
  std::optional<Dict> result_;
  Reply reply_;
};

views::WebView* FocusedWebView(BrowserView* view) {
  auto* window = view->browser();
  auto* focused = view->GetFocusManager()->GetFocusedView();
  auto* ctrl = site_control::SiteControlController::From(window);
  auto* panels = GetPanels(window);
  for (views::WebView* web :
       {static_cast<views::WebView*>(panels ? panels->overlay() : nullptr),
        static_cast<views::WebView*>(ctrl ? ctrl->overlay() : nullptr),
        static_cast<views::WebView*>(VisibleSidebar(view)),
        static_cast<views::WebView*>(view->GetActiveContentsWebView())}) {
    if (web && web->Contains(focused))
      return web;
  }
  return nullptr;
}

void ClickPanelSelectorAt(base::WeakPtr<Window> window,
                          std::string kind,
                          Dict args,
                          Reply reply,
                          Value geometry) {
  if (kind != "settings" && !window)
    return std::move(reply).Run(Error("no_such_window", "Window closed"));
  if (geometry.is_none())
    return std::move(reply).Run(
        Error("no_such_element", "No matching panel element"));
  if (geometry.is_string() && geometry.GetString() == "obscured")
    return std::move(reply).Run(
        Error("not_visible", "Panel target element is obscured"));
  auto* panel = FindPanelBySurface(window.get(), kind);
  if (!panel || !panel->IsDrawn() || !geometry.is_dict())
    return std::move(reply).Run(Error("not_visible", "Panel element hidden"));
  gfx::Rect bounds;
  if (kind == "settings") {
    bounds = panel->GetBoundsInScreen();
    bounds.Offset(-panel->GetWidget()
                       ->GetClientAreaBoundsInScreen()
                       .OffsetFromOrigin());
  } else {
    auto* view = BrowserView::GetBrowserViewForBrowser(window.get());
    bounds = ClientBounds(view, panel);
  }
  gfx::Point point = bounds.origin();
  point.Offset(geometry.GetDict().FindInt("x").value(),
               geometry.GetDict().FindInt("y").value());
  if (!bounds.Contains(point))
    return std::move(reply).Run(
        Error("not_visible", "Center outside panel viewport"));
  if (const auto* button = args.FindString("button");
      !button || *button == "left") {
    if (kind == "settings")
      panel->GetWidget()->Activate();
    panel->RequestFocus();
  }
  reply = InputAck::Hold(panel->web_contents()->GetPrimaryMainFrame(),
                         blink::WebInputEvent::Type::kMouseUp,
                         std::move(reply));
  std::move(reply).Run(
      kind == "settings"
          ? SendClickNative(panel->GetWidget()->GetNativeWindow(), point, args)
          : SendClick(window.get(), point, args));
}

void ClickPanelSelector(Window* window,
                        const std::string& kind,
                        const Dict& args,
                        Reply reply,
                        bool rendered = false) {
  auto* panel = FindPanelBySurface(window, kind);
  if (!panel || !panel->IsDrawn() || !panel->web_contents() ||
      !Live(panel->web_contents()))
    return std::move(reply).Run(Error("not_visible", "Panel closed"));
  if (!rendered) {
    panel->GetWidget()->LayoutRootViewIfNecessary();
    return panel->web_contents()
        ->GetPrimaryMainFrame()
        ->InsertVisualStateCallback(base::BindOnce(
            [](base::WeakPtr<Window> owner, std::string surface, Dict request,
               Reply done, bool presented) {
              auto* cur = FindPanelBySurface(owner.get(), surface);
              if (!cur || !cur->IsDrawn() || !cur->web_contents() || !presented)
                return std::move(done).Run(
                    Error("not_visible", "Panel frame not presented"));
              content::NotifyOpenReadyForInput(
                  cur->web_contents()
                      ->GetPrimaryMainFrame()
                      ->GetRenderWidgetHost(),
                  base::BindOnce(
                      [](base::WeakPtr<Window> w, std::string surf, Dict req,
                         Reply cb, bool ready) {
                        if (!ready)
                          return std::move(cb).Run(
                              Error("not_visible", "Panel not ready for input"));
                        ClickPanelSelector(w.get(), surf, req, std::move(cb),
                                           true);
                      },
                      owner, std::move(surface), std::move(request),
                      std::move(done)));
            },
            window ? window->GetWeakPtr() : base::WeakPtr<Window>(), kind,
            args.Clone(), std::move(reply)));
  }
  const std::string& selector = *args.FindDict("target")->FindString("selector");
  std::string script = base::StrCat(
      {"(() => { const el = document.querySelector(",
       base::GetQuotedJSONString(selector),
       "); if (!el) return null;"
       "el.scrollIntoView({block:'center',inline:'nearest'});"
       "const r = el.getBoundingClientRect();"
       "if (!r.width || !r.height || !el.checkVisibility()) return false;"
       "const x = Math.floor(r.x + r.width / 2);"
       "const y = Math.floor(r.y + r.height / 2);"
       "const hit = document.elementFromPoint(x, y);"
       "if (!hit || (hit !== el && !el.contains(hit))) return 'obscured';"
       "return {x, y}; })()"});
  panel->web_contents()
      ->GetPrimaryMainFrame()
      ->ExecuteJavaScriptInIsolatedWorld(
          base::UTF8ToUTF16(script),
          base::BindOnce(&ClickPanelSelectorAt,
                         window ? window->GetWeakPtr() : base::WeakPtr<Window>(),
                         kind, args.Clone(), std::move(reply)),
          ISOLATED_WORLD_ID_OPEN_AUTOMATION);
}

void ReadPanelElement(Panel* panel, const std::string& selector, Reply reply) {
  if (!panel || !panel->IsDrawn() || !panel->web_contents() ||
      !Live(panel->web_contents()))
    return std::move(reply).Run(Success(Value()));
  std::string script = base::StrCat(
      {"(() => { const all = document.querySelectorAll(",
       base::GetQuotedJSONString(selector),
       "); const el = all[0];"
       "if (!el || !el.checkVisibility({opacityProperty:true,"
       "visibilityProperty:true})) return null;"
       "const {x,y,width,height} = el.getBoundingClientRect();"
       "if (!width || !height) return null;"
       "return {x,y,width,height,count:all.length,"
       "text:(el.innerText||'').trim(),"
       "value:'value' in el ? String(el.value ?? '') : '',"
       "checked:Boolean(el.checked || el.getAttribute('aria-checked')==='true' "
       "|| el.getAttribute('aria-pressed')==='true'),"
       "disabled:Boolean(el.disabled)}; })()"});
  panel->web_contents()
      ->GetPrimaryMainFrame()
      ->ExecuteJavaScriptInIsolatedWorld(
          base::UTF8ToUTF16(script),
          base::BindOnce(
              [](Reply done, Value result) {
                std::move(done).Run(Success(std::move(result)));
              },
              std::move(reply)),
          ISOLATED_WORLD_ID_OPEN_AUTOMATION);
}

void CaptureSettingsWidget(Profile* profile, std::string path, Reply reply) {
  auto* dialog = FindDialog(profile, "settings");
  if (!dialog || !dialog->IsDrawn())
    return std::move(reply).Run(Error("not_visible", "Settings closed"));
  if (path.empty())
    return std::move(reply).Run(Error("invalid_args", "Empty capture path"));
  auto* widget = dialog->GetWidget();
  widget->LayoutRootViewIfNecessary();
  auto* layer = widget->GetLayer();
  auto* compositor = widget->GetCompositor();
  if (!layer || !compositor)
    return std::move(reply).Run(Error("internal", "No compositor layer"));
  const double scale = compositor->device_scale_factor();
  const auto bounds = widget->GetWindowBoundsInScreen();
  auto request = std::make_unique<viz::CopyOutputRequest>(
      viz::CopyOutputRequest::ResultFormat::RGBA,
      viz::CopyOutputRequest::ResultDestination::kSystemMemory,
      base::BindOnce(
          [](std::string out_path, double dsf, gfx::Size size, Reply done,
             std::unique_ptr<viz::CopyOutputResult> result) {
            if (!result || result->IsEmpty())
              return std::move(done).Run(
                  Error("internal", "Empty compositor snapshot"));
            auto scoped = result->ScopedAccessSkBitmap();
            SkBitmap source = scoped.GetOutScopedBitmap();
            if (!source.readyToDraw())
              return std::move(done).Run(
                  Error("internal", "Invalid snapshot bitmap"));
            SkBitmap copy;
            if (!copy.tryAllocPixels(source.info()) ||
                !source.readPixels(copy.info(), copy.getPixels(),
                                   copy.rowBytes(), 0, 0))
              return std::move(done).Run(
                  Error("internal", "Failed to copy snapshot bitmap"));
            base::ThreadPool::PostTaskAndReplyWithResult(
                FROM_HERE, {base::MayBlock()},
                base::BindOnce(&WriteSnapshotPng,
                               base::FilePath::FromUTF8Unsafe(out_path),
                               std::move(copy)),
                base::BindOnce(
                    [](std::string written_path, double scale_val,
                       gfx::Size dim, Reply rep, bool ok) {
                      if (!ok)
                        return std::move(rep).Run(
                            Error("internal", "Failed to write PNG"));
                      std::move(rep).Run(Success(
                          Value(Dict()
                                    .Set("path", std::move(written_path))
                                    .Set("scale", scale_val)
                                    .Set("width", dim.width())
                                    .Set("height", dim.height()))));
                    },
                    std::move(out_path), dsf, size, std::move(done)));
          },
          path, scale, bounds.size(), std::move(reply)));
#if defined(USE_AURA)
  request->set_area(
      gfx::Rect(gfx::ScaleToRoundedSize(layer->bounds().size(), scale)));
#endif
  request->set_result_task_runner(
      base::SequencedTaskRunner::GetCurrentDefault());
  layer->RequestCopyOfOutput(std::move(request));
  compositor->ScheduleFullRedraw();
}

void SavedHistory(
    SessionID id,
    Reply reply,
    int sequence,
    std::vector<std::unique_ptr<sessions::SessionCommand>> commands,
    sessions::CommandStorageReadStatus status) {
  if (sessions::IsCommandStorageReadError(status)) {
    return std::move(reply).Run(Error("internal", "Cannot read session"));
  }
  std::vector<std::unique_ptr<sessions::SessionWindow>> windows;
  SessionID active = SessionID::InvalidValue();
  std::string platform;
  std::set<SessionID> discarded;
  auto replay = sessions::RestoreSessionFromCommands(
      commands, &windows, &active, &platform, &discarded);
  if (replay == sessions::SessionReplayResult::kCorruptedCommand) {
    return std::move(reply).Run(Error("internal", "Invalid session command"));
  }
  auto result = Dict().Set("save_seq", sequence).Set("saved", Value());
  for (const auto& window : windows) {
    for (const auto& tab : window->tabs) {
      if (tab->tab_id == id) {
        List entries;
        for (const auto& entry : tab->navigations) {
          entries.Append(Dict().Set("url", entry.virtual_url().spec()));
        }
        result.Set("saved",
                   Dict()
                       .Set("entries", std::move(entries))
                       .Set("index", tab->normalized_navigation_index()));
      }
    }
  }
  std::move(reply).Run(Success(Value(std::move(result))));
}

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
    const auto& spaces = WindowSpaces::From(window);
    const auto& placeholder = spaces.placeholder_tab();
    const Value active_id =
        !placeholder.empty() ? Value(placeholder) : SelectedTabId(active);
    windows.Append(
        Dict()
            .Set("id", Id(window))
            .Set("kind", spaces.little()                            ? "little"
                         : window->GetType() == Window::TYPE_NORMAL ? "normal"
                                                                    : "popup")
            .Set("synced", window->GetType() == Window::TYPE_NORMAL &&
                               !window->GetProfile()->IsOffTheRecord() &&
                               spaces.synced())
            .Set("focused", window == focused)
            .Set("active_space", spaces.active())
            .Set("active_tab", active_id.Clone())
            .Set("bounds", Bounds(frame->GetBounds())));
  }
  return windows;
}

// Commands whose target has no refusal of its own.
constexpr std::string_view kEdits[] = {
    "space.create",
    "live_folder.create",
    "migration.import_bookmarks",
    "migration.import_arc_sidebar",
};

void Dispatch(std::string_view cmd, const Dict& args, Reply reply) {
  auto it = std::ranges::find(kCommands, cmd, &Command::name);
  if (it == std::end(kCommands)) {
    return std::move(reply).Run(Error("unknown_command", cmd));
  }
  if (!Valid(args, it->arguments)) {
    return std::move(reply).Run(Error("invalid_args", cmd));
  }
  if (cmd == "hello") {
    return std::move(reply).Run(Success(Value(Hello())));
  }
  if (cmd.starts_with("sidebar.")) {
    if (auto result = StoreCommand(cmd, args))
      return std::move(reply).Run(std::move(*result));
  }
  // An edit of a sidebar that is still loading applies when it is complete, and
  // a query sees all of it.
  if (!std::ranges::contains(kNeverWait, cmd)) {
    const auto id = args.FindInt("window");
    auto* target = id ? FindWindow(*id) : nullptr;
    auto* profile = target ? target->GetProfile()
                           : ProfileManager::GetLastUsedProfileIfLoaded();
    auto* store = profile ? SidebarStore::For(profile) : nullptr;
    if (store && !store->Settled()) {
      return store->WhenSettled(base::BindOnce(
          [](std::string name, Dict arguments, Reply done) {
            Dispatch(name, arguments, std::move(done));
          },
          std::string(cmd), args.Clone(), std::move(reply)));
    }
    if (target && std::ranges::contains(kEdits, cmd)) {
      if (auto reason = SidebarRefusal(target); !reason.empty())
        return std::move(reply).Run(Error("rejected", cmd,
                                          Dict().Set("reason", reason)));
    }
  }
  if (cmd == "window.list") {
    return std::move(reply).Run(Success(Value(Windows())));
  }
  if (cmd == "sidebar.move") {
    auto* window = FindWindow(*args.FindInt("window"));
    if (!window)
      return std::move(reply).Run(Error("no_such_window", "sidebar.move"));
    std::vector<std::string> ids;
    for (const auto& id : *args.FindList("ids")) {
      if (!id.is_string())
        return std::move(reply).Run(Error("invalid_args", "Invalid ID"));
      ids.push_back(id.GetString());
    }
    auto text = [&](std::string_view key) {
      const auto* value = args.FindString(key);
      return value ? *value : std::string();
    };
    const auto section = text("section");
    if (section != "essential" && section != "pinned" && section != "normal")
      return std::move(reply).Run(Error("invalid_args", "Invalid section"));
    auto reason = MoveItems(
        window, ids,
        {.section = section == "essential" ? TabKind::kEssential
                    : section == "pinned"  ? TabKind::kPinned
                                           : TabKind::kNormal,
         .space = text("space"),
         .folder = text("folder"),
         .neighbor = text("neighbor"),
         .before = args.FindBool("before").value_or(false)});
    return std::move(reply).Run(
        reason.empty() ? Success()
                       : Error("rejected", "Cannot move items",
                               Dict().Set("reason", reason)));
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
    if (!WindowSpaces::From(owner).SetFolderCollapsed(
            owner, id, *args.FindBool("collapsed")))
      return std::move(reply).Run(Error("rejected", "Cannot change folder",
                                        Dict().Set("reason", "space-locked")));
    return std::move(reply).Run(Success());
  }
  if (cmd == "shortcuts.list") {
    return std::move(reply).Run(Success(Value(Shortcuts())));
  }
  if (cmd == "space_routing.set_rules") {
    auto* profile = ProfileManager::GetLastUsedProfile();
    std::vector<space_routing::RouteRule> rules;
    for (const auto& entry : *args.FindList("rules")) {
      const auto* dict = entry.GetIfDict();
      const auto* ref = dict ? dict->FindString("reference") : nullptr;
      const auto* open_in = dict ? dict->FindString("open_in") : nullptr;
      const auto* match_type = dict ? dict->FindString("match_type") : nullptr;
      if (!ref || !open_in || !match_type ||
          !space_routing::IsValidMatchType(*match_type)) {
        return std::move(reply).Run(
            Error("invalid_args", "Invalid space routing rule"));
      }
      const auto* container = dict ? dict->FindString("container") : nullptr;
      rules.push_back(
          {"", *ref, *open_in, *match_type, container ? *container : ""});
    }
    std::optional<std::string> default_ext;
    if (const auto* def = args.FindString("default_external")) {
      if (base::TrimWhitespaceASCII(*def, base::TRIM_ALL).empty())
        return std::move(reply).Run(
            Error("invalid_args", "Empty external route"));
      default_ext = *def;
    }
    const size_t count = space_routing::SaveRules(profile, std::move(rules),
                                                  std::move(default_ext));
    return std::move(reply).Run(
        Success(Value(Dict().Set("count", static_cast<int>(count)))));
  }
  if (cmd == "space_routing.list_rules") {
    auto* profile = ProfileManager::GetLastUsedProfile();
    const auto cfg = space_routing::LoadRules(profile);
    List out;
    for (const auto& r : cfg.rules) {
      out.Append(Dict()
                     .Set("id", r.id)
                     .Set("reference", r.reference)
                     .Set("open_in", r.open_in)
                     .Set("match_type", r.match_type)
                     .Set("container", r.container));
    }
    return std::move(reply).Run(
        Success(Value(Dict()
                          .Set("rules", std::move(out))
                          .Set("default_external", cfg.default_external))));
  }
  if (cmd == "space_routing.match") {
    auto* profile = ProfileManager::GetLastUsedProfile();
    const std::string target = space_routing::MatchRoute(
        profile, *args.FindString("url"),
        args.FindBool("from_external").value_or(false));
    return std::move(reply).Run(Success(Value(Dict().Set("target", target))));
  }
  if (cmd == "space_routing.open_external") {
    auto* window = FindWindow(*args.FindInt("window"));
    if (!window)
      return std::move(reply).Run(Error("not_found", "Unknown window"));
    const GURL url(*args.FindString("url"));
    if (!url.is_valid())
      return std::move(reply).Run(Error("invalid_args", "Invalid URL"));
    NavigateParams params(window, url, ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.open_from_external = true;
    Navigate(&params);
    auto* dest_win = params.browser.get();
    auto* contents = params.navigated_or_inserted_contents.get();
    auto* tab =
        contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
    if (!dest_win || !tab)
      return std::move(reply).Run(Error("failed", "External navigation failed"));
    return std::move(reply).Run(Success(Value(
        Dict()
            .Set("window", dest_win->GetSessionID().id())
            .Set("little", WindowSpaces::From(dest_win).little())
            .Set("space", OpenTabData::From(tab).space())
            .Set("tab", OpenTabData::Id(tab)))));
  }
  if (cmd == "boosts.create") {
    auto* profile = ProfileManager::GetLastUsedProfile();
    boosts::CreateParams params;
    params.domain = *args.FindString("domain");
    if (boosts::NormalizeDomain(params.domain).empty()) {
      return std::move(reply).Run(Error("invalid_args", "Empty boost domain"));
    }
    if (const auto* name = args.FindString("name")) {
      params.name = *name;
    }
    if (!boosts::ReadStyleChanges(args, params))
      return std::move(reply).Run(Error("invalid_args", "Invalid boost style"));
    params.active = args.FindBool("active").value_or(true);
    const auto created = boosts::Create(profile, params);
    auto payload = Dict()
                       .Set("id", created.id)
                       .Set("domain", created.domain)
                       .Set("active", created.active);
    boosts::ApplyToProfileTabs(
        profile, created.domain,
        base::BindOnce(
            [](Reply done, Dict result) {
              std::move(done).Run(Success(Value(std::move(result))));
            },
            std::move(reply), std::move(payload)));
    return;
  }
  if (cmd == "boosts.update") {
    auto* profile = ProfileManager::GetLastUsedProfile();
    boosts::UpdateParams params;
    params.domain = *args.FindString("domain");
    params.id = *args.FindString("id");
    if (!boosts::ReadStyleChanges(args, params))
      return std::move(reply).Run(Error("invalid_args", "Invalid boost style"));
    params.active = args.FindBool("active");
    auto updated = boosts::Update(profile, params);
    if (!updated.has_value()) {
      return std::move(reply).Run(Error("no_such_element", params.id));
    }
    auto payload = Dict()
                       .Set("id", updated->id)
                       .Set("domain", updated->domain)
                       .Set("active", updated->active);
    boosts::ApplyToProfileTabs(
        profile, updated->domain,
        base::BindOnce(
            [](Reply done, Dict result) {
              std::move(done).Run(Success(Value(std::move(result))));
            },
            std::move(reply), std::move(payload)));
    return;
  }
  if (cmd == "boosts.state") {
    auto* profile = ProfileManager::GetLastUsedProfile();
    return std::move(reply).Run(
        Success(Value(boosts::GetState(profile, *args.FindString("domain")))));
  }
  if (cmd == "boosts.import_shared") {
    std::vector<std::string> zaps;
    if (const auto* list = args.FindList("zap_selectors")) {
      for (const auto& item : *list) {
        if (!item.is_string()) {
          return std::move(reply).Run(
              Error("invalid_args", "Expected string zap_selectors"));
        }
        zaps.push_back(item.GetString());
      }
    }
    auto sanitized = boosts::ImportShared(*args.FindString("domain"),
                                          *args.FindString("custom_css"), zaps);
    if (!sanitized)
      return std::move(reply).Run(
          Error("invalid_args", "Invalid shared domain or selector"));
    List out_zaps;
    for (const auto& sel : sanitized->zap_selectors) {
      out_zaps.Append(sel);
    }
    return std::move(reply).Run(Success(
        Value(Dict()
                  .Set("sanitized_css", std::move(sanitized->sanitized_css))
                  .Set("zap_selectors", std::move(out_zaps)))));
  }
  if (cmd == "live_folder.get") {
    const auto& folder_id = *args.FindString("folder");
    auto state = live_folders::Get(folder_id);
    if (!state.has_value()) {
      return std::move(reply).Run(Error("no_such_folder", folder_id));
    }
    return std::move(reply).Run(Success(Value(std::move(*state))));
  }
  if (cmd == "live_folder.refresh") {
    const auto& folder_id = *args.FindString("folder");
    if (!live_folders::Exists(folder_id))
      return std::move(reply).Run(Error("no_such_folder", folder_id));
    CHECK(live_folders::Refresh(
        folder_id,
        base::BindOnce(
            [](Reply done, bool success) {
              if (!success)
                return std::move(done).Run(
                    Error("rejected", "Live Folder refresh failed",
                          Dict().Set("reason", "refresh-failed")));
              std::move(done).Run(Success(Value(Dict().Set("ok", true))));
            },
            std::move(reply))));
    return;
  }
  if (cmd == "container.create") {
    std::string name = *args.FindString("name");
    base::TrimWhitespaceASCII(name, base::TRIM_ALL, &name);
    if (name.empty() || name.size() > 400) {
      return std::move(reply).Run(Error("invalid_args", "Invalid container"));
    }
    auto* profile = ProfileManager::GetLastUsedProfile();
    if (profile->IsOffTheRecord()) {
      return std::move(reply).Run(
          Error("rejected", "Private window",
                Dict().Set("reason", "private-window")));
    }
    return std::move(reply).Run(Success(
        Value(Dict().Set("container", CreateContainer(profile, name)))));
  }
  if (cmd == "window.new") {
    const bool synced = args.FindBool("synced").value_or(true);
    auto* profile = ProfileManager::GetLastUsedProfile();
    auto* created = synced ? chrome::OpenEmptyWindow(profile, false)
                           : OpenUnsyncedWindow(profile);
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
  if (cmd == "library.rendered") {
    auto* panels = GetPanels(window);
    return ReadPanelElement(panels ? panels->Find("library") : nullptr,
                            *args.FindString("selector"), std::move(reply));
  }
  if (cmd == "settings.rendered") {
    return ReadPanelElement(
        FindDialog(ProfileManager::GetLastUsedProfile(), "settings"),
        *args.FindString("selector"), std::move(reply));
  }
  if (cmd == "settings.capture") {
    return CaptureSettingsWidget(ProfileManager::GetLastUsedProfile(),
                                 *args.FindString("path"), std::move(reply));
  }
  if (cmd.starts_with("library.") || cmd.starts_with("little_window.") ||
      cmd.starts_with("downloads.") || cmd.starts_with("welcome.") ||
      cmd.starts_with("settings.") || cmd.starts_with("popover.") ||
      cmd.starts_with("about.")) {
    return PanelCommand(cmd, window, args, std::move(reply));
  }
  if (cmd.starts_with("archive."))
    return ArchiveCommand(cmd, window, args, std::move(reply));
  if (cmd.starts_with("extensions.") || cmd == "dialog.respond") {
    return ExtensionCommand(cmd, window, args, std::move(reply));
  }
  if (cmd == "protected_media.set_enabled") {
    if (!protected_media::IsSupported())
      return std::move(reply).Run(
          Error("rejected", "Not supported in this build",
                Dict().Set("reason", "unsupported")));
    protected_media::SetEnabled(*args.FindBool("enabled"));
    return std::move(reply).Run(Success(Value(protected_media::ReadModule())));
  }
  if (cmd == "agents.state") {
    return std::move(reply).Run(Success(Value(
        Dict()
            .Set("prompt", agents::Prompt::Read())
            .Set("agents",
                 agents::List(ProfileManager::GetLastUsedProfile())))));
  }
  if (cmd == "agents.respond") {
    const auto* level = args.FindString("level");
    if (!agents::Prompt::Respond(
            *args.FindString("button"),
            agents::ParseLevel(level ? *level : "read")
                .value_or(agents::Level::kOff),
            args.FindBool("remember").value_or(false)))
      return std::move(reply).Run(
          Error("no_such_element", "No such answer in the prompt", Dict()));
    return std::move(reply).Run(Success(Value(Dict())));
  }
  if (cmd == "dialog.list") {
    List dialogs;
    auto* install = AppendInstallDialog(window, dialogs);
    // Identify the empty state from the owning window and its tab-modal UI.
    // Do not invent IDs for dialogs that lack automation adapters.
    for (auto* owner : GetAllBrowserWindowInterfaces()) {
      if (window && owner != window) {
        continue;
      }
      auto* view = BrowserView::GetBrowserViewForBrowser(owner);
      for (views::Widget* widget : views::Widget::GetAllOwnedWidgets(
               view->GetWidget()->GetNativeView())) {
        if (widget != install && !widget->IsClosed() && widget->IsVisible() &&
            widget->widget_delegate() &&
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
    return std::move(reply).Run(Success(Value(std::move(dialogs))));
  }
  if (cmd == "share.parse_url") {
    return std::move(reply).Run(
        Success(ParseShareURL(*ProfileManager::GetLastUsedProfile()->GetPrefs(),
                              GURL(*args.FindString("url")))));
  }
  if (cmd == "share.validate_document") {
    return std::move(reply).Run(Success(
        Value(Dict().Set("valid", ValidateShare(*args.FindDict("document"))))));
  }
  if (cmd == "security.defaults") {
    return std::move(reply).Run(Success(Value(
        Dict()
            .Set("telemetry_enabled",
                 g_browser_process->local_state()->GetBoolean(
                     metrics::prefs::kMetricsReportingEnabled))
            .Set("ai_chat_enabled",
                 base::FeatureList::IsEnabled(features::kGlic))
            .Set("gpc_enabled",
                 ProfileManager::GetLastUsedProfile()->GetPrefs()->GetBoolean(
                     universal_optout::prefs::kUniversalOptOutEnabled))
            .Set("engine_env_version", version_info::GetVersionNumber())
            .Set("marketing_version", kOpenDesktopVersion))));
  }
  if (cmd == "device_sync.project" || cmd == "device_sync.apply") {
    const auto* uploaded = args.FindDict("uploaded");
    if (uploaded) {
      for (auto [id, digest] : *uploaded) {
        if (id.empty() || !digest.is_string() || digest.GetString().empty())
          return std::move(reply).Run(
              Error("invalid_args", "Expected ID to digest map"));
      }
    }
    // A first projection names its profile. Everything after it belongs to that
    // profile, whichever one the user looks at in the meantime.
    const auto* id = args.FindString("profile");
    if (!id && uploaded)
      return std::move(reply).Run(Error("invalid_args", "Expected profile"));
    std::string_view reason = id ? "profile-unavailable" : "no-synced-window";
    for (auto* candidate : GetAllBrowserWindowInterfaces()) {
      auto* profile = candidate->GetProfile();
      auto* store = SidebarStore::For(profile);
      if (!store || candidate->GetType() != Window::TYPE_NORMAL ||
          !WindowSpaces::From(candidate).synced() ||
          (id ? store->id() != *id
              : profile != ProfileManager::GetLastUsedProfile()))
        continue;
      // Pins that are missing would look like pins the user deleted.
      if (!store->ready()) {
        reason = store->Refusal().empty() ? "sidebar-loading"
                                          : store->Refusal();
        break;
      }
      auto result =
          cmd == "device_sync.project"
              ? ProjectSidebar(candidate, uploaded)
              : ApplySidebar(candidate, *args.FindList("records"), uploaded);
      result.Set("profile", store->id());
      const auto* deleted =
          cmd == "device_sync.project" ? result.FindList("deleted") : nullptr;
      if (!deleted || deleted->empty())
        return std::move(reply).Run(Success(Value(std::move(result))));
      // The tombstones say which tabs went to the Archive, and why.
      auto ids = Strings(*deleted);
      return Archive::For(profile)->FindReasons(
          std::move(ids),
          base::BindOnce(
              [](Dict projection, Archive::Reasons found) {
                Dict archived;
                for (const auto& [tab, why] : found)
                  archived.Set(tab, static_cast<int>(why));
                projection.Set("archived", std::move(archived));
                return Success(Value(std::move(projection)));
              },
              std::move(result))
              .Then(std::move(reply)));
    }
    return std::move(reply).Run(Error("rejected", "Cannot sync this sidebar",
                                      Dict().Set("reason", reason)));
  }
  if (cmd == "migration.import_bookmarks" ||
      cmd == "migration.import_arc_sidebar" || cmd == "share.serialize_space") {
    if (window->GetProfile()->IsOffTheRecord())
      return std::move(reply).Run(
          Error("rejected", "Private window",
                Dict().Set("reason", "private-window")));
    if (cmd == "migration.import_bookmarks") {
      auto result = ImportBookmarks(window, *args.FindList("tree"));
      if (!result)
        return std::move(reply).Run(
            Error("rejected", "Invalid tree or bookmarks unavailable",
                  Dict().Set("reason", "invalid-import")));
      return std::move(reply).Run(Success(Value(std::move(*result))));
    }
    if (cmd == "migration.import_arc_sidebar") {
      auto result = ImportArcSidebar(window, *args.FindDict("sidebar_json"),
                                     args.FindString("profile_id"));
      if (!result)
        return std::move(reply).Run(
            Error("rejected", "Import limit exceeded",
                  Dict().Set("reason", "import-limit")));
      return std::move(reply).Run(Success(Value(std::move(*result))));
    }
    auto doc = SerializeSpace(window, *args.FindString("space"));
    if (doc.empty())
      return std::move(reply).Run(Error("no_such_space", cmd));
    bool valid = ValidateShare(doc);
    return std::move(reply).Run(Success(
        Value(Dict().Set("valid", valid).Set("document", std::move(doc)))));
  }
  if (cmd == "perf.idle_state")
    return SampleFrameActivity(window, std::move(reply));
  if (cmd == "ui.loading_indicator") {
    const auto indicator =
        GetLoadingIndicatorState(BrowserView::GetBrowserViewForBrowser(window));
    return std::move(reply).Run(
        Success(Value(Dict()
                          .Set("visible", indicator.visible)
                          .Set("long_load", indicator.long_load))));
  }
  if (cmd == "ui.show_toast") {
    const auto& kind = *args.FindString("kind");
    auto* delegate =
        SidebarOverlayDelegate::Get(window->GetUnownedUserDataHost());
    if (!delegate || kind.empty())
      return std::move(reply).Run(
          Error("rejected", "Toast unavailable",
                Dict().Set("reason", "toast-unavailable")));
    std::string message = kind.starts_with("zen-") ? kind.substr(4) : kind;
    if (message.ends_with("-toast"))
      message.resize(message.size() - 6);
    if (message.empty())
      return std::move(reply).Run(Error("invalid_args", "Missing toast name"));
    std::ranges::replace(message, '-', ' ');
    message.front() = base::ToUpperASCII(message.front());
    if (kind == "zen-tabs-renamed")
      message = "Tab renamed";
    else if (kind == "zen-share-imported-toast")
      message = "Import complete";
    else if (kind == "zen-share-error-toast")
      message = "Could not import this share";
    delegate->Toast(kind, message, {});
    auto state = State(window);
    int count = 0;
    for (const auto& toast : *state.FindList("toasts")) {
      if (*toast.GetDict().FindString("kind") == kind)
        ++count;
    }
    return std::move(reply).Run(Success(Value(Dict().Set("count", count))));
  }
  if (cmd == "integrations.panel_state" || cmd == "integrations.panel_action") {
    std::string action;
    if (cmd == "integrations.panel_action") {
      action = *args.FindString("action");
      if (action != "enable" && action != "close" && action != "dismiss")
        return std::move(reply).Run(
            Error("invalid_args", "Unknown panel action"));
    }
    return std::move(reply).Run(Success(Value(CalendarPanel(window, action))));
  }
  if (cmd == "pref.set") {
    const auto& name = *args.FindString("name");
    auto* prefs = ProfileManager::GetLastUsedProfile()->GetPrefs();
    constexpr std::string_view switches[] = {
        "library.enabled",
        "library.history.closed_tabs",
        "library.media.enabled",
        "sidebar.on_right",
        "view.sidebar_expanded",
        "view.use_single_toolbar",
        "containers.enabled",
        "spaces.wrap_around",
        "tabs.select_recently_used_on_close",
        "welcome.seen",
        "migration.bookmarks_as_pinned_folders",
        "window_drag.enabled",
        "device_sync.normal_tabs",
        "tabs.rename_tabs",
        "urlbar.open_pinned_in_new_tab",
        "urlbar.site_search",
        "urlbar.suggest_openpage",
        "search.suggest_enabled",
        "urlbar.quick_actions",
        "urlbar.enable_overrides",
        "view.enable_loading_indicator",
        "integrations.enabled",
        "integrations.google_calendar.enabled",
        "integrations.google_calendar.prompted",
        "integrations.github.enabled",
        "integrations.github.prompted",
        "translate.enabled",
        "privacy.global_privacy_control"};
    if (std::ranges::contains(switches, name)) {
      auto value = args.FindBool("value");
      if (!value)
        return std::move(reply).Run(Error("invalid_args", "Expected boolean"));
      std::string key = "open." + name;
      if (name == "privacy.global_privacy_control")
        key = universal_optout::prefs::kUniversalOptOutEnabled;
      else if (name == "search.suggest_enabled")
        key = prefs::kSearchSuggestEnabled;
      else if (name == "containers.enabled")
        key = kContainersEnabledPref;
      prefs->SetBoolean(key, *value);
      return std::move(reply).Run(Success());
    }
    if (name == "privacy.block_third_party_cookies") {
      auto value = args.FindBool("value");
      if (!value)
        return std::move(reply).Run(Error("invalid_args", "Expected boolean"));
      prefs->SetInteger(
          prefs::kCookieControlsMode,
          static_cast<int>(
              *value ? content_settings::CookieControlsMode::kBlockThirdParty
                     : content_settings::CookieControlsMode::kIncognitoOnly));
      return std::move(reply).Run(Success());
    }
    if (name == "urlbar.wait_to_clear") {
      auto value = args.FindInt("value");
      if (!value || *value < 0)
        return std::move(reply).Run(
            Error("invalid_args", "Expected milliseconds"));
      prefs->SetInteger("open." + name, *value);
      return std::move(reply).Run(Success());
    }
    if (name == "window_drag.height_percentage") {
      auto value = args.FindInt("value");
      if (!value)
        return std::move(reply).Run(Error("invalid_args", "Expected percentage"));
      prefs->SetInteger("open." + name, *value);
      return std::move(reply).Run(Success());
    }
    if (name == "archive.hours") {
      auto value = args.FindInt("value");
      if (!value || !std::ranges::contains(kArchiveHours, *value))
        return std::move(reply).Run(Error("invalid_args", "Expected hours"));
      prefs->SetInteger(kArchiveHoursPref, *value);
      return std::move(reply).Run(Success());
    }
    if (name == "migration.bookmarks_max_tabs") {
      auto value = args.FindInt("value");
      if (!value || *value < 0)
        return std::move(reply).Run(
            Error("invalid_args", "Expected tab limit"));
      prefs->SetInteger("open." + name, *value);
      return std::move(reply).Run(Success());
    }
    if (name == "translate.disk_quota_mb") {
      auto value = args.FindInt("value");
      if (!value || *value < translate::kMinDiskQuotaMb ||
          *value > translate::kMaxDiskQuotaMb) {
        return std::move(reply).Run(
            Error("invalid_args", "Expected disk quota in MB"));
      }
      prefs->SetInteger(translate::kDiskQuotaMbPref, *value);
      return std::move(reply).Run(Success());
    }
    if (name == "translate.target_language") {
      const auto* value = args.FindString("value");
      if (!value) {
        return std::move(reply).Run(Error("invalid_args", "Expected string"));
      }
      prefs->SetString(translate::kTargetLanguagePref, *value);
      return std::move(reply).Run(Success());
    }
    if (name == "library.media.folders") {
      auto* value = args.FindString("value");
      if (!value)
        return std::move(reply).Run(Error("invalid_args", "Expected string"));
      prefs->SetString("open.library.media.folders", *value);
      return std::move(reply).Run(Success());
    }
    if (name == "share.base_url") {
      auto* value = args.FindString("value");
      GURL url(value ? *value : "");
      if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() || url.has_username() ||
          url.has_password())
        return std::move(reply).Run(Error("invalid_args", "Expected web URL"));
      prefs->SetString("open." + name, *value);
      return std::move(reply).Run(Success());
    }
    if (name == "urlbar.replace_newtab" ||
        name == "privacy.query_stripping.strip_on_share.enabled" ||
        name == "boosts.enabled" || name == "media.controls_enabled" ||
        name == "media.auto_pip" || name == "spaces.separate_essentials") {
      auto value = args.FindBool("value");
      if (!value)
        return std::move(reply).Run(Error("invalid_args", "Expected boolean"));
      if (name == "boosts.enabled") {
        prefs->SetBoolean(boosts::kBoostsEnabledPref, *value);
        return std::move(reply).Run(Success());
      }
      if (name == "media.controls_enabled") {
        prefs->SetBoolean(media_controls::kMediaControlsEnabledPref, *value);
        return std::move(reply).Run(Success());
      }
      if (name == "media.auto_pip") {
        prefs->SetBoolean(media_controls::kAutoPipEnabledPref, *value);
        return std::move(reply).Run(Success());
      }
      if (name == "spaces.separate_essentials") {
        prefs->SetBoolean(kSeparateEssentialsPref, *value);
        return std::move(reply).Run(Success());
      }
      prefs->SetBoolean(name == "urlbar.replace_newtab"
                            ? "open.urlbar.replace_newtab"
                            : "open.strip_on_share",
                        *value);
      return std::move(reply).Run(Success());
    }
    if (name.starts_with("shortcuts.conflict.")) {
      const auto* value = args.FindString("value");
      if (!value) {
        return std::move(reply).Run(Error("invalid_args", "Expected string"));
      }
      const auto action = std::string_view(name).substr(
          std::string_view("shortcuts.conflict.").size());
      const auto status = SetShortcutConflict(
          ProfileManager::GetLastUsedProfile(), action, *value);
      if (status == ShortcutPrefError::kInvalidArgs) {
        return std::move(reply).Run(
            Error("invalid_args", "Invalid shortcut conflict preference"));
      }
      if (status == ShortcutPrefError::kLocked) {
        return std::move(reply).Run(
            Error("rejected", "Shortcut conflict policy is locked",
                  Dict().Set("reason", "conflict-locked")));
      }
      return std::move(reply).Run(Success());
    }
    if (name == "pinned.close_behavior") {
      const auto* value = args.FindString("value");
      if (!value || !ValidPinnedCloseBehavior(*value))
        return std::move(reply).Run(
            Error("invalid_args", "Unsupported pinned close behavior"));
      prefs->SetString("open.pinned.close_behavior", *value);
      return std::move(reply).Run(Success());
    }
    if (name == "peek.other_sites" || name == "peek.shift_click") {
      const auto value = args.FindBool("value");
      if (!value)
        return std::move(reply).Run(Error("invalid_args", "A boolean"));
      ProfileManager::GetLastUsedProfile()->GetPrefs()->SetBoolean(
          name == "peek.other_sites" ? kPeekOtherSites : kPeekShiftClick,
          *value);
      return std::move(reply).Run(Success());
    }
    if (name != "glance.activation_modifiers") {
      return std::move(reply).Run(Error("invalid_args", "Preference"));
    }
    const auto* value = args.FindString("value");
    if (!value || (*value != "ctrl" && *value != "alt" && *value != "meta" &&
                   *value != "none")) {
      return std::move(reply).Run(Error("invalid_args", "Invalid modifier"));
    }
    ProfileManager::GetLastUsedProfile()->GetPrefs()->SetString(kGlanceModifier,
                                                                *value);
    return std::move(reply).Run(Success());
  }
  if (cmd == "urlbar.notify") {
    auto* bar = FloatingUrlbar(BrowserView::GetBrowserViewForBrowser(window));
    if (!bar)
      return std::move(reply).Run(Error("not_visible", "No address popup"));
    std::vector<Urlbar::Button> buttons;
    for (const auto& value : *args.FindList("buttons")) {
      const auto* button = value.GetIfDict();
      if (!button || !Valid(*button, "label:s action:s") ||
          !ImplementsAction(*button->FindString("action")))
        return std::move(reply).Run(Error("invalid_args", "Unknown button"));
      buttons.push_back(
          {*button->FindString("label"),
           base::BindOnce(
               [](base::WeakPtr<Window> owner, std::string id) {
                 if (owner)
                   RunAction(owner.get(), id);
               },
               window->GetWeakPtr(), *button->FindString("action"))});
    }
    bar->ShowNotification(*args.FindString("title"),
                          *args.FindString("description"), std::move(buttons));
    return std::move(reply).Run(Success());
  }
  if (cmd == "command.run") {
    const auto& action = *args.FindString("action");
    if (action != "glance-split" && action != "glance-expand") {
      if (ImplementsAction(action))
        return std::move(reply).Run(
            RunAction(window, action)
                ? Success()
                : Error("rejected", action,
                        Dict().Set("reason", "unavailable")));
      return std::move(reply).Run(Error("not_implemented", action));
    }
    if (!RunGlance(window, action == "glance-split" ? GlanceCommand::kSplit
                                                    : GlanceCommand::kExpand)) {
      return std::move(reply).Run(
          Error("rejected", action, Dict().Set("reason", "unavailable")));
    }
    return std::move(reply).Run(Success());
  }
  if (cmd == "split.create") {
    auto& ids = *args.FindList("tabs");
    auto& layout = *args.FindString("layout");
    if (ids.size() < 2 ||
        (layout != "vsep" && layout != "hsep" && layout != "grid")) {
      return std::move(reply).Run(Error("invalid_args", "Invalid split"));
    }
    Panes panes;
    for (const auto& id : ids) {
      if (!id.is_string()) {
        return std::move(reply).Run(Error("invalid_args", "Expected tab ID"));
      }
      auto* tab = FindTab(nullptr, id.GetString());
      if (!tab) {
        return std::move(reply).Run(
            Error("no_such_tab", cmd, Dict().Set("tab", id.GetString())));
      }
      if (std::ranges::contains(panes, tab)) {
        return std::move(reply).Run(Error("invalid_args", "Duplicate tab"));
      }
      panes.push_back(tab);
    }
    auto reason = CreateSplit(panes, layout);
    if (!reason.empty()) {
      return std::move(reply).Run(
          Error("rejected", "Cannot split tabs", Dict().Set("reason", reason)));
    }
    return std::move(reply).Run(Success(
        Value(Dict().Set("split", panes.front()->GetSplit()->ToString()))));
  }
  if (cmd == "session.restore") {
    SessionRestore::RestoreSessionAfterCrash(window);
    return std::move(reply).Run(Success());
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
    std::string container_id;
    if (auto* container = args.FindString("container");
        container && !container->empty()) {
      if (!HasContainer(window->GetProfile(), *container)) {
        return std::move(reply).Run(Error("invalid_args", "Unknown container"));
      }
      container_id = *container;
    }
    if (window->GetProfile()->IsOffTheRecord()) {
      return std::move(reply).Run(
          Error("rejected", "Private window",
                Dict().Set("reason", "private-window")));
    }
    auto id =
        WindowSpaces::From(window).Create(window, name, glyph, container_id);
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
    RestorePreview(window);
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
#if BUILDFLAG(IS_MAC)
  if (cmd == "input.menubar_progress") {
    return std::move(reply).Run(
        SetMacMenubarProgress(window, *args.FindInt("percent")));
  }
  if (cmd == "input.caption_drag") {
    return std::move(reply).Run(DragMacCaption(window, args));
  }
  if (cmd == "input.sidebar_move") {
    return std::move(reply).Run(MoveInWindow(
        window, gfx::Point(*args.FindInt("x"), *args.FindInt("y"))));
  }
  if (cmd == "sidebar.minimum_width") {
    auto* view = BrowserView::GetBrowserViewForBrowser(window);
    auto* sidebar = view->vertical_tab_strip_region_view_for_testing();
    const int change = (args.FindBool("restore").value_or(false)
                            ? tabs::kVerticalTabStripDefaultUncollapsedWidth
                            : tabs::kVerticalTabStripUncollapsedMinWidth) -
                       sidebar->width();
    // The same call as from the handle, which moves the other way on the right.
    sidebar->OnResize(GetFrameMode(view).right ? -change : change, true);
    return std::move(reply).Run(Success());
  }
#endif
  if (cmd == "ui.layout") {
    return Layout(window, std::move(reply));
  }
  if (cmd == "capture.tab_drag") {
    return Layout(window,
                  base::BindOnce(&CaptureTabDrag, window->GetWeakPtr(),
                                 *args.FindString("tab"), *args.FindString("path"),
                                 std::move(reply)));
  }
  if (cmd == "capture.window") {
    return Layout(window,
                  base::BindOnce(&CaptureLayout, window->GetWeakPtr(),
                                 *args.FindString("path"), std::move(reply)));
  }
  if (cmd == "ui.reveal_frames") {
    auto* view = BrowserView::GetBrowserViewForBrowser(window);
    return std::move(reply).Run(
        Success(Value(Dict().Set("frames", TakeRevealFrames(view)))));
  }
  if (cmd == "ui.state") {
    return std::move(reply).Run(Success(Value(State(window))));
  }
  if (cmd == "ui.accessible") {
    auto* root = BrowserView::GetBrowserViewForBrowser(window)
                     ->GetWidget()
                     ->GetRootView();
    return std::move(reply).Run(
        Success(Value(AccessibleTree(root->GetNativeViewAccessible()))));
  }
  if (cmd == "tab.open") {
    return std::move(reply).Run(OpenTab(window, args));
  }
  if (cmd == "live_folder.create") {
    if (window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
        WindowSpaces::From(window).little())
      return std::move(reply).Run(
          Error("rejected", "Live Folder unavailable",
                Dict().Set("reason", "non-normal-window")));
    const auto& type = *args.FindString("type");
    const bool is_rss = type == "rss";
    const bool is_github_pr = type == "github:pull-requests";
    const bool is_github_issues = type == "github:issues";
    if (!is_rss && !is_github_pr && !is_github_issues) {
      return std::move(reply).Run(
          Error("invalid_args", "Unsupported live folder type"));
    }
    std::string raw_url = *args.FindString("url");
    if (raw_url.empty() && !is_rss) {
      raw_url = is_github_pr ? "https://github.com/pulls"
                             : "https://github.com/issues/assigned";
    }
    GURL url(raw_url);
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
      return std::move(reply).Run(Error("invalid_args", "Invalid feed URL"));
    }
    if (window->GetProfile()->IsOffTheRecord()) {
      return std::move(reply).Run(
          Error("rejected", "Private window",
                Dict().Set("reason", "private-window")));
    }
    const auto* name = args.FindString("name");
    std::string id =
        live_folders::Create(window, type, url, name ? *name : std::string());
    return std::move(reply).Run(Success(Value(Dict().Set("folder", id))));
  }
  if (cmd == "site_control.open") {
    auto* ctrl = site_control::SiteControlController::From(window);
    if (!ctrl) {
      return std::move(reply).Run(
          Error("rejected", "Site Control unavailable",
                Dict().Set("reason", "site-control-unavailable")));
    }
    if (!ctrl->Open())
      return std::move(reply).Run(
          Error("rejected", "Site Control unavailable",
                Dict().Set("reason", "missing-anchor")));
    return std::move(reply).Run(Success(Value(Dict().Set("open", true))));
  }
  if (cmd == "site_control.close") {
    auto* ctrl = site_control::SiteControlController::From(window);
    if (!ctrl) {
      return std::move(reply).Run(
          Error("rejected", "Site Control unavailable",
                Dict().Set("reason", "site-control-unavailable")));
    }
    return std::move(reply).Run(
        Success(Value(Dict().Set("open", ctrl->Close()))));
  }
  if (cmd == "translate.models") {
    const auto& action = *args.FindString("action");
    auto* store = translate::GetModelBackend(window->GetProfile());
    if (action == "list") {
      if (!store) {
        return std::move(reply).Run(
            Success(Value(Dict().Set("models", List()))));
      }
      return store->ListInstalled(base::BindOnce(
          [](Reply done, std::vector<translate::InstalledModelInfo> models) {
            List out;
            for (const auto& info : models) {
              out.Append(
                  Dict()
                      .Set("pair", info.pair)
                      .Set("version", info.version)
                      .Set("disk_bytes", static_cast<double>(info.disk_bytes)));
            }
            std::move(done).Run(
                Success(Value(Dict().Set("models", std::move(out)))));
          },
          std::move(reply)));
    }
    if (action == "remove") {
      const auto* pair = args.FindString("pair");
      if (!pair || pair->empty()) {
        return std::move(reply).Run(Error("invalid_args", "Expected pair"));
      }
      if (!store) {
        return std::move(reply).Run(
            Success(Value(Dict().Set("removed", false))));
      }
      return store->RemovePair(
          *pair,
          base::BindOnce(
              [](Reply done, bool removed) {
                std::move(done).Run(
                    Success(Value(Dict().Set("removed", removed))));
              },
              std::move(reply)));
    }
    return std::move(reply).Run(
        Error("invalid_args", "Expected list|remove"));
  }
  if (cmd == "translate.crash_engine") {
    auto* engine = translate::GetEngineBackend(window->GetProfile());
    if (!engine) {
      return std::move(reply).Run(
          Success(Value(Dict().Set("crashed", false))));
    }
    if (args.FindBool("teardown").value_or(false)) {
      engine->TeardownNow();
      return std::move(reply).Run(
          Success(Value(Dict().Set("crashed", false).Set("torn_down", true))));
    }
    return std::move(reply).Run(Success(
        Value(Dict().Set("crashed", engine->SimulateCrashForTesting()))));
  }
  if (cmd == "site_control.copied_boost") {
    auto* ctrl = site_control::SiteControlController::From(window);
    if (!ctrl || !ctrl->editing())
      return std::move(reply).Run(Error("not_visible", "Boost editor closed"));
    // Only expose the fields of this transfer, never unrelated clipboard data.
    return ui::Clipboard::GetForCurrentThread()->ReadText(
        ui::ClipboardBuffer::kCopyPaste, std::nullopt,
        base::BindOnce(
            [](Reply done, std::string id, std::u16string text) {
              auto data = base::JSONReader::ReadDict(base::UTF16ToUTF8(text),
                                                     base::JSON_PARSE_RFC);
              if (!data || !data->FindString("id") ||
                  *data->FindString("id") != id)
                return std::move(done).Run(Success(Value()));
              Dict result;
              for (const char* field : {"domain", "custom_css", "version"}) {
                if (auto* value = data->FindString(field))
                  result.Set(field, *value);
              }
              std::move(done).Run(Success(Value(std::move(result))));
            },
            std::move(reply), *args.FindString("id")));
  }
  if (cmd == "site_control.rendered") {
    auto* ctrl = site_control::SiteControlController::From(window);
    if (!ctrl)
      return std::move(reply).Run(
          Error("not_visible", "Site Control unavailable"));
    auto* panel = ctrl->overlay();
    if (!panel || !panel->IsDrawn() || !Live(panel->web_contents()))
      return std::move(reply).Run(Success(Value()));
    std::string script = base::StrCat(
        {"(() => {const el=document.querySelector(",
         base::GetQuotedJSONString(*args.FindString("selector")),
         "); "
         "if(!el?.checkVisibility({opacityProperty:true,visibilityProperty:"
         "true}))"
         "return null; const {x,y,width,height}=el.getBoundingClientRect();"
         "if(!width||!height||!el.contains(document.elementFromPoint(x+width/"
         "2,y+height/2)))"
         "return null; return "
         "{x,y,width,height,text:el.innerText,disabled:!!el.disabled,"
         "state:el.getAttribute('state')};})()"});
    return panel->web_contents()
        ->GetPrimaryMainFrame()
        ->ExecuteJavaScriptInIsolatedWorld(
            base::UTF8ToUTF16(script),
            base::BindOnce(
                [](base::WeakPtr<Window> owner, Reply done, Value geometry) {
                  // The DOM can change before the frame's solid rectangles
                  // reach Views. A picker is usable only after both agree.
                  auto* site =
                      site_control::SiteControlController::From(owner.get());
                  if (!site)
                    return std::move(done).Run(
                        Error("not_visible", "Site Control unavailable"));
                  if (geometry.is_dict()) {
                    const auto& box = geometry.GetDict();
                    gfx::Point center(box.FindDouble("x").value() +
                                          box.FindDouble("width").value() / 2,
                                      box.FindDouble("y").value() +
                                          box.FindDouble("height").value() / 2);
                    auto* overlay = site->overlay();
                    if (overlay && overlay->HitTestPoint(center))
                      return std::move(done).Run(Success(std::move(geometry)));
                  }
                  std::move(done).Run(Success(Value()));
                },
                window->GetWeakPtr(), std::move(reply)),
            ISOLATED_WORLD_ID_OPEN_AUTOMATION);
  }
  if (cmd == "site_control.state") {
    auto* ctrl = site_control::SiteControlController::From(window);
    if (!ctrl || !window->GetTabStripModel()->GetActiveWebContents()) {
      return std::move(reply).Run(
          Error("rejected", "Site Control unavailable",
                Dict().Set("reason", "site-control-unavailable")));
    }
    auto state = ctrl->GetState();
    auto* owner = BrowserView::GetBrowserViewForBrowser(window);
    if (!owner)
      return std::move(reply).Run(Error("not_visible", "Window closed"));
    owner->GetWidget()->LayoutRootViewIfNecessary();
    auto* pane = owner->GetContentsContainerViewFor(
        window->GetTabStripModel()->GetActiveWebContents());
    auto* mark = pane ? pane->GetViewByID(kDeveloperMarkId) : nullptr;
    state.Set("developer_toolbar_height",
              mark && mark->IsDrawn() && !mark->size().IsEmpty()
                  ? mark->parent()->height()
                  : 0);
    return std::move(reply).Run(Success(Value(std::move(state))));
  }
  if (cmd == "site_control.toggle_permission") {
    auto* ctrl = site_control::SiteControlController::From(window);
    if (!ctrl) {
      return std::move(reply).Run(
          Error("rejected", "Site Control unavailable",
                Dict().Set("reason", "site-control-unavailable")));
    }
    const auto& perm = *args.FindString("permission");
    auto [err, state] = ctrl->TogglePermission(perm);
    if (!err.empty()) {
      return std::move(reply).Run(
          Error(err, perm,
                err == "rejected" ? Dict().Set("reason", "ineligible-origin")
                                  : Dict().Set("permission", perm)));
    }
    return std::move(reply).Run(
        Success(Value(Dict().Set("permission", perm).Set("state", state))));
  }
  if (cmd == "media.state") {
    auto* ctrl = media_controls::MediaControlsController::From(window);
    if (!ctrl) {
      return std::move(reply).Run(
          Error("rejected", "Media unavailable",
                Dict().Set("reason", "media-unavailable")));
    }
    return std::move(reply).Run(Success(Value(ctrl->GetState())));
  }
  if (cmd == "essentials.list") {
    const auto& model = WindowSpaces::From(window);
    List visible, all;
    for (auto* tab : SidebarTabs(window)) {
      const auto& data = OpenTabData::From(tab);
      if (data.parent() || data.kind() != TabKind::kEssential) {
        continue;
      }
      const std::string id = OpenTabData::Id(tab);
      all.Append(id);
      if (data.Visible(model)) {
        visible.Append(id);
      }
    }
    return std::move(reply).Run(Success(Value(
        Dict().Set("visible", std::move(visible)).Set("all", std::move(all)))));
  }
  if (cmd == "input.drag") {
    const int steps = args.FindInt("steps").value_or(6);
    if (steps < 1 || steps > 60) {
      return std::move(reply).Run(
          Error("invalid_args", "Expected 1..60 drag steps"));
    }
    return std::move(reply).Run(
        SendDrag(window,
                 gfx::Point(*args.FindInt("from_x"), *args.FindInt("from_y")),
                 gfx::Point(*args.FindInt("to_x"), *args.FindInt("to_y")),
                 steps, args.FindBool("cancel").value_or(false)));
  }
  if (cmd == "input.key") {
    if (const auto* surface = args.FindString("surface")) {
      if (*surface == "settings" ||
          (BUILDFLAG(IS_MAC) && *surface == "about")) {
        auto* dialog = FindDialog(window->GetProfile(), *surface);
        if (!dialog || !dialog->IsDrawn() || !dialog->web_contents() ||
            !Live(dialog->web_contents()))
          return std::move(reply).Run(Error("not_visible", "Dialog closed"));
        dialog->GetWidget()->Activate();
        dialog->RequestFocus();
        reply = InputAck::Hold(dialog->web_contents()->GetPrimaryMainFrame(),
                               blink::WebInputEvent::Type::kRawKeyDown,
                               std::move(reply));
        return std::move(reply).Run(
            SendKeyNative(dialog->GetWidget()->GetNativeWindow(), args));
      }
      if (*surface == "library") {
        auto* panels = GetPanels(window);
        auto* lib = panels ? panels->Find("library") : nullptr;
        if (!lib || !lib->IsDrawn() || !lib->web_contents() ||
            !Live(lib->web_contents()))
          return std::move(reply).Run(Error("not_visible", "Library closed"));
        lib->RequestFocus();
        reply = InputAck::Hold(lib->web_contents()->GetPrimaryMainFrame(),
                               blink::WebInputEvent::Type::kRawKeyDown,
                               std::move(reply));
        return std::move(reply).Run(SendKey(window, args));
      }
      return std::move(reply).Run(
          Error("invalid_args", "Unsupported input.key surface"));
    }
#if BUILDFLAG(IS_WIN)
    // Window-modal Views dialogs have a separate Aura host on Windows.
    // Dispatch to the owning window's active modal, as real keyboard input
    // would. The parent host cannot route Enter or Escape to that dialog.
    views::Widget* modal = nullptr;
    int count = 0;
    for (views::Widget* widget : views::Widget::GetAllOwnedWidgets(
             window->GetWindow()->GetNativeWindow())) {
      auto* delegate = widget->widget_delegate();
      if (widget->IsClosed() || !widget->IsVisible() || !delegate ||
          !delegate->AsDialogDelegate() ||
          delegate->GetModalType() != ui::mojom::ModalType::kWindow)
        continue;
      ++count;
      modal = widget;
      if (widget->IsActive())
        break;
    }
    if (modal) {
      // Headless windows may lack OS activation. Never choose arbitrarily
      // between multiple inactive dialogs.
      if (count > 1 && !modal->IsActive())
        return std::move(reply).Run(Error("not_visible", "No active modal"));
      return std::move(reply).Run(
          SendKeyNative(modal->GetNativeWindow(), args));
    }
#endif
    // The page gets a key first and can leave it to the menu bar: Select All
    // reaches a text field only after that. Text that follows must wait.
    if (auto* web =
            FocusedWebView(BrowserView::GetBrowserViewForBrowser(window));
        web && web->web_contents() &&
        web->web_contents()->IsFocusedElementEditable()) {
      reply = InputAck::Hold(web->web_contents()->GetFocusedFrame(),
                             blink::WebInputEvent::Type::kRawKeyDown,
                             std::move(reply));
    }
    auto weak = window->GetWeakPtr();
    auto result = SendKey(window, args);
    if (!weak || !result.FindBool("ok").value())
      return std::move(reply).Run(std::move(result));
    return AfterShortcut(
        BrowserView::GetBrowserViewForBrowser(window),
        base::BindOnce(
            [](Reply reply, bool ok) {
              std::move(reply).Run(
                  ok ? Success()
                     : Error("timeout", "No shortcut acknowledgement"));
            },
            std::move(reply)));
  }
  if (cmd == "ui.menu_bar") {
#if BUILDFLAG(IS_MAC)
    return std::move(reply).Run(ChooseMenuBarItem(*args.FindString("item")));
#else
    return std::move(reply).Run(Error("not_implemented", cmd));
#endif
  }
  if (cmd == "ui.app_menu") {
    const auto& item = *args.FindString("item");
    if (item != "basics" && item != "news") {
      return std::move(reply).Run(
          Error("invalid_args", "Expected basics|news"));
    }
    auto* menu = BrowserView::GetBrowserViewForBrowser(window)
                     ->toolbar_button_provider()
                     ->GetAppMenuControl();
    menu->ShowMenu();
    const int command = item == "basics" ? IDC_CHROME_TIPS : IDC_CHROME_WHATS_NEW;
    bool offered = false;
    if (auto* action_menu = menu->GetActionAppMenuForTesting()) {
      // The action menu registers footer buttons in its command map. They
      // share a single MenuItemView and have no individual menu rows.
      const auto& entries = action_menu->command_to_action_map_for_testing();
      auto entry = entries.find(item == "basics" ? kActionChromeTips
                                                 : kActionChromeWhatsNew);
      if (entry != entries.end()) {
        auto* action = entry->second->GetActionItem();
        offered = action->GetVisible() && action->GetEnabled();
      }
    } else {
      auto* row =
          menu->GetRootMenuItemViewForTesting()->GetMenuItemByID(command);
      offered = row && row->GetVisible() && row->GetEnabled();
    }
    // What a click on the row does, with its count in the metrics.
    if (offered)
      menu->ExecuteCommandForTesting(command, 0);
    menu->CloseMenu();
    return std::move(reply).Run(
        offered ? Success() : Error("not_visible", "The menu has no such item"));
  }
  if (cmd == "ui.context_menu") {
    auto* view = BrowserView::GetBrowserViewForBrowser(window);
    if (!view || !view->GetIsNormalType()) {
      return std::move(reply).Run(Error("not_visible", "No browser view"));
    }
    const std::string action =
        args.FindString("action") ? *args.FindString("action") : "open";
    if (action == "close") {
      CloseTabContextMenu(view);
      return std::move(reply).Run(Success(Value(Dict().Set("open", false))));
    }
    // These two also cover the folder and Space menus that a right-click
    // opens.
    if (action == "read") {
      auto items = ReadMenu(view);
      auto state = Dict().Set("open", items.has_value());
      if (items)
        state.Set("items", std::move(*items));
      return std::move(reply).Run(Success(Value(std::move(state))));
    }
    if (action == "choose") {
      const auto* id = args.FindString("id");
      if (!id)
        return std::move(reply).Run(Error("invalid_args", "Missing id"));
      if (!ChooseMenuItem(view, *id))
        return std::move(reply).Run(
            Error("not_visible", "No enabled menu item with this id"));
      return std::move(reply).Run(Success());
    }
    if (action != "open") {
      return std::move(reply).Run(
          Error("invalid_args", "Expected open|read|choose|close"));
    }
    const auto* tab_id = args.FindString("tab");
    if (!tab_id) {
      return std::move(reply).Run(Error("invalid_args", "Missing tab"));
    }
    auto* tab = FindTab(window, *tab_id);
    if (!tab) {
      return std::move(reply).Run(
          Error("no_such_tab", cmd, Dict().Set("tab", *tab_id)));
    }
    auto* sidebar = VisibleSidebar(view);
    if (!sidebar || !sidebar->IsDrawn()) {
      return std::move(reply).Run(Error("not_visible", "Sidebar hidden"));
    }
    auto* ui = SidebarUI::ForContents(sidebar->web_contents());
    if (!ui) {
      return std::move(reply).Run(Error("not_visible", "Sidebar not ready"));
    }
    const auto sidebar_bounds = ClientBounds(view, sidebar);
    const std::string wanted = "tab:" + OpenTabData::Id(tab);
    using Rows = std::optional<std::vector<mojom::SidebarRegionPtr>>;
    ui->GetRowBounds(mojo::WrapCallbackWithDefaultInvokeIfNotRun(
        base::BindOnce(
            [](base::WeakPtr<Window> owner, std::string tid, std::string wanted,
               gfx::Rect sb, Reply done, Rows rows) {
              if (!owner) {
                return std::move(done).Run(
                    Error("no_such_window", "Window closed"));
              }
              auto* bview = BrowserView::GetBrowserViewForBrowser(owner.get());
              if (!bview) {
                return std::move(done).Run(
                    Error("not_visible", "No browser view"));
              }
              if (!rows) {
                return std::move(done).Run(
                    Error("not_visible", "Sidebar bounds unavailable"));
              }
              bool found = false;
              int cx = 0;
              int cy = 0;
              for (const auto& row : *rows) {
                if (row->id == wanted && row->visible && row->width > 0 &&
                    row->height > 0) {
                  cx = std::round(sb.x() + row->x + row->width / 2.0);
                  cy = std::round(sb.y() + row->y + row->height / 2.0);
                  found = true;
                  break;
                }
              }
              if (!found) {
                return std::move(done).Run(
                    Error("not_visible", "Tab row not visible"));
              }
              auto payload = Dict()
                                 .Set("open", true)
                                 .Set("tab", tid)
                                 .Set("x", cx)
                                 .Set("y", cy);
              if (!OpenTabContextMenu(bview, tid, cx, cy)) {
                return std::move(done).Run(
                    Error("not_visible", "Context menu did not open"));
              }
              payload.Set("items", *ReadMenu(bview));
              std::move(done).Run(Success(Value(std::move(payload))));
            },
            window->GetWeakPtr(), OpenTabData::Id(tab), wanted, sidebar_bounds,
            std::move(reply)),
        Rows()));
    return;
  }
  if (cmd == "input.type") {
    if (const auto* surface = args.FindString("surface")) {
      if (*surface != "settings")
        return std::move(reply).Run(
            Error("invalid_args", "Unsupported input.type surface"));
      auto* dialog = FindDialog(window->GetProfile(), "settings");
      if (!dialog || !dialog->IsDrawn() || !dialog->web_contents() ||
          !dialog->web_contents()->IsFocusedElementEditable())
        return std::move(reply).Run(
            Error("not_visible", "No focused text input in Settings"));
      auto contents = dialog->web_contents()->GetWeakPtr();
      auto result = SendTextNative(dialog->GetWidget()->GetNativeWindow(),
                                   dialog, *args.FindString("text"));
      if (!result.FindBool("ok").value())
        return std::move(reply).Run(std::move(result));
      if (!contents || !contents->GetFocusedFrame())
        return std::move(reply).Run(Error("not_visible", "Text target closed"));
      return contents->GetFocusedFrame()->InsertVisualStateCallback(
          base::BindOnce(
              [](Reply done, bool presented) {
                std::move(done).Run(
                    presented ? Success()
                              : Error("not_visible", "Text target closed"));
              },
              std::move(reply)));
    }
    auto* view = BrowserView::GetBrowserViewForBrowser(window);
    if (view->GetLocationBarView()->IsFocusWithin()) {
      auto* editor = view->GetWidget()->GetInputMethod()->GetTextInputClient();
      if (!editor)
        return std::move(reply).Run(
            Error("not_visible", "No focused text input"));
      if (args.FindBool("composition").value_or(false)) {
        // Uncommitted text, as an input method shows it.
        ui::CompositionText composition;
        composition.text = base::UTF8ToUTF16(*args.FindString("text"));
        composition.selection = gfx::Range(composition.text.size());
        editor->SetCompositionText(composition);
        return std::move(reply).Run(Success());
      }
      editor->InsertText(
          base::UTF8ToUTF16(*args.FindString("text")),
          ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
      return std::move(reply).Run(Success());
    }
    if (args.FindBool("composition").value_or(false))
      return std::move(reply).Run(
          Error("invalid_args", "Composition needs the address bar"));
    auto* web = FocusedWebView(view);
    if (web ? !web->web_contents() ||
                  !web->web_contents()->IsFocusedElementEditable()
            : view->GetWidget()->GetInputMethod()->GetTextInputType() ==
                  ui::TEXT_INPUT_TYPE_NONE) {
      return std::move(reply).Run(
          Error("not_visible", "No focused text input"));
    }
    auto contents = web ? web->web_contents()->GetWeakPtr() : nullptr;
    auto result = SendText(window, *args.FindString("text"));
    if (!web || !result.FindBool("ok").value()) {
      return std::move(reply).Run(std::move(result));
    }
    if (!contents || !contents->GetFocusedFrame()) {
      return std::move(reply).Run(Error("not_visible", "Text target closed"));
    }
    // Wait for the renderer to process the IME commit before replying.
    return contents->GetFocusedFrame()->InsertVisualStateCallback(
        base::BindOnce(
            [](Reply done, bool presented) {
              std::move(done).Run(
                  presented ? Success()
                            : Error("not_visible", "Text target closed"));
            },
            std::move(reply)));
  }
  const auto* target = args.FindDict("target");
  if (target) {
    if (cmd == "page.eval" && target->FindString("popup")) {
      if (!Valid(*target, "popup:s")) {
        return std::move(reply).Run(Error("invalid_args", "Popup target"));
      }
      return EvaluatePopup(*target->FindString("popup"), *args.FindString("js"),
                           std::move(reply));
    }
    if (cmd == "page.eval" && target->FindString("surface")) {
      if (!Valid(*target, "surface:s window:i"))
        return std::move(reply).Run(Error("invalid_args", "Surface target"));
      auto* win = FindWindow(*target->FindInt("window"));
      if (!win)
        return std::move(reply).Run(Error("no_such_window", "Surface target"));
      const auto& surface = *target->FindString("surface");
      auto* view = BrowserView::GetBrowserViewForBrowser(win);
      views::WebView* web;
      if (surface == "sidebar")
        web = VisibleSidebar(view);
      else if (surface == "urlbar")
        web = FloatingUrlbar(view);
      else if (surface == "space-color")
        web = FloatingSpaceColorPicker(view);
      else if (surface == "library" || surface == "settings" ||
               surface == "page-surface")
        web = FindPanelBySurface(win, surface);
      else
        web = InputPanel(win, surface);
      if (!web || !web->web_contents())
        return std::move(reply).Run(Error("not_visible", "Surface hidden"));
      return web->web_contents()
          ->GetPrimaryMainFrame()
          ->ExecuteJavaScriptInIsolatedWorld(
              base::UTF8ToUTF16(*args.FindString("js")),
              base::BindOnce(
                  [](Reply done, Value result) {
                    std::move(done).Run(Success(std::move(result)));
                  },
                  std::move(reply)),
              ISOLATED_WORLD_ID_OPEN_AUTOMATION);
    }
    if (cmd == "input.click" && target->FindString("surface") &&
        *target->FindString("surface") == "sidebar" &&
        target->FindString("selector") && !target->FindString("tab")) {
      if (!Valid(*target, "surface:s selector:s")) {
        return std::move(reply).Run(Error("invalid_args", "Sidebar selector"));
      }
      return ClickSidebarSelector(window, args, std::move(reply));
    }
    if (cmd == "input.click" && target->FindString("surface") &&
        (*target->FindString("surface") == "library" ||
         *target->FindString("surface") == "settings" ||
         *target->FindString("surface") == "page-surface") &&
        target->FindString("selector") && !target->FindString("tab")) {
      if (!Valid(*target, "surface:s selector:s")) {
        return std::move(reply).Run(Error("invalid_args", "Panel selector"));
      }
      return ClickPanelSelector(window, *target->FindString("surface"), args,
                                std::move(reply));
    }
    if (!Valid(*target,
               cmd == "page.eval" ? "tab:s" : "surface:s tab:s? selector:s?")) {
      return std::move(reply).Run(Error("invalid_args", "Invalid target"));
    }
  }
  // Without a tab a click is in the selected one, which can be the blank of an
  // empty Space.
  const auto* named = (target ? *target : args).FindString("tab");
  const std::string id = named ? *named : std::string();
  auto* tab =
      named ? FindTab(window, id) : window->GetTabStripModel()->GetActiveTab();
  if (!tab) {
    return std::move(reply).Run(
        Error("no_such_tab", cmd, Dict().Set("tab", id)));
  }
  if (cmd == "input.click") {
    return Click(window, tab, args, std::move(reply));
  }
  if (cmd == "ui.rename_tab") {
    auto* sidebar =
        VisibleSidebar(BrowserView::GetBrowserViewForBrowser(window));
    auto* ui =
        sidebar ? SidebarUI::ForContents(sidebar->GetWebContents()) : nullptr;
    if (!ui)
      return std::move(reply).Run(
          Error("rejected", "Sidebar unavailable",
                Dict().Set("reason", "sidebar-unavailable")));
    return ui->EditTab(
        id, *args.FindString("text"), args.FindBool("commit").value_or(true),
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            base::BindOnce(
                [](std::string tab_id, Reply done, bool accepted) {
                  if (!accepted)
                    return std::move(done).Run(
                        Error("rejected", "Rename rejected",
                              Dict().Set("reason", "rename-rejected")));
                  auto* current = FindTab(nullptr, tab_id);
                  if (!current)
                    return std::move(done).Run(Error("no_such_tab", tab_id));
                  const auto& data = OpenTabData::From(current);
                  std::move(done).Run(Success(Value(
                      Dict()
                          .Set("title", data.Title(current))
                          .Set("static_label", !data.custom_title().empty()))));
                },
                id, std::move(reply)),
            false));
  }
  if (cmd == "integrations.show_panel")
    return std::move(reply).Run(
        Success(Value(CalendarPanel(window, "show", tab))));
  if (cmd == "integrations.set_pill") {
    if (!CalendarAnchor(tab) ||
        OpenTabData::From(tab).kind() != TabKind::kEssential ||
        !OpenTabData::From(tab).Visible(
            WindowSpaces::From(tab->GetBrowserWindowInterface())))
      return std::move(reply).Run(
          Error("rejected", "Not an integration tab",
                Dict().Set("reason", "not-integration-tab")));
    SetCalendarPill(tab, *args.FindBool("enabled"));
    return std::move(reply).Run(
        Success(Value(Dict().Set("pill_enabled", CalendarPill(tab)))));
  }
  if (cmd == "window_drag.drag_content") {
    if (window->GetTabStripModel()->GetActiveTab() != tab)
      return std::move(reply).Run(Error("rejected", "Tab must be selected",
                                        Dict().Set("reason", "inactive-tab")));
    gfx::PointF start(*args.FindInt("x"), *args.FindInt("y"));
    gfx::PointF end(start.x() + *args.FindInt("dx"),
                    start.y() + *args.FindInt("dy"));
    auto* drag = GetWindowDrag(BrowserView::GetBrowserViewForBrowser(window));
    if (!drag)
      return std::move(reply).Run(Error("rejected", "No content drag host",
                                        Dict().Set("reason", "no-drag-host")));
    return drag->Simulate(start, end,
                          base::BindOnce(
                              [](Reply done, bool started) {
                                std::move(done).Run(Success(Value(
                                    Dict().Set("drag_started", started))));
                              },
                              std::move(reply)));
  }
  if (cmd == "share.overlay_state" || cmd == "share.overlay_accept") {
    auto* page = tab->IsActivated()
                     ? GetPageSurface(BrowserView::GetBrowserViewForBrowser(
                           tab->GetBrowserWindowInterface()))
                     : nullptr;
    bool visible = page && page->HasPreview();
    if (cmd == "share.overlay_accept") {
      if (!visible || !page->ConfirmShare())
        return std::move(reply).Run(
            Error("rejected", "No share preview",
                  Dict().Set("reason", "no-share-preview")));
      return std::move(reply).Run(Success(Value(Dict().Set("imported", true))));
    }
    return std::move(reply).Run(Success(Value(
        Dict()
            .Set("visible", visible)
            .Set("type", visible ? page->model().share_type : "")
            .Set("title", visible ? page->model().title : "")
            .Set("item_count",
                 visible ? static_cast<int>(page->model().rows.size()) : 0))));
  }
  if (cmd == "protected_media.state") {
    const auto site = protected_media::ReadSite(tab->GetContents());
    return std::move(reply).Run(Success(Value(
        Dict()
            .Set("module", protected_media::ReadModule())
            .Set("site", !site ? "none" : *site ? "allow" : "block")
            .Set("prompt", protected_media::ReadPrompt(tab->GetContents())))));
  }
  if (cmd == "protected_media.respond") {
    if (!protected_media::RespondToPrompt(tab->GetContents(),
                                          *args.FindString("button")))
      return std::move(reply).Run(
          Error("no_such_element", "No such button in the prompt", Dict()));
    return std::move(reply).Run(Success(
        Value(protected_media::ReadPrompt(tab->GetContents()))));
  }
  if (cmd == "translate.state") {
    return std::move(reply).Run(Success(Value(TranslateStateDict(tab))));
  }
  if (cmd == "translate.action") {
    auto* contents = tab->GetContents();
    auto* controller =
        contents ? translate::TranslateController::FromWebContents(contents)
                 : nullptr;
    if (!controller) {
      return std::move(reply).Run(
          Error("rejected", "Translate unavailable",
                Dict().Set("reason", "translate-unavailable")));
    }
    const auto& action = *args.FindString("action");
    if (action == "show_bar") {
      controller->ShowBar();
    } else if (action == "translate") {
      controller->Translate();
    } else if (action == "confirm_download") {
      controller->ConfirmDownload();
    } else if (action == "cancel_download") {
      controller->CancelDownload();
    } else if (action == "show_original") {
      controller->ShowOriginal();
    } else if (action == "retry") {
      controller->Retry();
    } else if (action == "dismiss") {
      controller->Dismiss();
    } else if (action == "select_languages") {
      const auto* source_lang = args.FindString("source");
      const auto* target_lang = args.FindString("target");
      if (!source_lang || !target_lang) {
        return std::move(reply).Run(
            Error("invalid_args", "Expected source and target"));
      }
      controller->SelectLanguages(*source_lang, *target_lang);
    } else if (action == "set_always_lang") {
      auto enabled = args.FindBool("enabled");
      if (!enabled) {
        return std::move(reply).Run(Error("invalid_args", "Expected enabled"));
      }
      controller->SetAlwaysTranslateLanguage(*enabled);
    } else if (action == "set_never_lang") {
      auto enabled = args.FindBool("enabled");
      if (!enabled) {
        return std::move(reply).Run(Error("invalid_args", "Expected enabled"));
      }
      controller->SetNeverTranslateLanguage(*enabled);
    } else if (action == "set_never_site") {
      auto enabled = args.FindBool("enabled");
      if (!enabled) {
        return std::move(reply).Run(Error("invalid_args", "Expected enabled"));
      }
      controller->SetNeverTranslateSite(*enabled);
    } else {
      return std::move(reply).Run(
          Error("invalid_args", "Unknown translate action"));
    }
    return std::move(reply).Run(Success(Value(TranslateStateDict(tab))));
  }
  if (cmd == "site_control.set_permission") {
    const auto& perm = *args.FindString("permission");
    const auto& state = *args.FindString("state");
    const std::string err =
        site_control::SiteControlController::SetPermission(tab, perm, state);
    if (!err.empty()) {
      return std::move(reply).Run(
          Error(err, perm,
                err == "rejected" ? Dict().Set("reason", "ineligible-origin")
                                  : Dict()));
    }
    return std::move(reply).Run(
        Success(Value(Dict().Set("permission", perm).Set("state", state))));
  }
  if (cmd == "media.action") {
    auto* ctrl = media_controls::MediaControlsController::From(window);
    if (!ctrl) {
      return std::move(reply).Run(
          Error("rejected", "Media unavailable",
                Dict().Set("reason", "media-unavailable")));
    }
    const auto& action = *args.FindString("action");
    const std::string err = ctrl->RunAction(tab, action);
    if (!err.empty()) {
      return std::move(reply).Run(Error(err, action));
    }
    return std::move(reply).Run(Success(Value(Dict().Set("ok", true))));
  }
  if (cmd == "session.status") {
    auto* service = SessionServiceFactory::GetForProfileIfExisting(
        tab->GetBrowserWindowInterface()->GetProfile());
    if (!service) {
      return std::move(reply).Run(
          Error("rejected", "No session service",
                Dict().Set("reason", "private-window")));
    }
    // Wait for pending preference writes before acknowledging a save.
    auto* profile = tab->GetBrowserWindowInterface()->GetProfile();
    reply = base::BindOnce(
        [](base::WeakPtr<Profile> profile, Reply done, Dict response) {
          if (!profile) {
            return std::move(done).Run(Error("internal", "Profile closed"));
          }
          profile->GetPrefs()->CommitPendingWrite(
              base::BindOnce(std::move(done), std::move(response)));
        },
        profile->GetWeakPtr(), std::move(reply));
    return service->command_storage_manager()->GetCurrentSessionCommands(
        base::BindOnce(&SavedHistory,
                       sessions::SessionTabHelper::IdForTab(tab->GetContents()),
                       std::move(reply)));
  }
  if (cmd.starts_with("page.")) {
    return RunScript(tab, cmd, args, std::move(reply));
  }
  std::move(reply).Run(TabCommand(cmd, tab, args));
}

}  // namespace open_desktop::automation
