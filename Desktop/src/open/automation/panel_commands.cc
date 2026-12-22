#include "open/automation/commands.h"

#include <algorithm>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/download/bubble/download_bubble_contents_view.h"
#include "chrome/browser/ui/views/download/bubble/download_toolbar_ui_controller.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/upgrade_detector/build_state.h"
#include "chrome/browser/upgrade_detector/upgrade_detector_impl.h"
#include "chrome/common/pref_names.h"
#include "components/language/core/browser/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/spellcheck/browser/pref_names.h"
#include "open/little_window.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "open/overlays.h"
#include "open/panels.h"
#include "open/site_control.h"
#include "open/tab_data.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"

namespace open_desktop::automation {
namespace {
using Dict = base::DictValue;
using List = base::ListValue;
using Value = base::Value;
using Window = BrowserWindowInterface;

std::string OptionalString(const Dict& args, const char* key) {
  auto* value = args.FindString(key);
  return value ? *value : "";
}

Dict Rejected(std::string_view reason) {
  return Error("rejected", reason, Dict().Set("reason", reason));
}

void ReplyAfterRender(Panel* panel, Dict result, Reply reply) {
  if (!panel) {
    result.Set("rendered", false);
    return std::move(reply).Run(Success(Value(std::move(result))));
  }
  panel->GetWidget()->LayoutRootViewIfNecessary();
  if (!panel->IsDrawn())
    return std::move(reply).Run(Error("internal", "Panel is hidden"));
  panel->ReadRendered(base::BindOnce(
      [](Dict state, Reply done, bool rendered, const std::string& anchor) {
        if (!rendered)
          return std::move(done).Run(
              Error("internal", "Panel WebUI did not render its control"));
        state.Set("rendered", true);
        if (!anchor.empty())
          state.Set("anchor_position", anchor);
        std::move(done).Run(Success(Value(std::move(state))));
      },
      std::move(result), std::move(reply)));
}

Dict DialogState(Panel* dialog, Profile* profile) {
  Dict result;
  result.Set("open", dialog != nullptr);
  result.Set("window_count", dialog ? 1 : 0);
  if (!dialog)
    return result;
  auto bounds = dialog->GetWidget()->GetWindowBoundsInScreen();
  result.Set("width", bounds.width());
  result.Set("height", bounds.height());
#if BUILDFLAG(IS_MAC)
  result.Set("native", MacDialogGeometry(dialog->GetWidget()));
#endif
  auto model = dialog->Model();
  if (dialog->kind() == "about") {
    result.Set("app_name", model->title);
    result.Set("version", AppVersion());
    result.Set("engine_version", EngineVersion());
    result.Set("copied_hint_visible", model->copied);
  } else {
    const bool filtering = !model->query.empty();
    result.Set("pane", model->section);
    result.Set("filtering", filtering);
    result.Set("visible_rows", static_cast<int>(model->items.size()));
    result.Set(
        "shortcuts_in_filter",
        filtering && std::ranges::any_of(model->items, [](const auto& item) {
          return item->detail != "link" && item->detail != "toggle";
        }));
    result.Set("sidebar_expanded",
               profile->GetPrefs()->GetBoolean("open.view.sidebar_expanded"));
    result.Set("use_single_toolbar",
               profile->GetPrefs()->GetBoolean("open.view.use_single_toolbar"));
    result.Set("recommended_perf",
               profile->GetPrefs()->GetBoolean("open.recommended_perf"));
    result.Set(
        "hw_accel_visible",
        std::ranges::contains(model->items, "hardware", &mojom::PanelItem::id));
    auto* prefs = profile->GetPrefs();
    result.Set("restore_on_startup",
               prefs->GetInteger(prefs::kRestoreOnStartup));
    result.Set(
        "restore_session",
        SessionStartupPref::GetStartupPref(profile).ShouldRestoreLastSession());
    result.Set("continue_where_left_off",
               prefs->GetBoolean("open.spaces.continue_where_left_off"));
    result.Set("download_dir",
               prefs->GetFilePath(prefs::kDownloadDefaultDirectory)
                   .AsUTF8Unsafe());
    result.Set("download_prompt", prefs->GetBoolean(prefs::kPromptForDownload));
    result.Set("accept_languages",
               prefs->GetString(language::prefs::kAcceptLanguages));
    result.Set("selected_languages",
               prefs->GetString(language::prefs::kSelectedLanguages));
    result.Set("spellcheck_enabled",
               prefs->GetBoolean(spellcheck::prefs::kSpellCheckEnable));
    result.Set(
        "spellcheck_dictionaries",
        prefs->GetList(spellcheck::prefs::kSpellCheckDictionaries).Clone());
    result.Set("search_suggest_enabled",
               prefs->GetBoolean(prefs::kSearchSuggestEnabled));
    result.Set("site_search_enabled",
               prefs->GetBoolean("open.urlbar.site_search"));
  }
  return result;
}

void DialogCommand(std::string_view cmd,
                   Profile* profile,
                   const Dict& args,
                   Reply reply) {
  const std::string kind(cmd.substr(0, cmd.find('.')));
  auto* dialog = FindDialog(profile, kind);
  if (cmd == "about.stage_update") {
    if (dialog)
      return std::move(reply).Run(Rejected("dialog-open"));
    // Supply the installed-version event normally sent by the background
    // poller. Opening About still runs the platform VersionUpdater.
    BuildState installed;
    installed.SetUpdate(BuildState::UpdateType::kNormalUpdate,
                        base::Version("999.0.0.0"), std::nullopt);
    UpgradeDetectorImpl::GetInstance()->OnUpdate(&installed);
    return std::move(reply).Run(Success());
  }
  if (cmd.ends_with(".open")) {
    auto* browser = RegularWindow(profile);
    auto* panels = browser ? GetPanels(browser) : nullptr;
    if (!panels)
      return std::move(reply).Run(Rejected("no-browser"));
    dialog = panels->Show(kind);
    if (const auto* pane = args.FindString("pane")) {
      if (!dialog->HasSection(*pane))
        return std::move(reply).Run(
            Error("invalid_args", "Unknown settings pane"));
      dialog->SelectSection(*pane);
    }
  } else if (!cmd.ends_with(".state")) {
    if (!dialog)
      return std::move(reply).Run(Rejected("dialog-closed"));
    if (cmd.ends_with(".close")) {
#if BUILDFLAG(IS_MAC)
      if (args.FindBool("native_button").value_or(false)) {
        ClickMacCloseButton(dialog->GetWidget());
        return std::move(reply).Run(Success());
      }
#endif
      if (kind == "about")
        dialog->GetFocusManager()->ProcessAccelerator(
            ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
      else
        dialog->Dismiss();
      dialog = FindDialog(profile, kind);
    } else if (cmd == "about.copy_info") {
      dialog->Activate("copy");
      return dialog->ReadRendered(base::BindOnce(
          [](Reply done, bool hint, bool rendered, const std::string&) {
            if (!rendered)
              return std::move(done).Run(
                  Error("internal", "About did not render the copy status"));
            ui::Clipboard::GetForCurrentThread()->ReadText(
                ui::ClipboardBuffer::kCopyPaste, std::nullopt,
                base::BindOnce(
                    [](Reply reply, bool copied, std::u16string text) {
                      std::move(reply).Run(Success(
                          Value(Dict()
                                    .Set("clipboard_text", text)
                                    .Set("copied_hint_visible", copied))));
                    },
                    std::move(done), hint));
          },
          std::move(reply), dialog->copied()));
    } else if (cmd == "settings.filter") {
      dialog->Filter(*args.FindString("query"));
    } else if (cmd == "settings.select_layout") {
      if (!dialog->SetLayout(*args.FindString("layout")))
        return std::move(reply).Run(Error("invalid_args", "Unknown layout"));
    } else if (cmd == "settings.set_recommended_perf") {
      dialog->SetRecommended(*args.FindBool("enabled"));
    }
  }
  ReplyAfterRender(dialog, DialogState(dialog, profile), std::move(reply));
}

void LibraryCommand(std::string_view cmd,
                    Window* window,
                    const Dict& args,
                    Reply reply) {
  auto* panels = GetPanels(window);
  auto* library = panels->Find("library");
  auto* prefs = window->GetProfile()->GetPrefs();
  if (cmd == "library.toggle") {
    if (const auto* tab = args.FindString("tab");
        tab && !IsLibrarySection(window->GetProfile(), *tab))
      return std::move(reply).Run(Error("invalid_args", "Unknown Library tab"));
    auto* delegate =
        SidebarOverlayDelegate::Get(window->GetUnownedUserDataHost());
    delegate->DismissUrlbar();
    panels->ToggleLibrary(OptionalString(args, "tab"));
    library = panels->Find("library");
  } else if (cmd != "library.state") {
    if (!library)
      return std::move(reply).Run(Rejected("library-closed"));
    if (cmd == "library.customize") {
      library->Customize(*args.FindBool("enabled"));
    } else if (cmd == "library.set_tab_hidden") {
      const auto& tab = *args.FindString("tab");
      if (!library->HasSection(tab))
        return std::move(reply).Run(
            Error("invalid_args", "Unknown Library tab"));
      if (!library->customizing())
        return std::move(reply).Run(Rejected("not-customizing"));
      if (!library->ChangeHidden(tab, *args.FindBool("hidden")))
        return std::move(reply).Run(Rejected("last-visible-tab"));
    } else if (cmd == "library.history_items") {
      return library->History(
          args.FindBool("closed_tabs").value_or(false),
          base::BindOnce(
              [](Reply done, PanelItems items) {
                List rows;
                for (const auto& row : items)
                  rows.Append(
                      Dict().Set("title", row->label).Set("url", row->id));
                std::move(done).Run(Success(Value(std::move(rows))));
              },
              std::move(reply)));
    } else if (cmd == "library.history_restore") {
      auto tab = library->Restore(*args.FindString("url"));
      if (tab.empty())
        return std::move(reply).Run(Rejected("missing-closed-tab"));
      return std::move(reply).Run(Success(Value(Dict().Set("tab", tab))));
    }
  }
  List sections;
  if (library) {
    auto model = library->Model();
    for (const auto& section : model->navigation)
      sections.Append(section->id);
  }
  auto* restore = TabRestoreServiceFactory::GetForProfile(window->GetProfile());
  const int windows =
      restore ? std::ranges::count_if(restore->entries(),
                                      [](const auto& entry) {
                                        return entry->type ==
                                               sessions::tab_restore::WINDOW;
                                      })
              : 0;
  ReplyAfterRender(library,
                   Dict()
                       .Set("closed_window_count", windows)
                       .Set("open", library != nullptr)
                       .Set("active_tab",
                            library ? library->section()
                                    : prefs->GetString("open.library.last_tab"))
                       .Set("sections", std::move(sections))
                       .Set("hidden_tabs",
                            prefs->GetList("open.library.hidden_tabs").Clone())
                       .Set("customizing", library && library->customizing())
                       .Set("sidebar_toggle_disabled",
                            !chrome::IsCommandEnabled(
                                window, IDC_TOGGLE_VERTICAL_TABS_COLLAPSE)),
                   std::move(reply));
}
}  // namespace

void PanelCommand(std::string_view cmd,
                  Window* window,
                  const Dict& args,
                  Reply reply) {
  auto* profile =
      window ? window->GetProfile() : ProfileManager::GetLastUsedProfile();
  if (cmd.starts_with("settings.") || cmd.starts_with("about."))
    return DialogCommand(cmd, profile, args, std::move(reply));
  if (cmd == "little_window.open") {
    GURL url(OptionalString(args, "url"));
    auto container = OptionalString(args, "container");
    if ((args.contains("url") && !url.is_valid()) ||
        (!container.empty() && !HasContainer(profile, container)))
      return std::move(reply).Run(
          Error("invalid_args", "Invalid URL or container"));
    auto* child = OpenLittleWindow(profile, url, container);
    if (!child)
      return std::move(reply).Run(Rejected("window"));
    const bool little = WindowSpaces::From(child).little();
    auto result = Dict()
                      .Set("window", child->GetSessionID().id())
                      .Set("is_little", little);
    if (!url.is_empty() && little)
      return ReplyAfterRender(GetPanels(child)->Find("little"),
                              std::move(result), std::move(reply));
    return std::move(reply).Run(Success(Value(std::move(result))));
  }
  auto* panels = GetPanels(window);
  if (!panels)
    return std::move(reply).Run(Rejected("unsupported-window"));
  if (cmd == "downloads.allow_automatic") {
    const GURL origin(*args.FindString("url"));
    if (!origin.is_valid())
      return std::move(reply).Run(Error("invalid_args", "Invalid URL"));
    HostContentSettingsMapFactory::GetForProfile(profile)
        ->SetContentSettingDefaultScope(
            origin, GURL(), ContentSettingsType::AUTOMATIC_DOWNLOADS,
            CONTENT_SETTING_ALLOW);
    return std::move(reply).Run(Success(Value(Dict().Set("allowed", true))));
  }
  if (cmd == "downloads.bubble_state") {
    auto* controller = DownloadToolbarUIController::From(window);
    const bool open = controller && controller->IsShowingDetails();
    auto* contents = open ? controller->bubble_contents_for_testing() : nullptr;
    List guids;
    std::string security_guid;
    bool security_page = false;
    if (contents) {
      security_page =
          contents->VisiblePage() == DownloadBubbleContentsView::Page::kSecurity;
      if (const auto& id = contents->info().security_view_info().content_id();
          id.has_value()) {
        security_guid = id->id;
      }
      for (const auto& row : contents->info().row_list_view_info().rows()) {
        if (auto* model = row.model()) {
          if (auto* item = model->GetDownloadItem()) {
            guids.Append(item->GetGuid());
          } else {
            guids.Append(model->GetContentId().id);
          }
        }
      }
    }
    return std::move(reply).Run(Success(Value(
        Dict()
            .Set("open", open)
            .Set("security_page", security_page)
            .Set("security_guid", std::move(security_guid))
            .Set("guids", std::move(guids)))));
  }
  if (cmd.starts_with("library."))
    return LibraryCommand(cmd, window, args, std::move(reply));
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* prefs = profile->GetPrefs();
  Dict result;
  if (cmd == "little_window.state") {
    auto& spaces = WindowSpaces::From(window);
    auto bounds = view->GetWidget()->GetWindowBoundsInScreen();
    result.Set("is_little", spaces.little());
    result.Set("window_title", view->GetWindowTitle());
    result.Set("urlbar_only", spaces.urlbar_only());
    result.Set("sidebar_visible",
               view->vertical_tab_strip_region_view_for_testing()->IsDrawn());
    result.Set("width", bounds.width());
    result.Set("height", bounds.height());
    auto* little = panels->Find("little");
    result.Set("open_in_space_visible", little && little->IsDrawn());
    if (spaces.urlbar_only()) {
      result.Set("rendered", view->GetLocationBarView()->IsDrawn());
    } else {
      if (spaces.little() && !little)
        return std::move(reply).Run(
            Error("internal", "Missing Little Open bar"));
      return ReplyAfterRender(little, std::move(result), std::move(reply));
    }
  } else if (cmd == "little_window.open_in_space") {
    auto adopted = AdoptLittleTabs(window, OptionalString(args, "space"));
    if (adopted.tabs.empty())
      return std::move(reply).Run(Rejected("cannot-adopt"));
    List tabs;
    for (const auto& id : adopted.tabs)
      tabs.Append(id);
    result.Set("window", adopted.window);
    result.Set("space", adopted.space);
    result.Set("tabs", std::move(tabs));
  } else if (cmd.starts_with("welcome.")) {
    auto* welcome = panels->Find("welcome");
    if (cmd == "welcome.advance") {
      if (!welcome)
        return std::move(reply).Run(Rejected("welcome-closed"));
      std::vector<uint32_t> selected;
      if (auto* values = args.Find("select_essentials");
          values && !values->is_none()) {
        if (!values->is_list())
          return std::move(reply).Run(Error("invalid_args", "Expected list"));
        for (const auto& index : values->GetList()) {
          if (!index.is_int() || index.GetInt() < 0 || index.GetInt() >= 9)
            return std::move(reply).Run(
                Error("invalid_args", "Invalid starter"));
          selected.push_back(index.GetInt());
        }
      }
      welcome->Advance(selected);
      welcome = panels->Find("welcome");
    } else if (cmd == "welcome.import") {
      panels->ShowImport();
      welcome = panels->Find("welcome");
    } else if (cmd == "welcome.activate" || cmd == "welcome.back") {
      if (!welcome)
        return std::move(reply).Run(Rejected("welcome-closed"));
      if (cmd == "welcome.back")
        welcome->Back();
      else
        welcome->Activate(*args.FindString("id"));
      welcome = panels->Find("welcome");
    }
    view->GetWidget()->LayoutRootViewIfNecessary();
    auto model = welcome ? welcome->Model() : nullptr;
    const bool splash = welcome && welcome->section() == "splash";
    result.Set("active", welcome != nullptr);
    result.Set("stage", welcome ? (splash ? "splash" : "pages") : "done");
    result.Set("page_id",
               welcome && !splash ? Value(welcome->section()) : Value());
    result.Set("back_enabled", model && model->back_enabled);
    result.Set("seen_pref", prefs->GetBoolean("open.welcome.seen"));
    if (const auto* provider = TemplateURLServiceFactory::GetForProfile(profile)
                                   ->GetDefaultSearchProvider())
      result.Set("search_provider", provider->sync_guid());
    result.Set(
        "ads_blocked",
        HostContentSettingsMapFactory::GetForProfile(profile)
                ->GetDefaultContentSetting(ContentSettingsType::ADS, nullptr) ==
            CONTENT_SETTING_BLOCK);
    auto color = ThemeServiceFactory::GetForProfile(profile)->GetUserColor();
    if (color)
      result.Set("user_color", static_cast<int>(*color & 0xffffff));
    auto& spaces = WindowSpaces::From(window);
    result.Set("space_theme", spaces.Find(spaces.active())->theme_json);
    result.Set(
        "chrome_hidden",
        !view->top_container()->IsDrawn() &&
            !view->vertical_tab_strip_region_view_for_testing()->IsDrawn());
    result.Set("title_text", model ? model->title : "");
    result.Set("busy", model && model->busy);
    result.Set("message", model ? model->message : "");
    result.Set("payload", model ? model->payload : "");
    List items;
    if (model) {
      for (const auto& item : model->items) {
        items.Append(Dict()
                         .Set("id", item->id)
                         .Set("label", item->label)
                         .Set("detail", item->detail)
                         .Set("selected", item->selected));
      }
    }
    result.Set("items", std::move(items));
    return ReplyAfterRender(welcome, std::move(result), std::move(reply));
  } else {
    auto* site = site_control::SiteControlController::From(window);
    if (!site)
      return std::move(reply).Run(Rejected("Site Control unavailable"));
    if (cmd == "popover.open") {
      const auto& kind = *args.FindString("kind");
      if (kind != "site-control" && kind != "app-menu")
        return std::move(reply).Run(Error("invalid_args", "Unknown popover"));
      if (kind == "site-control") {
        if (!site->Open())
          return std::move(reply).Run(Rejected("Site Control unavailable"));
      } else {
        panels->Show(kind);
      }
    }
    bool open = site->IsOpen() || panels->Find("app-menu");
    result.Set("open", open);
    result.Set("sidebar_pinned",
               open && IsCompact(view) && VisibleSidebar(view));
    result.Set("anchor_position", Value());
    if (site->IsOpen()) {
      return site->ReadAnchor(base::BindOnce(
          [](Dict state, Reply done, std::string anchor) {
            if (anchor.empty())
              return std::move(done).Run(
                  Error("internal", "Site Control did not render"));
            state.Set("rendered", true);
            state.Set("anchor_position", anchor);
            std::move(done).Run(Success(Value(std::move(state))));
          },
          std::move(result), std::move(reply)));
    }
    return ReplyAfterRender(open ? panels->overlay() : nullptr,
                            std::move(result), std::move(reply));
  }
  std::move(reply).Run(Success(Value(std::move(result))));
}
}  // namespace open_desktop::automation
