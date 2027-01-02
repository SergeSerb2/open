// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Library and Settings backend adapted from Zen Browser (commit a9b6d24f):
//   src/zen/library/ZenLibrary.mjs
//   src/zen/library/sections/ZenLibraryHistorySection.mjs
//   src/zen/library/sections/ZenLibraryDownloadsSection.mjs
//   src/zen/library/sections/ZenLibraryMediaSection.mjs
//   src/zen/library/sections/ZenLibraryBoostsSection.mjs
//   src/zen/library/sections/ZenLibrarySpacesSection.mjs
//   src/zen/library/sections/ZenLibrarySpaceRoutingSection.mjs
//   src/zen/settings/ZenSettingsWindow.mjs
//   src/zen/settings/sections/ZenSettings*.mjs

#include "open/panels.h"
#include "open/site_control.h"
#include "base/json/json_writer.h"
#include "base/numerics/safe_conversions.h"
#include "base/base64.h"
#include "base/strings/escape.h"
#include "components/url_formatter/elide_url.h"
#include "components/url_formatter/url_formatter.h"
#include "base/strings/stringprintf.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/download/download_commands.h"
#include "chrome/browser/download/download_item_model.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "open/little_downloads.h"
#include "open/sidebar_import.h"
#include "open/sidebar_ui.h"
#include "ui/views/controls/webview/webview.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <utility>

#include "base/auto_reset.h"
#include "base/barrier_callback.h"
#include "base/command_line.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/numerics/safe_conversions.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/system/sys_info.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "base/version_info/version_info.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_live_tab_context.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/pref_names.h"
#include "components/browsing_data/content/browsing_data_helper.h"
#include "components/download/public/common/download_url_parameters.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/language/core/browser/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/spellcheck/browser/pref_names.h"
#include "components/spellcheck/common/spellcheck_common.h"
#include "components/spellcheck/common/spellcheck_features.h"
#include "components/tabs/public/tab_interface.h"
#include "components/translate/core/browser/translate_prefs.h"
#if BUILDFLAG(IS_WIN)
#include "chrome/browser/spellchecker/spellcheck_factory.h"
#include "chrome/browser/spellchecker/spellcheck_service.h"
#endif
#include "components/universal_optout/prefs.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/download_request_utils.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "open/archive.h"
#include "open/adblock/service.h"
#include "open/agents/agents.h"
#include "open/boosts.h"
#include "open/chromium_revision.h"
#include "open/content_card.h"
#include "open/basics.h"
#include "open/little_window.h"
#include "open/media_controls.h"
#include "open/menu_bar.h"
#include "open/news.h"
#include "open/overlays.h"
#include "open/pages.h"
#include "open/peek.h"
#include "open/protected_media.h"
#include "open/shortcuts.h"
#include "open/space_colors.h"
#include "open/space_routing.h"
#include "open/sidebar_store.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "open/updates.h"
#include "open/urlbar.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/display/screen.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"

namespace open_desktop {
namespace {
using Item = mojom::PanelItem;
using Window = BrowserWindowInterface;
using Dict = base::DictValue;
using List = base::ListValue;

constexpr char kHidden[] = "open.library.hidden_tabs";
constexpr char kLast[] = "open.library.last_tab";
constexpr char kClosed[] = "open.library.history.closed_tabs";
constexpr char kMediaEnabled[] = "open.library.media.enabled";
constexpr char kMediaFolders[] = "open.library.media.folders";
constexpr char kRecommended[] = "open.recommended_perf";
constexpr char kSidebarExpanded[] = "open.view.sidebar_expanded";
constexpr char kSingleToolbar[] = "open.view.use_single_toolbar";
constexpr char kRight[] = "open.sidebar.on_right";
constexpr char kSeen[] = "open.welcome.seen";
constexpr char kSettingsWinX[] = "open.settings.window_x";
constexpr char kSettingsWinY[] = "open.settings.window_y";

struct Label {
  const char* id;
  const char* text;
};
constexpr Label kSections[] = {{"space-routing", "Space Routing"},
                               {"media", "Media"},
                               {"downloads", "Downloads"},
                               {"boosts", "Boosts"},
                               {"spaces", "Spaces"},
                               {"archive", "Archive"},
                               {"history", "History"}};
constexpr Label kPanes[] = {
    {"general", "General"},           {"appearance", "Appearance"},
    {"tabs", "Tabs"},                 {"containers", "Containers"},
    {"links", "Links"},               {"search", "Search"},
    {"integrations", "Integrations"}, {"language", "Language"},
    {"shortcuts", "Shortcuts"},       {"agents", "Agents"},
    {"advanced", "Advanced"}};
// A copy of what `layer` shows, without the part in `skipped`.
std::unique_ptr<ui::Layer> CopyLayers(ui::Layer* layer,
                                      const ui::Layer* skipped) {
  auto copy = layer->Mirror();
  for (ui::Layer* child : layer->children()) {
    // The new parent owns it (LayerTreeOwner).
    if (child != skipped)
      copy->Add(CopyLayers(child, skipped).release());
  }
  return copy;
}

constexpr auto kWelcome =
    std::to_array<Label>({{"splash", "Welcome to Open"},
                          {"import", "Make yourself at home"},
                          {"colors", "Choose a color for your Space"},
                          {"search", "Choose a search engine"},
                          {"block-ads", "Block ads and trackers?"},
                          {"essentials", "Keep your favorites close"},
                          {"default-browser", "Open links here"},
                          {"finish", "You’re ready to browse"}});
struct AboutLink {
  const char* id;
  const char* label;
  const char* url;
};
constexpr AboutLink kAboutLinks[] = {
    {"community", "Community", "https://github.com/SergeSerb2/open"},
    {"notes", "What’s new", kNewsUrl},
    {"donate", "Donate", "https://github.com/sponsors/SergeSerb2"},
    {"issue", "Report an issue",
     "https://github.com/SergeSerb2/open/issues/new"},
    {"license", "Licenses", "chrome://credits/"},
    {"rights", "Rights", "chrome://terms/"},
    {"privacy", "Privacy policy",
     "https://github.com/SergeSerb2/open/blob/main/docs/privacy.md"}};

constexpr auto kStarters =
    std::to_array<Label>({{"obsidian.md", "Obsidian"},
                          {"discord.com", "Discord"},
                          {"trello.com", "Trello"},
                          {"slack.com", "Slack"},
                          {"github.com", "GitHub"},
                          {"app.tuta.com", "Tuta"},
                          {"notion.com", "Notion"},
                          {"calendar.google.com", "Calendar"},
                          {"figma.com", "Figma"}});

struct Setting {
  const char* pane;
  const char* id;
  const char* label;
  const char* pref = nullptr;
};
constexpr Setting kSettings[] = {
    {"general", "restore-session", "Open previous windows and tabs"},
    {"general", "continue-where-left-off",
     "Select the last active tab in each Space",
     "open.spaces.continue_where_left_off"},
    {"general", "check-default-browser",
     "Always check if Open Desktop is your default browser",
     "open.check_default_browser"},
    {"general", "warn-on-quit", "Confirm before quitting with shortcut",
     "open.warn_on_quit_shortcut"},
    {"general", "news-after-update", "Open What’s new after an update",
     kNewsPref},
    {"general", "adblock", "Block ads and trackers", adblock::kEnabled},
    {"general", "library", "Enable Library", "open.library.enabled"},
    {"general", "downloads", "Download location"},
    {"general", "download-prompt", "Ask where to save each file",
     prefs::kPromptForDownload},
    {"general", "sync", "Device Sync"},
    {"general", "updates", "Updates"},
    {"appearance", "layout", "Browser layout"},
    {"appearance", "right", "Show sidebar on the right", kRight},
    {"appearance", "compact", "Compact Mode", "open.compact"},
    {"appearance", "newtab-vertical", "Show New Tab button in sidebar",
     "open.tabs.show_newtab_vertical"},
    {"appearance", "newtab-top", "Show New Tab button at top",
     "open.view.show_newtab_button_top"},
    {"appearance", "flash",
     "Show the sidebar after exiting fullscreen in Compact Mode",
     "open.compact.flash"},
    {"tabs", "replace", "Use the command bar for new tabs",
     "open.urlbar.replace_newtab"},
    {"tabs", "pinned", "Open other sites from pinned tabs in a new tab",
     "open.urlbar.open_pinned_in_new_tab"},
    {"tabs", "select-recent", "Switch to recently used tab on close",
     "open.tabs.select_recently_used_on_close"},
    {"tabs", "rename-tabs", "Allow renaming tabs", "open.tabs.rename_tabs"},
    {"tabs", "archive", "Archive unused tabs after"},
    {"tabs", "separate-essentials", "Container-specific Essentials",
     "open.spaces.separate_essentials"},
    {"tabs", "wrap-around", "Wrap around when switching Spaces",
     "open.spaces.wrap_around"},
    {"containers", "containers", "Manage Containers"},
    {"links", "little-external", "Open external links in Little Open"},
    {"links", "peek-other-sites", "Open links to other sites in Peek",
     kPeekOtherSites},
    {"links", "peek-shift", "Open links in Peek with Shift+click",
     kPeekShiftClick},
    {"links", "glance-trigger", "Open Peek with another click modifier"},
    {"links", "routing", "Space Routing"},
    {"links", "little", "New Little Open Window"},
    {"search", "default-search", "Default search engine"},
    {"search", "search-suggest", "Show search suggestions",
     prefs::kSearchSuggestEnabled},
    {"search", "site-search", "Search a site with Tab",
     "open.urlbar.site_search"},
    {"search", "search", "Manage search engines"},
    {"integrations", "integrations-calendar", "Show meetings from Google Calendar",
     "open.integrations.google_calendar.enabled"},
    {"integrations", "integrations-calendar-reminder", "Meeting reminder"},
    {"integrations", "integrations-github", "Show pull requests and issues from GitHub",
     "open.integrations.github.enabled"},
    {"language", "app-language", "Display language"},
    {"language", "languages", "Preferred languages"},
    {"language", "spellcheck", "Check for spelling errors",
     spellcheck::prefs::kSpellCheckEnable},
    {"agents", "agents", "Agents that can use Open"},
    {"advanced", "window-drag", "Drag window from top content area",
     "open.window_drag.enabled"},
    {"advanced", "loading-indicator", "Show top loading progress indicator",
     "open.view.enable_loading_indicator"},
    {"advanced", "gpc", "Send Global Privacy Control signal"},
    {"advanced", "protected-media", "Play protected media"},
    {"advanced", "auto-pip",
     "Open videos in Picture in Picture when you leave the tab",
     media_controls::kAutoPipEnabledPref},
    {"advanced", "recommended", "Use recommended performance settings",
     kRecommended},
    {"advanced", "hardware", "Use hardware acceleration when available",
     prefs::kHardwareAccelerationModeEnabled}};

constexpr Label kLinks[] = {{"containers", "settings/content/all"},
                            {"search", "settings/searchEngines"},
                            {"more", "settings/"},
                            {"privacy", "settings/privacy"},
                            {"passwords", "password-manager/"},
                            {"permissions", "settings/content"},
                            {"accessibility", "settings/accessibility"},
                            {"extensions-shortcuts", "extensions/shortcuts"},
                            {"credits", "credits/"}};

bool IsPrefLocked(const PrefService* pref_service, std::string_view path) {
  const auto* pref = pref_service ? pref_service->FindPreference(path) : nullptr;
  return pref && !pref->IsUserModifiable();
}

bool IsFileSelectionAllowed(const PrefService* profile_prefs) {
  if (profile_prefs &&
      profile_prefs->FindPreference(prefs::kAllowFileSelectionDialogs) &&
      !profile_prefs->GetBoolean(prefs::kAllowFileSelectionDialogs)) {
    return false;
  }
  return ChromeSelectFilePolicy::FileSelectDialogsAllowed();
}

base::flat_set<std::string> StringListPrefSet(const PrefService* pref_service,
                                              std::string_view path) {
  base::flat_set<std::string> out;
  if (!pref_service || !pref_service->FindPreference(path))
    return out;
  for (const auto& entry : pref_service->GetList(path)) {
    if (entry.is_string() && !entry.GetString().empty())
      out.insert(entry.GetString());
  }
  return out;
}

std::vector<std::string> ReadPreferredLanguageCodes(
    const PrefService* pref_service) {
  std::vector<std::string> out;
  if (!pref_service ||
      !pref_service->FindPreference(language::prefs::kAcceptLanguages)) {
    return out;
  }
  base::flat_set<std::string> seen;
  for (std::string& code : base::SplitString(
           pref_service->GetString(language::prefs::kAcceptLanguages), ",",
           base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (seen.insert(code).second)
      out.push_back(std::move(code));
  }
  return out;
}

std::vector<translate::TranslateLanguageInfo> GetSupportedLanguageInfoList(
    const std::string& active_locale) {
  std::vector<translate::TranslateLanguageInfo> infos;
  translate::TranslatePrefs::GetLanguageInfoList(
      active_locale, /*translate_allowed=*/false, &infos);
  return infos;
}

std::vector<std::string> ReadSupportedPreferredLanguageCodes(
    const PrefService* pref_service,
    const base::flat_set<std::string>& supported_codes) {
  std::vector<std::string> out;
  for (std::string& code : ReadPreferredLanguageCodes(pref_service)) {
    if (supported_codes.contains(code))
      out.push_back(std::move(code));
  }
  return out;
}

std::string CurrentLayout(PrefService* prefs) {
  if (!prefs->GetBoolean(kSidebarExpanded))
    return "collapsed";
  return prefs->GetBoolean(kSingleToolbar) ? "single" : "multiple";
}

std::string ResolveSiteScope(std::string_view host) {
  const std::string lower = base::ToLowerASCII(host);
  if (lower.empty())
    return {};
  const std::string reg =
      net::registry_controlled_domains::GetDomainAndRegistry(
          lower, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  return reg.empty() ? lower : reg;
}

class OneShotRemoverObserver : public content::BrowsingDataRemover::Observer {
 public:
  OneShotRemoverObserver(content::BrowsingDataRemover* remover,
                         base::OnceCallback<void(bool)> done)
      : remover_(remover), done_(std::move(done)) {
    remover_->AddObserver(this);
  }
  ~OneShotRemoverObserver() override {
    if (remover_)
      remover_->RemoveObserver(this);
  }
  void OnBrowsingDataRemoverDone(uint64_t failed_data_types) override {
    if (remover_) {
      remover_->RemoveObserver(this);
      remover_ = nullptr;
    }
    auto cb = std::move(done_);
    delete this;
    if (cb)
      std::move(cb).Run(failed_data_types == 0);
  }

 private:
  raw_ptr<content::BrowsingDataRemover> remover_;
  base::OnceCallback<void(bool)> done_;
};

class BoostEditCommitObserver : public content::WebContentsObserver {
 public:
  BoostEditCommitObserver(content::WebContents* contents,
                          base::WeakPtr<BrowserWindowInterface> browser,
                          std::string domain,
                          std::string boost_id)
      : content::WebContentsObserver(contents),
        browser_(std::move(browser)),
        domain_(std::move(domain)),
        boost_id_(std::move(boost_id)) {}

  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!handle->HasCommitted() || !handle->IsInPrimaryMainFrame() ||
        handle->IsSameDocument()) {
      return;
    }
    if (handle->IsErrorPage() ||
        boosts::NormalizeDomain(handle->GetURL().host()) != domain_) {
      delete this;
      return;
    }
    // Defer until after site_features.cc finishes DidFinishNavigation
    // (which closes any prior Site Control panel on commit).
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<BrowserWindowInterface> win,
               base::WeakPtr<content::WebContents> expected, GURL url,
               std::string id) {
              if (!win || !expected || expected->GetLastCommittedURL() != url ||
                  win->GetTabStripModel()->GetActiveWebContents() != expected.get()) {
                return;
              }
              if (auto* ctrl =
                      site_control::SiteControlController::From(win.get())) {
                ctrl->OpenBoostEditor(id);
              }
            },
            browser_, web_contents()->GetWeakPtr(), handle->GetURL(),
            std::move(boost_id_)));
    delete this;
  }

  void WebContentsDestroyed() override { delete this; }

 private:
  base::WeakPtr<BrowserWindowInterface> browser_;
  std::string domain_;
  std::string boost_id_;
};

std::string ShortcutCategory(std::string_view action) {
  if (action.starts_with("space-"))
    return "Spaces";
  if (action.starts_with("split-") || action == "new-empty-split-view" ||
      action.starts_with("glance-"))
    return "Split View & Peek";
  if (action.starts_with("compact-") || action == "toggle-sidebar" ||
      action == "library-toggle")
    return "Window & Sidebar";
  if (action == "back" || action == "forward" || action == "key_reload" ||
      action == "key_reload2" || action == "key_reload_skip_cache" ||
      action == "key_stop" || action.starts_with("focusURLBar") ||
      action.starts_with("copy-url"))
    return "Navigation";
  if (action == "close-tab" || action == "close-window" || action == "new-tab" ||
      action == "toggle-pin-tab" || action == "pinned-tab-reset-shortcut" ||
      action == "duplicate-tab" || action == "rename-tab" ||
      action == "close-all-unpinned-tabs" ||
      action == "next-tab" || action == "previous-tab" ||
      action == "new-unsynced-window" || action == "new-little-window" ||
      action == "key_newNavigator" || action == "key_privatebrowsing" ||
      action == "key_restoreLastClosedTabOrWindowOrSession" ||
      action == "key_undoCloseWindow")
    return "Tabs & Windows";
  return "Page & Tools";
}

std::string FileGroupForName(const std::string& filename) {
  auto dot = filename.rfind('.');
  if (dot == std::string::npos || dot + 1 >= filename.size())
    return "other";
  std::string ext = base::ToLowerASCII(filename.substr(dot + 1));
  if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "gif" ||
      ext == "webp" || ext == "svg" || ext == "bmp" || ext == "avif" ||
      ext == "ico")
    return "images";
  if (ext == "mp4" || ext == "webm" || ext == "mov" || ext == "mkv" ||
      ext == "avi" || ext == "m4v")
    return "videos";
  if (ext == "mp3" || ext == "wav" || ext == "flac" || ext == "ogg" ||
      ext == "m4a" || ext == "aac")
    return "audio";
  if (ext == "pdf" || ext == "doc" || ext == "docx" || ext == "txt" ||
      ext == "md" || ext == "rtf" || ext == "csv" || ext == "xls" ||
      ext == "xlsx" || ext == "ppt" || ext == "pptx")
    return "documents";
  if (ext == "zip" || ext == "tar" || ext == "gz" || ext == "bz2" ||
      ext == "xz" || ext == "7z" || ext == "rar" || ext == "dmg" ||
      ext == "deb" || ext == "rpm")
    return "archives";
  return "other";
}

std::string DownloadStateString(const download::DownloadItem* item) {
  switch (item->GetState()) {
    case download::DownloadItem::IN_PROGRESS:
      return item->IsPaused() ? "paused" : "in_progress";
    case download::DownloadItem::COMPLETE:
      return "complete";
    case download::DownloadItem::CANCELLED:
      return "cancelled";
    case download::DownloadItem::INTERRUPTED:
      return "interrupted";
    case download::DownloadItem::MAX_DOWNLOAD_STATE:
      return "interrupted";
  }
}

void NavigateTo(Window* window, const GURL& url, bool background = false) {
  NavigateParams params(window, url, ui::PAGE_TRANSITION_LINK);
  params.disposition =
      background ? ui::mojom::WindowOpenDisposition::kNewBackgroundTab
                 : ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
}

gfx::Rect Centered(BrowserView* owner, gfx::Size size) {
  auto bounds =
      display::Screen::Get()
          ->GetDisplayNearestWindow(owner->GetWidget()->GetNativeWindow())
          .work_area();
  bounds.ClampToCenteredSize(size);
  return bounds;
}

const sessions::SerializedNavigationEntry* ClosedEntry(
    const sessions::tab_restore::Entry& entry) {
  if (entry.type != sessions::tab_restore::TAB)
    return nullptr;
  auto& tab = static_cast<const sessions::tab_restore::Tab&>(entry);
  return &tab.navigations[tab.normalized_navigation_index()];
}

Dict SerializePinnedNode(BrowserWindowInterface* window,
                         const PinnedItem& item) {
  if (item.tab) {
    auto* tab = item.tab.get();
    const auto& data = OpenTabData::From(tab);
    auto title = base::UTF16ToUTF8(data.Title(tab));
    std::string url = tab->GetContents()->GetVisibleURL().spec();
    return Dict()
        .Set("type", "tab")
        .Set("id", OpenTabData::Id(tab))
        .Set("title", title.empty() ? url : title)
        .Set("url", url)
        .Set("pinned", true)
        .Set("active", IsActiveInWindow(window, tab))
        .Set("unloaded",
             !tab->GetContents()->GetPrimaryMainFrame()->IsRenderFrameLive());
  }
  List children;
  for (const auto& child : item.children) {
    children.Append(SerializePinnedNode(window, child));
  }
  return Dict()
      .Set("type", "folder")
      .Set("id", item.folder->id)
      .Set("name", item.folder->name)
      .Set("collapsed", item.folder->collapsed)
      .Set("children", std::move(children));
}

std::string JsonOk(Dict extra = Dict()) {
  extra.Set("ok", true);
  return base::WriteJson(extra).value_or("{\"ok\":true}");
}

std::string JsonError(std::string_view error) {
  return base::WriteJson(Dict().Set("ok", false).Set("error", error))
      .value_or("{\"ok\":false}");
}

class DialogBoundsSaver : public views::WidgetObserver {
 public:
  DialogBoundsSaver(Profile* profile, views::Widget* widget)
      : profile_(profile), widget_(widget) {
    widget_->AddObserver(this);
  }
  ~DialogBoundsSaver() override {
    if (widget_)
      widget_->RemoveObserver(this);
  }
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& bounds) override {
    if (!profile_)
      return;
    profile_->GetPrefs()->SetInteger(kSettingsWinX, bounds.x());
    profile_->GetPrefs()->SetInteger(kSettingsWinY, bounds.y());
  }
  void OnWidgetDestroying(views::Widget* widget) override {
    if (widget_) {
      widget_->RemoveObserver(this);
      widget_ = nullptr;
    }
  }

 private:
  raw_ptr<Profile> profile_;
  raw_ptr<views::Widget> widget_;
};

// Dialogs outlive the invoking browser. Release their WebContents before
// profile services are torn down.
class Dialogs : public base::SupportsUserData::Data, public ProfileObserver {
 public:
  static Dialogs& For(Profile* profile) {
    static int key;
    profile = profile->GetOriginalProfile();
    if (!profile->GetUserData(&key))
      profile->SetUserData(&key, std::make_unique<Dialogs>(profile));
    return *static_cast<Dialogs*>(profile->GetUserData(&key));
  }
  explicit Dialogs(Profile* profile) { profile->AddObserver(this); }
  void OnProfileWillBeDestroyed(Profile* profile) override {
    profile->RemoveObserver(this);
    settings_saver_.reset();
    settings_.reset();
    settings_delegate_.reset();
    about_.reset();
    about_delegate_.reset();
  }
  std::unique_ptr<views::Widget>& WidgetFor(const std::string& kind) {
    return kind == "settings" ? settings_ : about_;
  }
  std::unique_ptr<views::WidgetDelegate>& DelegateFor(const std::string& kind) {
    return kind == "settings" ? settings_delegate_ : about_delegate_;
  }
  std::unique_ptr<DialogBoundsSaver>& SettingsSaver() {
    return settings_saver_;
  }

 private:
  std::unique_ptr<DialogBoundsSaver> settings_saver_;
  std::unique_ptr<views::Widget> settings_;
  std::unique_ptr<views::WidgetDelegate> settings_delegate_;
  std::unique_ptr<views::Widget> about_;
  std::unique_ptr<views::WidgetDelegate> about_delegate_;
};

Window* DialogTarget(Profile* profile) {
  if (auto* regular = RegularWindow(profile))
    return regular;
  return chrome::OpenEmptyWindow(profile, false);
}
}  // namespace

std::string AppVersion() {
  return std::string(kOpenDesktopVersion) + " (" +
#if defined(ARCH_CPU_X86_64)
         "64-bit)";
#elif defined(ARCH_CPU_X86)
         "32-bit)";
#else
         base::SysInfo::ProcessCPUArchitecture() + ")";
#endif
}
std::string EngineVersion() {
  return "Chromium " + std::string(version_info::GetVersionNumber());
}

namespace {
// The start of a time range in a Clear menu.
std::optional<base::Time> RangeBegin(std::string_view range) {
  const base::Time now = base::Time::Now();
  if (range == "hour")
    return now - base::Hours(1);
  if (range == "12hours")
    return now - base::Hours(12);
  if (range == "today")
    return now.LocalMidnight();
  if (range == "week")
    return now - base::Days(7);
  if (range == "month")
    return now - base::Days(30);
  if (range == "all")
    return base::Time();
  return std::nullopt;
}

std::string DescribeArchive(base::WeakPtr<BrowserWindowInterface> window,
                            ArchiveResult result) {
  if (!window)
    return JsonError("closed");
  auto& all = WindowSpaces::From(window.get());
  // A Space can have a new name since its tabs were archived.
  auto name = [&](const std::string& id, const std::string& saved) {
    const auto* space = all.Find(id);
    return space ? space->name : saved;
  };
  List days, spaces, rows;
  for (const auto& day : result.days) {
    days.Append(
        Dict()
            .Set("start_ms", day.start.InMillisecondsFSinceUnixEpoch())
            .Set("count", day.count));
  }
  for (const auto& space : result.spaces) {
    if (!space.id.empty()) {
      spaces.Append(Dict()
                        .Set("id", space.id)
                        .Set("name", name(space.id, space.name))
                        .Set("deleted", !all.Find(space.id))
                        .Set("count", space.count));
    }
  }
  for (const auto& row : result.rows) {
    const GURL url(row.url);
    rows.Append(
        Dict()
            .Set("id", row.id)
            .Set("time_ms", row.time.InMillisecondsFSinceUnixEpoch())
            .Set("reason", static_cast<int>(row.reason))
            .Set("space", row.space)
            .Set("space_name", row.space.empty()
                                   ? "Essentials"
                                   : name(row.space, row.space_name))
            .Set("deleted", !row.space.empty() && !all.Find(row.space))
            .Set("url", row.url)
            .Set("address",
                 url_formatter::FormatUrl(
                     url,
                     url_formatter::kFormatUrlOmitDefaults |
                         url_formatter::kFormatUrlOmitHTTPS,
                     base::UnescapeRule::SPACES, nullptr, nullptr, nullptr))
            .Set("host", url_formatter::StripWWW(std::string(url.host())))
            .Set("title", row.title)
            .Set("icon", row.icon.empty()
                             ? std::string()
                             : "data:image/png;base64," +
                                   base::Base64Encode(row.icon)));
  }
  return JsonOk(Dict()
                    .Set("total", result.total)
                    .Set("all", result.all)
                    .Set("days", std::move(days))
                    .Set("spaces", std::move(spaces))
                    .Set("rows", std::move(rows)));
}
}  // namespace

bool IsLibrarySection(Profile* profile, const std::string& section) {
  return std::ranges::contains(kSections, section, &Label::id) &&
         !(profile->IsOffTheRecord() &&
           (section == "space-routing" || section == "spaces" ||
            section == "archive"));
}

Panel::Panel(Profile* profile, BrowserView* view, std::string kind)
    : PanelBase(profile, view), profile_(profile), kind_(std::move(kind)) {
  if (kind_ == "welcome")
    block_ads_ = prefs()->GetBoolean(adblock::kEnabled);
  if (kind_ == "settings") {
    section_ = "general";
    changes_.Init(prefs());
    auto watch = [&](const char* pref) {
      if (prefs()->FindPreference(pref) && !changes_.IsObserved(pref)) {
        changes_.Add(pref, base::BindRepeating(&Panel::Update,
                                               base::Unretained(this)));
      }
    };
    for (const auto& row : kSettings) {
      if (row.pref && std::string_view(row.id) != "hardware")
        watch(row.pref);
    }
    watch(kSidebarExpanded);
    watch(kSingleToolbar);
    watch(kContainersPref);
    watch(kContainersMetaPref);
    watch(kContainersEnabledPref);
    watch(agents::kAgentsPref);
    // A prompt can authorize only the edit shown against these preferences.
    auto shortcuts_changed = base::BindRepeating(
        [](Panel* panel) {
          panel->pending_shortcut_.reset();
#if BUILDFLAG(IS_MAC)
          SyncMenuBarShortcuts(panel->profile_);
#endif
          panel->Update();
        },
        base::Unretained(this));
    changes_.Add(kShortcutConflictPref, shortcuts_changed);
    protected_media_sub_ = protected_media::ObserveModule(
        base::BindRepeating(&Panel::Update, base::Unretained(this)));
    changes_.Add(kShortcutOverridesPref, shortcuts_changed);
    watch(space_routing::kSpaceRoutingPref);
    watch(kGlanceModifier);
    watch(prefs::kRestoreOnStartup);
    watch(prefs::kPromptForDownload);
    watch(prefs::kDownloadDefaultDirectory);
    watch(prefs::kAllowFileSelectionDialogs);
    watch(language::prefs::kAcceptLanguages);
    watch(language::prefs::kSelectedLanguages);
    watch(language::prefs::kForcedLanguages);
    watch(spellcheck::prefs::kSpellCheckEnable);
    watch(spellcheck::prefs::kSpellCheckDictionaries);
    watch(spellcheck::prefs::kSpellCheckForcedDictionaries);
    watch(spellcheck::prefs::kSpellCheckBlocklistedDictionaries);
    watch("open.device_sync.normal_tabs");
    watch("open.pinned.close_behavior");
    watch("open.integrations.enabled");
    watch("open.integrations.google_calendar.reminder_minutes");
    watch(universal_optout::prefs::kUniversalOptOutEnabled);
    if (auto* local = g_browser_process->local_state()) {
      local_changes_.Init(local);
      auto watch_local = [&](const char* pref) {
        if (local->FindPreference(pref) && !local_changes_.IsObserved(pref)) {
          local_changes_.Add(
              pref, base::BindRepeating(&Panel::Update, base::Unretained(this)));
        }
      };
      watch_local(language::prefs::kApplicationLocale);
      watch_local(prefs::kAllowFileSelectionDialogs);
      watch_local(prefs::kHardwareAccelerationModeEnabled);
    }
#if BUILDFLAG(IS_WIN)
    if (spellcheck::UseBrowserSpellChecker()) {
      if (auto* service = SpellcheckServiceFactory::GetForContext(profile_)) {
        service->InitializeDictionaries(base::BindOnce(
            &Panel::OnSpellcheckDictionariesInitialized, weak_.GetWeakPtr()));
      }
    }
#endif
    CheckDefaultBrowser();
    if (auto* collection = ProfileBrowserCollection::GetForProfile(profile_))
      browsers_.Observe(collection);
    for (auto* browser : GetAllBrowserWindowInterfaces()) {
      if (browser->GetProfile() == profile_) {
        auto* strip = browser->GetTabStripModel();
        if (observed_strips_.insert(strip).second)
          strip->AddObserver(this);
      }
    }
  } else if (kind_ == "library") {
    restore_ = TabRestoreServiceFactory::GetForProfile(profile_);
    if (restore_) {
      restore_->AddObserver(this);
      restore_->LoadTabsFromLastSession();
    }
    if (auto* archive = Archive::For(profile_)) {
      archive_changes_ = archive->Observe(
          base::BindRepeating(&Panel::ArchiveChanged, base::Unretained(this)));
    }
    section_ = prefs()->GetString(kLast);
    auto sections = Navigation();
    auto first = std::ranges::find(sections, true, &Item::selected);
    if (first == sections.end()) {
      ScopedListPrefUpdate hidden(prefs(), kHidden);
      hidden->EraseValue(base::Value("history"));
      section_ = "history";
    } else if (!HasSection(section_) ||
               prefs()->GetList(kHidden).contains(section_)) {
      section_ = (*first)->id;
    }
    changes_.Init(prefs());
    changes_.Add(kClosed, base::BindRepeating(&Panel::QueryHistory,
                                              base::Unretained(this)));
    changes_.Add(kMediaEnabled,
                 base::BindRepeating(&Panel::ScanMedia, base::Unretained(this)));
    changes_.Add(kMediaFolders,
                 base::BindRepeating(&Panel::ScanMedia, base::Unretained(this)));
    changes_.Add(boosts::kBoostsDataPref,
                 base::BindRepeating(&Panel::Update, base::Unretained(this)));
    changes_.Add(boosts::kBoostsEnabledPref,
                 base::BindRepeating(&Panel::Update, base::Unretained(this)));
    changes_.Add(space_routing::kSpaceRoutingPref,
                 base::BindRepeating(&Panel::Update, base::Unretained(this)));
    changes_.Add(kContainersPref,
                 base::BindRepeating(&Panel::Update, base::Unretained(this)));
    changes_.Add(kContainersMetaPref,
                 base::BindRepeating(&Panel::Update, base::Unretained(this)));
    AttachDownloads();
    if (owner()) {
      auto* browser = window();
      // SpaceLock::Refresh saves every window, including when only a
      // background Space locks and the active tab does not change.
      spaces_sub_ = WindowSpaces::From(browser).Observe(
          base::BindRepeating(&Panel::Update, base::Unretained(this)));
      auto* strip = browser->GetTabStripModel();
      if (observed_strips_.insert(strip).second)
        strip->AddObserver(this);
    }
  } else if (kind_ == "about") {
    // SetTryingToQuit(false) clears this pref when a close is vetoed.
    changes_.Init(g_browser_process->local_state());
    changes_.Add(
        prefs::kWasRestarted,
        base::BindRepeating(&Panel::RestartChanged, weak_.GetWeakPtr()));
  } else if (kind_ == "welcome") {
    section_ = kWelcome[0].id;
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&FindImportSources),
        base::BindOnce(
            [](base::WeakPtr<Panel> panel, std::vector<ImportSource> sources) {
              if (!panel)
                return;
              panel->sources_ = std::move(sources);
              panel->detecting_ = false;
              if (panel->import_only_ && !panel->sources_.empty())
                panel->source_ = 0;
              if (panel->section_ == "import")
                panel->Update();
            },
            weak_.GetWeakPtr()));
  } else if (kind_ == "little") {
    downloads_ = std::make_unique<LittleDownloads>(this);
  }
}

Panel::~Panel() {
  if (kind_ == "library") {
    if (auto* tracker = DownloadTracker::For(profile_)) {
      tracker->SetDownloadsViewVisible(this, false);
    }
  }
  if (select_folder_dialog_) {
    select_folder_dialog_->ListenerDestroyed();
    select_folder_dialog_ = nullptr;
  }
  if (restore_)
    restore_->RemoveObserver(this);
  if (download_manager_)
    download_manager_->RemoveObserver(this);
  download_items_.RemoveAllObservations();
  for (TabStripModel* strip : observed_strips_)
    strip->RemoveObserver(this);
  observed_strips_.clear();
  browsers_.Reset();
}

BEGIN_METADATA(Panel)
END_METADATA

PrefService* Panel::prefs() const {
  return profile_->GetPrefs();
}

void Panel::AttachDownloads() {
  download_manager_ = profile_->GetDownloadManager();
  if (!download_manager_)
    return;
  download_manager_->AddObserver(this);
  content::DownloadManager::DownloadVector items;
  download_manager_->GetAllDownloads(&items);
  for (download::DownloadItem* item : items) {
    if (!download_items_.IsObservingSource(item))
      download_items_.AddObservation(item);
  }
}

void Panel::CheckDefaultBrowser() {
  base::MakeRefCounted<shell_integration::DefaultBrowserWorker>()
      ->StartCheckIsDefault(base::BindOnce(
          [](base::WeakPtr<Panel> panel,
             shell_integration::DefaultWebClientState state) {
            if (!panel)
              return;
            panel->is_default_browser_ =
                state == shell_integration::IS_DEFAULT;
            panel->Update();
          },
          weak_.GetWeakPtr()));
}

bool Panel::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if ((kind_ == "about" && accelerator.key_code() == ui::VKEY_ESCAPE) ||
      ((kind_ == "settings" || kind_ == "about") &&
       accelerator.key_code() == ui::VKEY_W)) {
    Dismiss();
    return true;
  }
  return PanelBase::AcceleratorPressed(accelerator);
}

void Panel::Start() {
#if BUILDFLAG(IS_MAC)
  if (kind_ == "settings" || kind_ == "about") {
    // Cover both waits, including a renderer that never sends its first rects.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, base::BindOnce(&Panel::FinishDialogReveal,
                                  weak_.GetWeakPtr(), true),
        base::Seconds(10));
  }
#endif
  if (kind_ == "about")
    AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
  if (kind_ == "settings" || kind_ == "about")
    AddAccelerator(ui::Accelerator(ui::VKEY_W, ui::EF_PLATFORM_ACCELERATOR));
  if (kind_ == "library") {
    Load(GURL("chrome://open-sidebar/library.html"));
    SidebarUI::AllowMenus(web_contents(), window());
    QueryHistory();
    if (section_ == "media")
      ScanMedia();
    else if (section_ == "downloads" && download_manager_)
      download_manager_->CheckForHistoryFilesRemoval();
  } else if (kind_ == "settings") {
    Load(GURL("chrome://open-sidebar/settings.html"));
    update_changes_ = updates::Observe(
        base::BindRepeating(&Panel::Update, base::Unretained(this)));
  } else {
    Load(GURL("chrome://open-sidebar/panels.html"));
    if (kind_ == "about") {
      updater_ = VersionUpdater::Create(web_contents());
      CheckForUpdate();
    }
  }
  started_ = true;
  SyncDownloadsViewer();
  if (kind_ != "little")
    RequestFocus();
}

void Panel::VisibilityChanged(views::View* starting_from, bool is_visible) {
  PanelBase::VisibilityChanged(starting_from, is_visible);
  SyncDownloadsViewer();
}

void Panel::AddedToWidget() {
  PanelBase::AddedToWidget();
  SyncDownloadsViewer();
}

void Panel::RemovedFromWidget() {
  PanelBase::RemovedFromWidget();
  SyncDownloadsViewer();
}

void Panel::SyncDownloadsViewer() {
  if (kind_ != "library")
    return;
  auto* tracker = DownloadTracker::For(profile_);
  if (!tracker)
    return;
  views::Widget* widget = GetWidget();
  const bool visible = started_ && !concealed() && section_ == "downloads" &&
                       IsDrawn() && widget && widget->IsVisible() &&
                       !widget->IsMinimized();
  tracker->SetDownloadsViewVisible(this, visible);
}

void Panel::PrepareInitialSection(const std::string& section,
                                  bool allow_hidden) {
  if (kind_ != "library" || section.empty() || !HasSection(section))
    return;
  const bool hidden = prefs()->GetList(kHidden).contains(section);
  if (hidden && !allow_hidden)
    return;
  if (!hidden)
    prefs()->SetString(kLast, section);
  section_ = section;
  query_.clear();
}

PanelItems Panel::Navigation() const {
  PanelItems rows;
  if (kind_ == "library") {
    for (const auto& entry : kSections) {
      if (!IsLibrarySection(profile_, entry.id))
        continue;
      rows.push_back(Item::New(entry.id, entry.text, "",
                               !prefs()->GetList(kHidden).contains(entry.id)));
    }
  } else if (kind_ == "settings") {
    const bool containers_enabled = prefs()->GetBoolean(kContainersEnabledPref);
    for (const auto& pane : kPanes) {
      if (std::string_view(pane.id) == "containers" && !containers_enabled)
        continue;
      rows.push_back(Item::New(pane.id, pane.text, "", section_ == pane.id));
    }
  }
  return rows;
}

bool Panel::HasSection(const std::string& section) const {
  return std::ranges::contains(Navigation(), section, &Item::id);
}

void Panel::SelectSection(const std::string& section) {
  if (!HasSection(section))
    return;
  if (kind_ == "library") {
    if (prefs()->GetList(kHidden).contains(section))
      return;
    prefs()->SetString(kLast, section);
  }
  section_ = section;
  query_.clear();
  if (kind_ == "library") {
    SyncDownloadsViewer();
    if (section_ == "history") {
      history_limit_ = 100;
      QueryHistory();
    } else if (section_ == "media") {
      ScanMedia();
    } else if (section_ == "downloads" && download_manager_) {
      download_manager_->CheckForHistoryFilesRemoval();
    }
  }
  Update();
}

void Panel::ShowSectionTemporarily(const std::string& section) {
  if (kind_ != "library" || !HasSection(section))
    return;
  if (!prefs()->GetList(kHidden).contains(section)) {
    SelectSection(section);
    return;
  }
  // Open a hidden section for this visit only, without changing hidden_tabs
  // or last_tab preferences.
  section_ = section;
  query_.clear();
  SyncDownloadsViewer();
  if (section_ == "history") {
    history_limit_ = 100;
    QueryHistory();
  } else if (section_ == "media") {
    ScanMedia();
  } else if (section_ == "downloads" && download_manager_) {
    download_manager_->CheckForHistoryFilesRemoval();
  }
  Update();
}

void Panel::Customize(bool enabled) {
  if (kind_ == "library") {
    customizing_ = enabled;
    Update();
  }
}

void Panel::SetHidden(const std::string& section, bool hidden) {
  ChangeHidden(section, hidden);
}

bool Panel::ChangeHidden(const std::string& section, bool hidden) {
  if (!customizing_ || !HasSection(section))
    return false;
  if (prefs()->GetList(kHidden).contains(section) == hidden)
    return true;
  auto sections = Navigation();
  auto next = std::ranges::find_if(sections, [&](const auto& row) {
    return row->selected && row->id != section;
  });
  if (hidden && next == sections.end())
    return false;
  {
    ScopedListPrefUpdate list(prefs(), kHidden);
    if (hidden)
      list->Append(section);
    else
      list->EraseValue(base::Value(section));
  }
  if (hidden && section == section_)
    SelectSection((*next)->id);
  else
    Update();
  return true;
}

void Panel::History(bool closed,
                    base::OnceCallback<void(PanelItems)> callback) {
  if (closed) {
    PanelItems items;
    if (restore_) {
      for (const auto& entry : restore_->entries()) {
        if (const auto* nav = ClosedEntry(*entry)) {
          const auto& url = nav->virtual_url().spec();
          items.push_back(
              Item::New(url, base::UTF16ToUTF8(nav->title()), url, false));
        }
      }
    }
    std::move(callback).Run(std::move(items));
    return;
  }
  history::QueryOptions options;
  options.begin_time = base::Time::Now() - base::Days(120);
  auto* service = HistoryServiceFactory::GetForProfile(
      profile_, ServiceAccessType::EXPLICIT_ACCESS);
  service->QueryHistory(
      u"", options,
      base::BindOnce(
          [](base::OnceCallback<void(PanelItems)> done,
             history::QueryResults results) {
            PanelItems items;
            for (const auto& row : results)
              items.push_back(Item::New(row.url().spec(),
                                        base::UTF16ToUTF8(row.title()),
                                        row.url().spec(), false));
            std::move(done).Run(std::move(items));
          },
          std::move(callback)),
      &history_tracker_);
}

void Panel::QueryHistory() {
  history_query_tracker_.TryCancelAll();
  history_rows_.clear();
  history_has_more_ = false;
  if (section_ != "history")
    return;
  const bool closed = prefs()->GetBoolean(kClosed);
  const int days = history_when_days_ > 0 ? history_when_days_ : 120;
  const base::Time cutoff = base::Time::Now() - base::Days(days);
  const std::string q = base::ToLowerASCII(query_);
  auto sort_rows = [](std::vector<HistoryRow>& rows, const std::string& sort,
                      bool is_closed) {
    if (sort == "mostvisited" && !is_closed) {
      std::sort(rows.begin(), rows.end(),
                [](const HistoryRow& a, const HistoryRow& b) {
                  if (a.visit_count != b.visit_count)
                    return a.visit_count > b.visit_count;
                  return a.timestamp_ms > b.timestamp_ms;
                });
    } else if (sort == "site") {
      std::sort(rows.begin(), rows.end(),
                [](const HistoryRow& a, const HistoryRow& b) {
                  if (a.host.empty() != b.host.empty())
                    return !a.host.empty();
                  int cmp = base::CompareCaseInsensitiveASCII(a.host, b.host);
                  if (cmp != 0)
                    return cmp < 0;
                  return a.timestamp_ms > b.timestamp_ms;
                });
    } else {
      std::sort(rows.begin(), rows.end(),
                [](const HistoryRow& a, const HistoryRow& b) {
                  return a.timestamp_ms > b.timestamp_ms;
                });
    }
  };
  if (closed) {
    if (restore_) {
      for (const auto& entry : restore_->entries()) {
        if (const auto* nav = ClosedEntry(*entry)) {
          const auto ts = entry->timestamp.is_null() ? base::Time::Now()
                                                     : entry->timestamp;
          if (ts < cutoff)
            continue;
          HistoryRow row;
          row.id = "closed-" + base::NumberToString(entry->id.id());
          row.url = nav->virtual_url().spec();
          row.title = base::UTF16ToUTF8(nav->title());
          row.host = nav->virtual_url().host();
          row.site_domain = ResolveSiteScope(row.host);
          row.timestamp_ms = ts.InMillisecondsSinceUnixEpoch();
          row.visit_count = 1;
          row.is_closed = true;
          row.closed_id = static_cast<uint32_t>(entry->id.id());
          if (!q.empty()) {
            std::string hay = base::ToLowerASCII(row.title + " " + row.url);
            if (!hay.contains(q))
              continue;
          }
          history_rows_.push_back(std::move(row));
        }
      }
      sort_rows(history_rows_, history_sort_, true);
    }
    Update();
    return;
  }
  history::QueryOptions options;
  options.begin_time = cutoff;
  if (history_sort_ == "mostvisited") {
    options.max_count = 0;
    options.duplicate_policy = history::QueryOptions::REMOVE_ALL_DUPLICATES;
  } else if (history_sort_ == "site") {
    options.max_count = 0;
    options.duplicate_policy = history::QueryOptions::REMOVE_DUPLICATES_PER_DAY;
  } else {
    options.max_count = static_cast<int>(history_limit_ + 1);
    options.duplicate_policy = history::QueryOptions::REMOVE_DUPLICATES_PER_DAY;
  }
  auto* service = HistoryServiceFactory::GetForProfile(
      profile_, ServiceAccessType::EXPLICIT_ACCESS);
  if (!service) {
    Update();
    return;
  }
  const std::string sort_at_req = history_sort_;
  const size_t limit_at_req = history_limit_;
  service->QueryHistory(
      base::UTF8ToUTF16(query_), options,
      base::BindOnce(
          [](base::WeakPtr<Panel> panel, bool closed_at_req,
             std::string sort_mode, size_t limit,
             history::QueryResults results) {
            if (!panel || panel->prefs()->GetBoolean(kClosed) != closed_at_req)
              return;
            std::vector<HistoryRow> rows;
            rows.reserve(results.size());
            for (const auto& row : results) {
              HistoryRow item;
              item.id = row.url().spec() + "@" +
                        base::NumberToString(
                            row.visit_time().InMillisecondsSinceUnixEpoch());
              item.url = row.url().spec();
              item.title = base::UTF16ToUTF8(row.title());
              item.host = row.url().host();
              item.site_domain = ResolveSiteScope(item.host);
              item.timestamp_ms =
                  row.visit_time().InMillisecondsSinceUnixEpoch();
              item.visit_count = row.visit_count();
              item.is_closed = false;
              rows.push_back(std::move(item));
            }
            if (sort_mode == "mostvisited") {
              std::sort(rows.begin(), rows.end(),
                        [](const HistoryRow& a, const HistoryRow& b) {
                          if (a.visit_count != b.visit_count)
                            return a.visit_count > b.visit_count;
                          return a.timestamp_ms > b.timestamp_ms;
                        });
            } else if (sort_mode == "site") {
              std::sort(rows.begin(), rows.end(),
                        [](const HistoryRow& a, const HistoryRow& b) {
                          if (a.host.empty() != b.host.empty())
                            return !a.host.empty();
                          int cmp =
                              base::CompareCaseInsensitiveASCII(a.host, b.host);
                          if (cmp != 0)
                            return cmp < 0;
                          return a.timestamp_ms > b.timestamp_ms;
                        });
            } else {
              std::sort(rows.begin(), rows.end(),
                        [](const HistoryRow& a, const HistoryRow& b) {
                          return a.timestamp_ms > b.timestamp_ms;
                        });
            }
            panel->history_has_more_ = rows.size() > limit;
            if (rows.size() > limit)
              rows.resize(limit);
            panel->history_rows_ = std::move(rows);
            panel->Update();
          },
          weak_.GetWeakPtr(), closed, sort_at_req, limit_at_req),
      &history_query_tracker_);
}

void Panel::ScanMedia() {
  if (kind_ != "library")
    return;
  const uint64_t gen = ++media_scan_generation_;
  const bool enabled = prefs()->GetBoolean(kMediaEnabled);
  if (!enabled) {
    media_scanning_ = false;
    media_scan_ = {};
    scanned_media_paths_.clear();
    Update();
    return;
  }
  media_scanning_ = true;
  Update();
  const std::string folders = prefs()->GetString(kMediaFolders);
  ScanMediaFolders(
      folders,
      base::BindOnce(
          [](base::WeakPtr<Panel> panel, uint64_t generation,
             MediaScanResult result) {
            if (!panel || panel->media_scan_generation_ != generation ||
                !panel->prefs()->GetBoolean(kMediaEnabled))
              return;
            panel->media_scanning_ = false;
            panel->scanned_media_paths_.clear();
            for (const auto& item : result.items)
              panel->scanned_media_paths_.insert(item.path);
            panel->media_scan_ = std::move(result);
            panel->Update();
          },
          weak_.GetWeakPtr(), gen));
}

void Panel::TabRestoreServiceChanged(sessions::TabRestoreService*) {
  if (prefs()->GetBoolean(kClosed))
    QueryHistory();
}
void Panel::TabRestoreServiceLoaded(sessions::TabRestoreService* service) {
  TabRestoreServiceChanged(service);
}
void Panel::TabRestoreServiceDestroyed(sessions::TabRestoreService*) {
  restore_ = nullptr;
}

void Panel::OnDownloadCreated(content::DownloadManager*,
                              download::DownloadItem* item) {
  if (!download_items_.IsObservingSource(item))
    download_items_.AddObservation(item);
  if (section_ == "downloads")
    Update();
}

void Panel::ManagerGoingDown(content::DownloadManager* manager) {
  if (download_manager_ == manager) {
    download_manager_->RemoveObserver(this);
    download_manager_ = nullptr;
    download_items_.RemoveAllObservations();
  }
}

void Panel::OnDownloadUpdated(download::DownloadItem*) {
  if (section_ == "downloads")
    Update();
}

void Panel::OnDownloadRemoved(download::DownloadItem* download) {
  if (download_items_.IsObservingSource(download))
    download_items_.RemoveObservation(download);
  if (section_ == "downloads")
    Update();
}

void Panel::OnDownloadDestroyed(download::DownloadItem* download) {
  if (download_items_.IsObservingSource(download))
    download_items_.RemoveObservation(download);
}

void Panel::OnBrowserCreated(BrowserWindowInterface* browser) {
  if (kind_ == "settings" && browser->GetProfile() == profile_) {
    auto* strip = browser->GetTabStripModel();
    if (observed_strips_.insert(strip).second)
      strip->AddObserver(this);
    if (section_ == "containers")
      Update();
  }
}

void Panel::OnBrowserClosed(BrowserWindowInterface* browser) {
  auto* strip = browser->GetTabStripModel();
  if (observed_strips_.erase(strip))
    strip->RemoveObserver(this);
  if (kind_ == "settings" && section_ == "containers")
    Update();
}

void Panel::OnTabStripModelDestroyed(TabStripModel* strip) {
  observed_strips_.erase(strip);
}

void Panel::OnTabStripModelChanged(TabStripModel*,
                                   const TabStripModelChange&,
                                   const TabStripSelectionChange&) {
  if ((kind_ == "library" && section_ == "spaces") ||
      (kind_ == "settings" && section_ == "containers")) {
    Update();
  }
}

void Panel::OnTabChangedAt(tabs::TabInterface*, TabChangeType) {
  if (section_ == "spaces")
    Update();
}

std::string Panel::Restore(const std::string& url,
                           std::optional<int> closed_id,
                           bool background) {
  if (!restore_)
    return {};
  auto* browser = window();
  auto* strip = browser->GetTabStripModel();
  auto* prev = strip->GetActiveTab();
  tabs::TabHandle prev_handle = prev ? prev->GetHandle() : tabs::TabHandle();
  base::flat_set<tabs::TabHandle> before;
  for (auto* tab : *strip)
    before.insert(tab->GetHandle());

  std::optional<SessionID> target_id;
  if (closed_id && *closed_id > 0) {
    target_id = SessionID::FromSerializedValue(*closed_id);
  } else {
    for (const auto& entry : restore_->entries()) {
      auto* nav = ClosedEntry(*entry);
      if (nav && nav->virtual_url().spec() == url) {
        target_id = entry->id;
        break;
      }
    }
  }
  if (!target_id)
    return {};

  const auto disp = background
                        ? ui::mojom::WindowOpenDisposition::kNewBackgroundTab
                        : ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  auto result = restore_->RestoreEntryById(
      BrowserLiveTabContext::From(browser), *target_id, disp);
  if (!result || result->empty())
    return {};

  tabs::TabInterface* restored = nullptr;
  for (auto* tab : *strip) {
    if (!before.contains(tab->GetHandle())) {
      restored = tab;
      break;
    }
  }
  if (background && prev_handle.Get() && strip->GetActiveTab() != prev_handle.Get())
    strip->ActivateTab(prev_handle);
  if (!restored)
    restored = strip->GetActiveTab();
  return restored ? OpenTabData::Id(restored) : std::string();
}

void Panel::Filter(const std::string& query) {
  if (kind_ != "settings" && kind_ != "library")
    return;
  query_ = query;
  if (kind_ == "library" && section_ == "history") {
    history_limit_ = 100;
    QueryHistory();
    return;
  }
  Update();
}

bool Panel::SetLayout(const std::string& layout) {
  if (kind_ != "settings" ||
      (layout != "single" && layout != "multiple" && layout != "collapsed"))
    return false;
  prefs()->SetBoolean(kSidebarExpanded, layout != "collapsed");
  prefs()->SetBoolean(kSingleToolbar, layout == "single");
  return true;
}
void Panel::SelectLayout(const std::string& layout) {
  SetLayout(layout);
}
void Panel::SetRecommended(bool enabled) {
  if (enabled)
    g_browser_process->local_state()->ClearPref(
        prefs::kHardwareAccelerationModeEnabled);
  prefs()->SetBoolean(kRecommended, enabled);
}

void Panel::CopyInfo() {
  ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
  writer.WriteText(base::UTF8ToUTF16(
      "Open Desktop " + AppVersion() + "\n" + EngineVersion() + "\nBuild ID " +
      kChromiumRevision + "\n" + base::SysInfo::OperatingSystemName() + " " +
      base::SysInfo::OperatingSystemVersion()));
  copied_.Start(FROM_HERE, base::Milliseconds(1500), this, &Panel::Update);
  Update();
}

std::string Panel::BuildLibraryPayload() const {
  Dict payload;
  payload.Set("mac", BUILDFLAG(IS_MAC));
  payload.Set("otr", profile_->IsOffTheRecord());
  payload.Set("section", section_);

  // History
  {
    Dict hist;
    hist.Set("sort", history_sort_);
    hist.Set("when", history_when_days_);
    hist.Set("closed_tabs", prefs()->GetBoolean(kClosed));
    hist.Set("has_more", history_has_more_);
    List entries;
    for (const auto& row : history_rows_) {
      Dict d;
      d.Set("id", row.id);
      d.Set("url", row.url);
      d.Set("title", row.title.empty() ? row.url : row.title);
      d.Set("host", row.host);
      d.Set("site_domain", row.site_domain);
      d.Set("timestamp_ms", static_cast<double>(row.timestamp_ms));
      d.Set("visit_count", row.visit_count);
      d.Set("is_closed", row.is_closed);
      if (row.is_closed)
        d.Set("closed_id", static_cast<int>(row.closed_id));
      entries.Append(std::move(d));
    }
    hist.Set("entries", std::move(entries));
    payload.Set("history", std::move(hist));
  }

  // The page asks for the rows that it shows.
  if (!profile_->IsOffTheRecord()) {
    List places;
    const auto& spaces = WindowSpaces::From(window());
    for (const auto& space : spaces.all()) {
      if (!spaces.Locked(space.id))
        places.Append(Dict().Set("id", space.id).Set("name", space.name));
    }
    payload.Set("archive", Dict()
                               .Set("revision", archive_revision_)
                               .Set("hours", prefs()->GetInteger(kArchiveHoursPref))
                               .Set("spaces", std::move(places)));
  }

  // Downloads
  {
    List items;
    if (download_manager_) {
      content::DownloadManager::DownloadVector all;
      download_manager_->GetAllDownloads(&all);
      std::sort(all.begin(), all.end(),
                [](const download::DownloadItem* a,
                   const download::DownloadItem* b) {
                  return a->GetStartTime() > b->GetStartTime();
                });
      for (const download::DownloadItem* item : all) {
        if (item->IsTransient())
          continue;
        std::string filename =
            item->GetFileNameToReportUser().BaseName().AsUTF8Unsafe();
        if (filename.empty())
          filename = item->GetTargetFilePath().BaseName().AsUTF8Unsafe();
        if (filename.empty())
          filename = item->GetURL().spec();
        const int64_t total = item->GetTotalBytes();
        const int64_t received = item->GetReceivedBytes();
        int percent = item->PercentComplete();
        if (percent < 0 && total > 0)
          percent = static_cast<int>((received * 100) / total);
        Dict d;
        d.Set("guid", item->GetGuid());
        d.Set("id", static_cast<int>(item->GetId()));
        d.Set("filename", filename);
        d.Set("url", item->GetURL().spec());
        d.Set("host", item->GetURL().host());
        d.Set("state", DownloadStateString(item));
        d.Set("paused", item->IsPaused());
        d.Set("received_bytes", static_cast<double>(received));
        d.Set("total_bytes", static_cast<double>(total));
        d.Set("percent", percent);
        d.Set("speed", static_cast<double>(item->IsPaused()
                                               ? 0
                                               : item->CurrentSpeed()));
        d.Set("start_time_ms",
              static_cast<double>(
                  item->GetStartTime().InMillisecondsSinceUnixEpoch()));
        d.Set("end_time_ms",
              static_cast<double>(
                  item->GetEndTime().InMillisecondsSinceUnixEpoch()));
        d.Set("file_exists",
              item->GetState() == download::DownloadItem::COMPLETE &&
                  !item->GetFileExternallyRemoved());
        d.Set("open_when_complete", item->GetOpenWhenComplete());
        d.Set("can_resume", item->CanResume());
        const auto insecure = item->GetInsecureDownloadStatus();
        const bool needs_answer =
            item->GetState() != download::DownloadItem::CANCELLED &&
            (item->IsDangerous() ||
             insecure ==
                 download::DownloadItem::InsecureDownloadStatus::WARN ||
             insecure ==
                 download::DownloadItem::InsecureDownloadStatus::BLOCK);
        d.Set("needs_answer", needs_answer);
        d.Set("file_group", FileGroupForName(filename));
        if (const base::FilePath& path = item->GetTargetFilePath();
            !path.empty()) {
          d.Set("icon_url",
                "chrome://fileicon/?iconsize=normal&scale=2x&path=" +
                    base::EscapeQueryParamValue(path.AsUTF8Unsafe(), false));
        }
        items.Append(std::move(d));
      }
    }
    payload.Set("downloads", Dict().Set("items", std::move(items)));
  }

  // Media
  {
    Dict media;
    media.Set("enabled", prefs()->GetBoolean(kMediaEnabled));
    const std::string folders_pref = prefs()->GetString(kMediaFolders);
    media.Set("folders_pref", folders_pref);
    media.Set("loading", media_scanning_);
    List configured_roots;
    for (const auto& p : ResolveMediaFolders(folders_pref))
      configured_roots.Append(p.AsUTF8Unsafe());
    media.Set("configured_roots", std::move(configured_roots));
    List roots;
    for (const auto& r : media_scan_.roots)
      roots.Append(r);
    media.Set("roots", std::move(roots));
    List items;
    for (const auto& item : media_scan_.items) {
      items.Append(Dict()
                       .Set("path", item.path)
                       .Set("root", item.root)
                       .Set("name", item.name)
                       .Set("extension", item.extension)
                       .Set("kind", item.kind)
                       .Set("modified_ms",
                            static_cast<double>(item.last_modified_ms))
                       .Set("size", static_cast<double>(item.size))
                       .Set("cloud_placeholder", item.cloud_placeholder));
    }
    media.Set("items", std::move(items));
    payload.Set("media", std::move(media));
  }

  // Boosts
  {
    Dict boosts_dict;
    boosts_dict.Set("enabled", boosts::IsEnabled(profile_));
    List items;
    for (const auto& b : boosts::ListAll(profile_)) {
      items.Append(Dict()
                       .Set("id", b.id)
                       .Set("domain", b.domain)
                       .Set("name", b.name)
                       .Set("active", b.active));
    }
    boosts_dict.Set("items", std::move(items));
    payload.Set("boosts", std::move(boosts_dict));
  }

  // Containers list (shared by Spaces and Space Routing)
  List containers_list;
  for (const auto& c : ListContainers(profile_)) {
    containers_list.Append(Dict()
                               .Set("id", c.id)
                               .Set("name", c.name)
                               .Set("color", c.color)
                               .Set("icon", c.icon));
  }

  // Spaces
  if (owner()) {
    auto* browser = window();
    auto& spaces = WindowSpaces::From(browser);
    List spaces_list;
    for (const auto& space : spaces.all()) {
      Dict s;
      s.Set("id", space.id);
      s.Set("name", space.name);
      s.Set("icon", space.icon.value_or(""));
      s.Set("container", space.container);
      s.Set("active", space.id == spaces.active());
      const bool locked = spaces.Locked(space.id);
      s.Set("locked", locked);
      if (locked) {
        spaces_list.Append(std::move(s));
        continue;
      }
      List pinned;
      for (const auto& item : PinnedItems(browser, space.id))
        pinned.Append(SerializePinnedNode(browser, item));
      List tabs;
      for (auto* tab : SidebarTabs(browser)) {
        const auto& data = OpenTabData::From(tab);
        if (data.parent() || data.kind() != TabKind::kNormal ||
            data.space() != space.id)
          continue;
        auto title = base::UTF16ToUTF8(data.Title(tab));
        std::string url = tab->GetContents()->GetVisibleURL().spec();
        tabs.Append(
            Dict()
                .Set("id", OpenTabData::Id(tab))
                .Set("title", title.empty() ? url : title)
                .Set("url", url)
                .Set("active", IsActiveInWindow(browser, tab))
                .Set("unloaded", !tab->GetContents()
                                      ->GetPrimaryMainFrame()
                                      ->IsRenderFrameLive()));
      }
      s.Set("pinned", std::move(pinned));
      s.Set("tabs", std::move(tabs));
      spaces_list.Append(std::move(s));
    }
    payload.Set("spaces", Dict()
                              .Set("active_space", spaces.active())
                              .Set("spaces", std::move(spaces_list))
                              .Set("containers", containers_list.Clone()));
  }

  // Space Routing
  {
    const auto cfg = space_routing::LoadRules(profile_);
    List rules;
    for (const auto& r : cfg.rules) {
      rules.Append(Dict()
                       .Set("id", r.id)
                       .Set("reference", r.reference)
                       .Set("open_in", r.open_in)
                       .Set("match_type", r.match_type)
                       .Set("container", r.container));
    }
    List spaces_summary;
    if (owner()) {
      for (const auto& space : WindowSpaces::From(window()).all()) {
        spaces_summary.Append(Dict()
                                  .Set("id", space.id)
                                  .Set("name", space.name)
                                  .Set("icon", space.icon.value_or(""))
                                  .Set("container", space.container));
      }
    }
    payload.Set("space_routing",
                Dict()
                    .Set("default_external", cfg.default_external)
                    .Set("rules", std::move(rules))
                    .Set("spaces", std::move(spaces_summary))
                    .Set("containers", std::move(containers_list)));
  }

  return base::WriteJson(payload).value_or("{}");
}

std::string Panel::BuildSettingsPayload() const {
  Dict payload;
  payload.Set("mac", BUILDFLAG(IS_MAC));
  payload.Set("linux", BUILDFLAG(IS_LINUX));
  payload.Set("win", BUILDFLAG(IS_WIN));
  payload.Set("app_version", AppVersion());
  payload.Set("engine_version", EngineVersion());
  payload.Set("is_default_browser", is_default_browser_);
  payload.Set("containers_enabled", prefs()->GetBoolean(kContainersEnabledPref));
  payload.Set("sidebar_expanded", prefs()->GetBoolean(kSidebarExpanded));
  payload.Set("use_single_toolbar", prefs()->GetBoolean(kSingleToolbar));
  payload.Set("layout", CurrentLayout(prefs()));

  const auto update = updates::GetStatus();
  payload.Set("updates_supported", update.supported);
  payload.Set("update_problem", update.problem);

  // Prefs snapshot
  Dict p;
  p.Set("update_automatic", update.automatic);
  p.Set("restore_session",
        SessionStartupPref::GetStartupPref(profile_).ShouldRestoreLastSession());
  p.Set("restore_session_managed", SessionStartupPref::TypeIsManaged(prefs()));
  p.Set("continue_where_left_off",
        prefs()->GetBoolean("open.spaces.continue_where_left_off"));
  p.Set("check_default_browser",
        prefs()->GetBoolean("open.check_default_browser"));
  p.Set("news_after_update", prefs()->GetBoolean(kNewsPref));
  p.Set("warn_on_quit", prefs()->GetBoolean("open.warn_on_quit_shortcut"));
  p.Set("adblock", prefs()->GetBoolean(adblock::kEnabled));
  p.Set("library_enabled", prefs()->GetBoolean("open.library.enabled"));
  base::FilePath dl_dir = prefs()->GetFilePath(prefs::kDownloadDefaultDirectory);
  if (dl_dir.empty())
    base::PathService::Get(chrome::DIR_DEFAULT_DOWNLOADS, &dl_dir);
  p.Set("download_dir", dl_dir.AsUTF8Unsafe());
  p.Set("download_dir_name",
        dl_dir.BaseName().empty() ? dl_dir.AsUTF8Unsafe()
                                  : dl_dir.BaseName().AsUTF8Unsafe());
  p.Set("download_dir_managed",
        IsPrefLocked(prefs(), prefs::kDownloadDefaultDirectory) ||
            !IsFileSelectionAllowed(prefs()));
  p.Set("download_prompt", prefs()->GetBoolean(prefs::kPromptForDownload));
  p.Set("download_prompt_managed",
        IsPrefLocked(prefs(), prefs::kPromptForDownload));
  p.Set("sync_normal_tabs",
        prefs()->GetBoolean("open.device_sync.normal_tabs"));
  p.Set("sidebar_on_right", prefs()->GetBoolean(kRight));
  p.Set("compact", prefs()->GetBoolean("open.compact"));
  p.Set("compact_flash", prefs()->GetBoolean("open.compact.flash"));
  p.Set("show_newtab_vertical",
        prefs()->GetBoolean("open.tabs.show_newtab_vertical"));
  p.Set("show_newtab_button_top",
        prefs()->GetBoolean("open.view.show_newtab_button_top"));
  p.Set("replace_newtab", prefs()->GetBoolean("open.urlbar.replace_newtab"));
  p.Set("open_pinned_in_new_tab",
        prefs()->GetBoolean("open.urlbar.open_pinned_in_new_tab"));
  p.Set("select_recently_used",
        prefs()->GetBoolean("open.tabs.select_recently_used_on_close"));
  p.Set("rename_tabs", prefs()->GetBoolean("open.tabs.rename_tabs"));
  p.Set("archive_hours", prefs()->GetInteger(kArchiveHoursPref));
  p.Set("separate_essentials",
        prefs()->GetBoolean("open.spaces.separate_essentials"));
  p.Set("wrap_around", prefs()->GetBoolean("open.spaces.wrap_around"));
  p.Set("pinned_close_behavior",
        prefs()->GetString("open.pinned.close_behavior"));
  const bool integrations_enabled =
      prefs()->GetBoolean("open.integrations.enabled");
  p.Set("integrations_enabled", integrations_enabled);
  p.Set("calendar_enabled",
        integrations_enabled &&
            prefs()->GetBoolean("open.integrations.google_calendar.enabled"));
  p.Set("calendar_reminder_minutes",
        prefs()->GetInteger(
            "open.integrations.google_calendar.reminder_minutes"));
  p.Set("github_enabled",
        prefs()->GetBoolean("open.integrations.github.enabled"));
  p.Set("default_external_route",
        space_routing::LoadRules(profile_).default_external);
  auto little_sc = FindEffectiveShortcut(profile_, "new-little-window");
  p.Set("little_shortcut", little_sc ? little_sc->Chord(true) : "");
  p.Set("glance_modifier", prefs()->GetString(kGlanceModifier));
  p.Set("peek_other_sites", prefs()->GetBoolean(kPeekOtherSites));
  p.Set("peek_shift_click", prefs()->GetBoolean(kPeekShiftClick));
  p.Set("search_suggest_enabled",
        prefs()->GetBoolean(prefs::kSearchSuggestEnabled));
  p.Set("search_suggest_managed",
        IsPrefLocked(prefs(), prefs::kSearchSuggestEnabled));
  p.Set("site_search_enabled", prefs()->GetBoolean("open.urlbar.site_search"));
  p.Set("window_drag_enabled",
        prefs()->GetBoolean("open.window_drag.enabled"));
  p.Set("loading_indicator",
        prefs()->GetBoolean("open.view.enable_loading_indicator"));
  p.Set("gpc_enabled",
        prefs()->GetBoolean(universal_optout::prefs::kUniversalOptOutEnabled));
  auto media_module = protected_media::ReadModule();
  p.Set("protected_media_enabled", *media_module.FindBool("enabled"));
  p.Set("auto_pip", prefs()->GetBoolean(media_controls::kAutoPipEnabledPref));
  payload.Set("protected_media", std::move(media_module));
  p.Set("recommended_perf", prefs()->GetBoolean(kRecommended));
  auto* local = g_browser_process->local_state();
  p.Set("hw_accel_enabled",
        local->GetBoolean(prefs::kHardwareAccelerationModeEnabled));
  std::string locale = local->GetString(language::prefs::kApplicationLocale);
  if (locale.empty())
    locale = g_browser_process->GetApplicationLocale();
  p.Set("app_locale", locale);
  p.Set("app_locale_managed",
        IsPrefLocked(local, language::prefs::kApplicationLocale));
  const bool preferred_langs_managed =
      IsPrefLocked(prefs(), language::prefs::kSelectedLanguages) ||
      IsPrefLocked(prefs(), language::prefs::kAcceptLanguages);
  p.Set("preferred_languages_managed", preferred_langs_managed);
  p.Set("spellcheck_enabled",
        prefs()->GetBoolean(spellcheck::prefs::kSpellCheckEnable));
  p.Set("spellcheck_enabled_managed",
        IsPrefLocked(prefs(), spellcheck::prefs::kSpellCheckEnable));
  const bool spellcheck_dicts_managed =
      IsPrefLocked(prefs(), spellcheck::prefs::kSpellCheckDictionaries);
  p.Set("spellcheck_dictionaries_managed", spellcheck_dicts_managed);
  payload.Set("prefs", std::move(p));

  // Containers
  List containers;
  for (const auto& c : ListContainers(profile_)) {
    containers.Append(Dict()
                          .Set("id", c.id)
                          .Set("name", c.name)
                          .Set("color", c.color)
                          .Set("icon", c.icon)
                          .Set("tab_count", c.tab_count));
  }
  payload.Set("containers", std::move(containers));
  payload.Set("agents", agents::List(profile_));

  // Search engines
  List engines;
  if (auto* service = TemplateURLServiceFactory::GetForProfile(profile_)) {
    const auto* def = service->GetDefaultSearchProvider();
    const auto& cleared_aliases = prefs()->GetDict("open.search.cleared_aliases");
    for (const auto& engine : service->GetTemplateURLs()) {
      if (engine->prepopulate_id() == 0 && engine->keyword().empty())
        continue;
      const bool alias_cleared = cleared_aliases.contains(engine->sync_guid());
      engines.Append(
          Dict()
              .Set("id", engine->sync_guid())
              .Set("name", base::UTF16ToUTF8(engine->short_name()))
              .Set("keyword",
                   alias_cleared ? std::string()
                                 : base::UTF16ToUTF8(engine->keyword()))
              .Set("url", engine->url())
              .Set("is_default", engine == def)
              .Set("is_builtin", engine->prepopulate_id() > 0)
              .Set("active",
                   engine->is_active() !=
                       TemplateURLData::ActiveStatus::kFalse));
    }
  }
  payload.Set("search_engines", std::move(engines));

  // Locales
  const std::string active_locale = g_browser_process->GetApplicationLocale();
  std::string display_language = base::UTF16ToUTF8(
      l10n_util::GetDisplayNameForLocale(active_locale, active_locale,
                                         /*is_for_ui=*/true));
  if (display_language.empty())
    display_language = active_locale;
  payload.Set("display_language", display_language);
  const std::string saved_locale = g_browser_process->local_state()->GetString(
      language::prefs::kApplicationLocale);
  List locales;
  base::flat_set<std::string> seen_locales;
  auto add_locale = [&](const std::string& code) {
    if (code.empty() || !seen_locales.insert(code).second)
      return;
    std::string label = base::UTF16ToUTF8(l10n_util::GetDisplayNameForLocale(
        code, active_locale, /*is_for_ui=*/true));
    if (label.empty())
      label = code;
    locales.Append(Dict().Set("code", code).Set("name", label));
  };
  for (const std::string& code : l10n_util::GetUserFacingUILocaleList())
    add_locale(code);
  add_locale(active_locale);
  add_locale(saved_locale);
  payload.Set("locales", std::move(locales));

  // Preferred website languages & spellcheck
  const std::vector<translate::TranslateLanguageInfo> lang_infos =
      GetSupportedLanguageInfoList(active_locale);
  std::map<std::string_view, const translate::TranslateLanguageInfo*>
      info_by_code;
  base::flat_set<std::string> supported_codes;
  for (const auto& info : lang_infos) {
    info_by_code.emplace(info.code, &info);
    supported_codes.insert(info.code);
  }
  const base::flat_set<std::string> spellcheck_supported(
      spellcheck::SpellCheckLanguages());
  const auto forced_langs =
      StringListPrefSet(prefs(), language::prefs::kForcedLanguages);
  const auto spell_user =
      StringListPrefSet(prefs(), spellcheck::prefs::kSpellCheckDictionaries);
  const auto spell_forced = StringListPrefSet(
      prefs(), spellcheck::prefs::kSpellCheckForcedDictionaries);
  const auto spell_blocked = StringListPrefSet(
      prefs(), spellcheck::prefs::kSpellCheckBlocklistedDictionaries);

  auto language_names = [&](const std::string& code)
      -> std::pair<std::string, std::string> {
    if (auto it = info_by_code.find(code); it != info_by_code.end())
      return {it->second->display_name, it->second->native_display_name};
    std::string display = base::UTF16ToUTF8(
        l10n_util::GetDisplayNameForLocale(code, active_locale, false));
    std::string native = base::UTF16ToUTF8(
        l10n_util::GetDisplayNameForLocale(code, code, false));
    if (display.empty())
      display = code;
    if (native.empty())
      native = display;
    return {std::move(display), std::move(native)};
  };

  List preferred_list;
  base::flat_set<std::string> preferred_seen;
  for (const std::string& code :
       ReadSupportedPreferredLanguageCodes(prefs(), supported_codes)) {
    preferred_seen.insert(code);
    auto [display_name, native_name] = language_names(code);
    const bool sc_forced = spell_forced.contains(code);
    const bool sc_blocked = spell_blocked.contains(code);
    const bool sc_user = spell_user.contains(code);
    preferred_list.Append(
        Dict()
            .Set("code", code)
            .Set("display_name", std::move(display_name))
            .Set("native_display_name", std::move(native_name))
            .Set("forced", forced_langs.contains(code))
            .Set("supports_spellcheck",
                 IsSpellcheckLanguageSupported(code, spellcheck_supported))
            .Set("spellcheck_enabled", (sc_user && !sc_blocked) || sc_forced)
            .Set("spellcheck_managed",
                 sc_forced || sc_blocked || spellcheck_dicts_managed)
            .Set("spellcheck_forced", sc_forced)
            .Set("spellcheck_blocked", sc_blocked));
  }

  List available_list;
  for (const auto& info : lang_infos) {
    available_list.Append(
        Dict()
            .Set("code", info.code)
            .Set("display_name", info.display_name)
            .Set("native_display_name", info.native_display_name)
            .Set("supports_spellcheck",
                 IsSpellcheckLanguageSupported(info.code,
                                               spellcheck_supported)));
  }

  List spellcheck_extra;
  base::flat_set<std::string> extra_seen;
  auto append_extra_dict = [&](const std::string& code) {
    if (preferred_seen.contains(code) || !extra_seen.insert(code).second)
      return;
    const bool sc_forced = spell_forced.contains(code);
    const bool sc_blocked = spell_blocked.contains(code);
    const bool sc_user = spell_user.contains(code);
    const bool supported =
        IsSpellcheckLanguageSupported(code, spellcheck_supported);
    if (!sc_forced && (!supported || sc_blocked))
      return;
    auto [display_name, native_name] = language_names(code);
    spellcheck_extra.Append(
        Dict()
            .Set("code", code)
            .Set("display_name", std::move(display_name))
            .Set("native_display_name", std::move(native_name))
            .Set("supports_spellcheck", supported)
            .Set("spellcheck_enabled", (sc_user && !sc_blocked) || sc_forced)
            .Set("spellcheck_managed",
                 sc_forced || sc_blocked || spellcheck_dicts_managed)
            .Set("spellcheck_forced", sc_forced)
            .Set("spellcheck_blocked", sc_blocked));
  };
  for (const auto& entry :
       prefs()->GetList(spellcheck::prefs::kSpellCheckForcedDictionaries)) {
    if (entry.is_string())
      append_extra_dict(entry.GetString());
  }
  for (const auto& entry :
       prefs()->GetList(spellcheck::prefs::kSpellCheckDictionaries)) {
    if (entry.is_string())
      append_extra_dict(entry.GetString());
  }

  payload.Set("languages", Dict()
                               .Set("preferred", std::move(preferred_list))
                               .Set("available", std::move(available_list))
                               .Set("spellcheck_extra",
                                    std::move(spellcheck_extra)));

  // Shortcuts
  const auto& policies = prefs()->GetDict(kShortcutConflictPref);
  List shortcuts;
  base::flat_set<std::string_view> seen;
  for (const auto& binding : EffectiveShortcuts(profile_)) {
    if (!seen.insert(binding.action).second)
      continue;
    const auto* def = FindShortcut(binding.action);
    const auto* pol = policies.FindString(binding.action);
    shortcuts.Append(
        Dict()
            .Set("action", binding.action)
            .Set("title", binding.title)
            .Set("category", ShortcutCategory(binding.action))
            .Set("chord", binding.Chord(false))
            .Set("display_chord", binding.Chord(true))
            .Set("default_chord", def ? def->Chord(true) : "")
            .Set("conflict",
                 pol && !binding.locked ? *pol : std::string(binding.policy))
            .Set("locked", binding.locked)
            .Set("customized", IsShortcutCustomized(profile_, binding.action)));
  }
  payload.Set("shortcuts", std::move(shortcuts));

  return base::WriteJson(payload).value_or("{}");
}

void Panel::RestartChanged() {
  if (g_browser_process->local_state()->GetBoolean(prefs::kWasRestarted))
    return;
  // A page or a person stopped the restart, so the button comes back.
  if (section_ == "restarting")
    UpdateStatus(VersionUpdater::NEARLY_UPDATED, 0, false, false, {}, 0, {});
  else if (section_ == "moving")
    CheckForUpdate();
}

void Panel::CheckForUpdate() {
  checking_since_ = base::TimeTicks::Now();
  updater_->CheckForUpdate(
      base::BindRepeating(&Panel::UpdateStatus, weak_.GetWeakPtr()),
      base::DoNothing());
}

void Panel::UpdateStatus(VersionUpdater::Status status,
                         int progress,
                         bool,
                         bool,
                         const std::string&,
                         int64_t,
                         const std::u16string& message) {
  using U = VersionUpdater;
  update_hold_.Stop();
  update_action_.clear();
  switch (status) {
    case U::DISABLED:
      section_.clear();
      update_label_.clear();
      break;
    case U::CHECKING:
      section_ = "checking";
      update_label_ = "Checking for updates…";
      break;
    case U::UPDATED: {
      auto remaining =
          base::Milliseconds(1500) - (base::TimeTicks::Now() - checking_since_);
      if (section_ == "checking" && remaining.is_positive()) {
        update_hold_.Start(
            FROM_HERE, remaining,
            base::BindOnce(&Panel::UpdateStatus, weak_.GetWeakPtr(), status, 0,
                           false, false, std::string(), 0, std::u16string()));
        return;
      }
      section_ = "up-to-date";
      update_label_ = "Open Desktop is up to date";
      break;
    }
    case U::NEARLY_UPDATED:
      section_ = "ready";
      update_label_ = "Update ready";
      update_action_ = "Restart to update";
      break;
    case U::UPDATING:
      section_ = progress < 0 ? "applying" : "downloading";
      update_label_ = progress < 0 ? "Applying update…"
                                   : "Downloading update · " +
                                         base::NumberToString(progress) + "%";
      break;
    case U::DISABLED_BY_ADMIN:
    case U::UPDATE_TO_ROLLBACK_VERSION_DISALLOWED:
      section_ = "blocked";
      update_label_ = "Updates blocked by policy";
      break;
    case U::NEED_PERMISSION_TO_UPDATE:
      section_ = "move";
      update_label_ = base::UTF16ToUTF8(message);
      update_action_ = "Move to Applications";
      break;
    case U::DEFERRED:
      section_ = "available";
      update_label_ = "Update available";
      update_action_ = "Download";
      break;
    case U::FAILED:
    case U::FAILED_DOWNLOAD:
    case U::FAILED_OFFLINE:
    case U::FAILED_CONNECTION_TYPE_DISALLOWED:
    case U::FAILED_HTTP:
      section_ = "failed";
      update_label_ =
          message.empty() ? "Update failed" : base::UTF16ToUTF8(message);
      update_action_ = status == U::FAILED_DOWNLOAD ? "Download" : "Try again";
      break;
  }
  Update();
}

mojom::PanelModelPtr Panel::Model() {
  auto model = mojom::PanelModel::New();
  model->kind = kind_;
#if BUILDFLAG(IS_MAC)
  model->platform = "mac";
  if (kind_ == "settings" || kind_ == "about")
    model->titlebar_height = DialogTitlebarHeight(GetWidget());
#elif BUILDFLAG(IS_WIN)
  model->platform = "windows";
#else
  model->platform = "linux";
#endif
  model->section = section_;
  model->navigation = Navigation();
  model->right = prefs()->GetBoolean(kRight);
  model->query = query_;
  model->layout = CurrentLayout(prefs());
  model->customizing = customizing_;
  model->closed_tabs = prefs()->GetBoolean(kClosed);
  model->copied = copied();
  model->back_enabled = !importing_ && !(import_only_ && imported_) &&
                        (step_ > 1 || zen_ || import_only_);
  const auto tokens =
      base::SplitString(base::ToLowerASCII(query_), base::kWhitespaceASCII,
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  auto add = [&](std::string id, std::string label, std::string detail = "",
                 bool selected = false) {
    auto text =
        base::ToLowerASCII(kind_ == "settings" ? label : label + " " + detail);
    if (std::ranges::all_of(
            tokens, [&](const auto& token) { return text.contains(token); }))
      model->items.push_back(Item::New(id, label, detail, selected));
  };
  if (kind_ == "settings") {
    for (const auto& row : kSettings) {
      if (tokens.empty() && section_ != row.pane)
        continue;
      if (std::string_view(row.pane) == "containers" &&
          !prefs()->GetBoolean(kContainersEnabledPref))
        continue;
      if (std::string_view(row.id) == "protected-media" &&
          !protected_media::IsSupported())
        continue;
      auto* owner_prefs = std::string_view(row.id) == "hardware"
                              ? g_browser_process->local_state()
                              : prefs();
      if (owner_prefs != prefs() && prefs()->GetBoolean(kRecommended))
        continue;
      const bool selected =
          std::string_view(row.id) == "integrations-calendar"
              ? prefs()->GetBoolean("open.integrations.enabled") &&
                    prefs()->GetBoolean(row.pref)
              : (row.pref && owner_prefs->GetBoolean(row.pref));
      auto text = base::ToLowerASCII(std::string(row.label) + " " + row.pane);
      if (std::ranges::all_of(
              tokens, [&](const auto& token) { return text.contains(token); }))
        model->items.push_back(Item::New(row.id, row.label,
                                         row.pref ? "toggle" : "link",
                                         selected));
    }
    if (tokens.empty() && section_ == "shortcuts") {
      base::flat_set<std::string_view> seen;
      for (const auto& shortcut : EffectiveShortcuts(profile_)) {
        if (seen.insert(shortcut.action).second)
          add(std::string(shortcut.action), shortcut.title,
              shortcut.Chord(true));
      }
    }
    model->payload = BuildSettingsPayload();
  } else if (kind_ == "library") {
    if (section_ == "history") {
      for (const auto& row : history_rows_)
        add(row.url, row.title, row.url);
    } else if (section_ == "spaces" && owner()) {
      auto& spaces = WindowSpaces::From(window());
      for (const auto& space : spaces.all())
        add(space.id, space.name, "", space.id == spaces.active());
    } else if (section_ == "downloads" && download_manager_) {
      content::DownloadManager::DownloadVector all;
      download_manager_->GetAllDownloads(&all);
      for (const download::DownloadItem* item : all) {
        if (!item->IsTransient())
          add(item->GetGuid(),
              item->GetFileNameToReportUser().BaseName().AsUTF8Unsafe(),
              DownloadStateString(item));
      }
    } else if (section_ == "media") {
      for (const auto& item : media_scan_.items)
        add(item.path, item.name, item.kind);
    } else if (section_ == "boosts") {
      for (const auto& b : boosts::ListAll(profile_))
        add(b.id, b.name, b.domain, b.active);
    } else if (section_ == "space-routing") {
      for (const auto& r : space_routing::LoadRules(profile_).rules)
        add(r.id, r.reference, r.open_in);
    }
    model->payload = BuildLibraryPayload();
  } else if (kind_ == "welcome") {
    model->title = kWelcome[step_].text;
    model->accent = accent_;
    if (section_ == "import") {
      model->busy = detecting_ || importing_;
      model->message = import_error_;
      model->payload = ImportPayload();
      if (import_only_)
        model->title = "Import from another browser";
      if (zen_ || zen_importer_ || zen_result_) {
        // The payload has this stage.
      } else if (imported_) {
        model->message = "Import complete";
      } else {
        if (!import_only_)
          add("fresh", "Start fresh", "", !source_);
        else if (!detecting_ && sources_.empty())
          model->message = "No other browser was found on this computer.";
        for (size_t i = 0; i < sources_.size(); ++i)
          add(base::NumberToString(i), sources_[i].label, sources_[i].profile,
              source_ == i);
      }
    } else if (section_ == "block-ads") {
      add("block", "Yes, block ads and trackers", "", block_ads_);
      add("allow", "No, allow ads and trackers", "", !block_ads_);
    } else if (section_ == "essentials") {
      for (uint32_t i = 0; i < std::size(kStarters); ++i)
        add(base::NumberToString(i), kStarters[i].text, kStarters[i].id,
            std::ranges::contains(essentials_, i));
    } else if (section_ == "search") {
      auto* service = TemplateURLServiceFactory::GetForProfile(profile_);
      for (const auto& engine : service->GetTemplateURLs()) {
        if (!engine->prepopulate_id() ||
            engine->keyword().contains(u"wikipedia") ||
            engine->keyword().contains(u"ebay"))
          continue;
        add(engine->sync_guid(), base::UTF16ToUTF8(engine->short_name()), "",
            engine == service->GetDefaultSearchProvider());
      }
    }
  } else if (kind_ == "little") {
    auto little_sc = FindEffectiveShortcut(profile_, "glance-expand");
#if BUILDFLAG(IS_MAC)
    if (little_sc && little_sc->code)
      model->title = base::UTF16ToUTF8(little_sc->Key().GetShortcutText());
#else
    model->title = little_sc ? little_sc->Chord(true) : "";
#endif
    auto* tab = window()->GetTabStripModel()->GetActiveWebContents();
    model->back_enabled = tab && tab->GetController().CanGoBack();
#if BUILDFLAG(IS_MAC)
    if (little_back_ != model->back_enabled) {
      little_back_ = model->back_enabled;
      owner()->toolbar()->InvalidateLayout();
    }
#endif
    model->intro = !prefs()->GetBoolean("open.little.intro_dismissed");
    if (tab && tab->GetVisibleURL().SchemeIsHTTPOrHTTPS() &&
        !owner()->GetLocationBarView()->IsFocusWithin()) {
      auto& data =
          OpenTabData::From(window()->GetTabStripModel()->GetActiveTab());
      model->navigation.push_back(
          Item::New("container:", "Default", "", data.container().empty()));
      for (auto [id, name] : prefs()->GetDict(kContainersPref)) {
        model->navigation.push_back(Item::New(
            "container:" + id, name.GetString(), "", id == data.container()));
      }
      const auto profiles = g_browser_process->profile_manager()
                                ->GetProfileAttributesStorage()
                                .GetAllProfilesAttributesSortedForDisplay();
      for (const auto* entry : profiles) {
        if (profiles.size() > 1 && !entry->IsOmitted()) {
          model->navigation.push_back(
              Item::New("profile:" + entry->GetPath().AsUTF8Unsafe(),
                        base::UTF16ToUTF8(entry->GetName()), "",
                        entry->GetPath() == profile_->GetPath()));
        }
      }
    }
    for (const auto& item : downloads_->items()) {
      const bool complete =
          item->GetState() == download::DownloadItem::COMPLETE;
      auto status = complete         ? "Complete"
                    : item->IsDone() ? "Stopped"
                    : item->PercentComplete() < 0
                        ? "Downloading"
                        : base::NumberToString(item->PercentComplete()) + "%";
      model->downloads.push_back(Item::New(
          item->GetGuid(), item->GetFileNameToReportUser().AsUTF8Unsafe(),
          status + " · " + std::string(item->GetURL().host()), complete));
    }
    if (auto* regular = RegularWindow(profile_)) {
      auto& spaces = WindowSpaces::From(regular);
      for (const auto& space : spaces.all())
        add(space.id, space.name, "", space.id == spaces.active());
    }
  } else if (kind_ == "about") {
    model->title = "Open Desktop";
    add("copy", AppVersion(), EngineVersion());
    for (const auto& link : kAboutLinks)
      add(link.id, link.label, link.url);
    model->message = update_label_;
    if (!update_action_.empty())
      model->navigation.push_back(
          Item::New("update", update_action_, "",
                    section_ == "ready" || section_ == "available"));
  } else if (kind_ == "app-menu") {
    model->max_height =
        display::Screen::Get()
            ->GetDisplayNearestWindow(GetWidget()->GetNativeWindow())
            .work_area()
            .height();
#if BUILDFLAG(IS_MAC)
    model->max_height -= 26;
#endif
    add("site-control", "Site controls");
    add("library", "Library");
    add("settings", "Settings");
    add("about", "About Open Desktop");
  }
  return model;
}

void Panel::OnRevealed() {
#if BUILDFLAG(IS_MAC)
  // OverlaySurface has the first WebUI frame. Wait for the widget to
  // composite it at full opacity before exposing the native window.
  if (kind_ == "settings" || kind_ == "about") {
    auto* widget = GetWidget();
    if (widget && !widget->IsClosed() && !widget->CanActivate() &&
        widget->GetCompositor()) {
      widget->GetCompositor()->RequestSuccessfulPresentationTimeForNextFrame(
          base::BindOnce(
              [](base::WeakPtr<Panel> panel, const viz::FrameTimingDetails&) {
                if (panel)
                  panel->FinishDialogReveal(false);
              },
              weak_.GetWeakPtr()));
    }
  }
#endif
  for (auto& reply : awaiting_reveal_)
    page_->ReadRendered(std::move(reply));
  awaiting_reveal_.clear();
  SyncDownloadsViewer();
}

void Panel::OnConcealed() {
  SyncDownloadsViewer();
}

void Panel::ReadRendered(RenderReply reply) {
  auto read = base::BindRepeating(
      [](RenderReply& done, bool rendered, const std::string& anchor) {
        if (done)
          std::move(done).Run(rendered, anchor);
      },
      base::OwnedRef(std::move(reply)));
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(read, false, std::string()), base::Seconds(5));
  // A reader can click next, and a concealed panel takes no clicks.
  if (concealed())
    awaiting_reveal_.push_back(std::move(read));
  else
    page_->ReadRendered(std::move(read));
}

void Panel::SetSolidRects(std::vector<mojom::SolidRectPtr> rects) {
  if (kind_ == "library") {
    const int w =
        rects.empty() ? 0 : static_cast<int>(std::round(rects[0]->width));
    if (w != library_width_) {
      library_width_ = w;
      if (owner())
        owner()->InvalidateLayout();
    }
  }
#if BUILDFLAG(IS_MAC)
  // The first region is <main>, the trailing actions. Fixed-position Back,
  // pickers and notices do not contribute to its intrinsic width.
  if (kind_ == "little" && !rects.empty()) {
    const int width = base::ClampCeil(rects.front()->width);
    if (little_actions_ != width) {
      little_actions_ = width;
      owner()->toolbar()->InvalidateLayout();
    }
  }
#endif
  UpdateRects(rects);
#if BUILDFLAG(IS_MAC)
  if (kind_ == "little" || kind_ == "app-menu")
    RaiseNativeView(web_contents());
#endif
}

void Panel::Update() {
  if (page_)
    page_->Update(Model());
}

void Panel::ReadMediaData(const std::string& path,
                          uint32_t max_dim,
                          ReadMediaDataCallback callback) {
  if (kind_ != "library" || !prefs()->GetBoolean(kMediaEnabled) ||
      !scanned_media_paths_.contains(path)) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  ReadMediaDataUrl(
      base::FilePath::FromUTF8Unsafe(path), max_dim,
      base::BindOnce(
          [](ReadMediaDataCallback done, std::optional<std::string> url) {
            std::move(done).Run(url);
          },
          std::move(callback)));
}

void Panel::Command(const std::string& action,
                    const std::string& payload,
                    CommandCallback callback) {
  Dict data;
  if (!payload.empty()) {
    auto parsed = base::JSONReader::ReadDict(payload, base::JSON_PARSE_RFC);
    if (!parsed)
      return std::move(callback).Run(JsonError("invalid-json"));
    data = std::move(*parsed);
  }
  if (kind_ == "library") {
    HandleLibraryCommand(action, data, std::move(callback));
    return;
  }
  if (kind_ == "settings" ||
      (BUILDFLAG(IS_MAC) && kind_ == "about" && action == "settings.start_drag")) {
    HandleSettingsCommand(action, data, std::move(callback));
    return;
  }
  std::move(callback).Run(JsonError("unsupported-panel"));
}

// A row can outlive its model. Only resolve tabs still on this Library's
// board, including synced peers but excluding Essentials and transient tabs.
tabs::TabInterface* Panel::FindLibraryTab(const std::string* id) const {
  auto* tab = id ? OpenTabData::Find(profile_, *id) : nullptr;
  auto* source = tab ? tab->GetBrowserWindowInterface() : nullptr;
  if (!source || source->GetProfile() != profile_ ||
      !std::ranges::contains(SidebarTabs(window()), tab)) {
    return nullptr;
  }
  const auto& data = OpenTabData::From(tab);
  auto& spaces = WindowSpaces::From(source);
  if (data.kind() == TabKind::kEssential || !spaces.Find(data.space()) ||
      data.Locked(spaces) || data.Locked(WindowSpaces::From(window()))) {
    return nullptr;
  }
  return tab;
}

void Panel::ArchiveChanged() {
  ++archive_revision_;
  if (section_ == "archive")
    Update();
}

void Panel::HandleArchiveCommand(const std::string& action,
                                 const Dict& data,
                                 CommandCallback callback) {
  auto* archive = Archive::For(profile_);
  if (!archive)
    return std::move(callback).Run(JsonError("private-window"));
  std::vector<std::string> ids;
  if (const auto* list = data.FindList("ids")) {
    for (const auto& id : *list) {
      if (id.is_string())
        ids.push_back(id.GetString());
    }
  }

  if (action == "archive.query") {
    ArchiveQuery query;
    if (const auto* text = data.FindString("text"))
      query.text = base::UTF8ToUTF16(*text);
    if (const auto* space = data.FindString("space"))
      query.space = *space;
    query.reason = data.FindInt("reason").value_or(-1);
    query.offset = std::max(0, data.FindInt("offset").value_or(0));
    query.limit = std::clamp(data.FindInt("limit").value_or(100), 1, 500);
    return archive->Query(
        std::move(query), window(),
        base::BindOnce(&DescribeArchive, window()->GetWeakPtr())
            .Then(std::move(callback)));
  }
  if (action == "archive.restore") {
    const auto* space = data.FindString("space");
    return archive->Restore(
        window(), std::move(ids), space ? *space : std::string(),
        data.FindBool("select").value_or(false),
        base::BindOnce([](Archive::Restored restored) {
          List homeless;
          for (auto& id : restored.homeless)
            homeless.Append(std::move(id));
          return JsonOk(
              Dict()
                  .Set("restored", restored.count)
                  .Set("homeless", std::move(homeless))
                  .Set("damaged", static_cast<int>(restored.damaged.size())));
        }).Then(std::move(callback)));
  }
  if (action == "archive.delete") {
    return archive->Delete(
        std::move(ids), base::BindOnce(std::move(callback), JsonOk()));
  }
  if (action == "archive.clear") {
    const auto* range = data.FindString("range");
    const auto begin = range ? RangeBegin(*range) : std::nullopt;
    if (!begin)
      return std::move(callback).Run(JsonError("invalid-range"));
    return archive->Clear(window(), *begin,
                          base::BindOnce(std::move(callback), JsonOk()));
  }
  if (action == "archive.copy") {
    const auto* url = data.FindString("url");
    if (!url)
      return std::move(callback).Run(JsonError("invalid-args"));
    ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
        .WriteText(base::UTF8ToUTF16(*url));
    return std::move(callback).Run(JsonOk());
  }
  std::move(callback).Run(JsonError("unknown-archive-action"));
}

void Panel::HandleLibraryCommand(const std::string& action,
                                 const Dict& data,
                                 CommandCallback callback) {
  if (action.starts_with("archive."))
    return HandleArchiveCommand(action, data, std::move(callback));
  auto* browser = owner() ? window() : nullptr;

  if (action == "history.set_query") {
    if (const auto* sort = data.FindString("sort")) {
      if (*sort == "date" || *sort == "site" || *sort == "mostvisited" ||
          *sort == "lastvisited") {
        history_sort_ = *sort;
      }
    }
    if (auto when = data.FindInt("when")) {
      if (*when == 0 || *when == 1 || *when == 7 || *when == 30)
        history_when_days_ = *when;
    }
    if (auto closed = data.FindBool("closed_tabs")) {
      if (*closed && history_sort_ == "mostvisited")
        history_sort_ = "date";
      prefs()->SetBoolean(kClosed, *closed);
    }
    history_limit_ = 100;
    Update();
    QueryHistory();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "history.load_more") {
    history_limit_ += 100;
    QueryHistory();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "history.open") {
    const auto* url = data.FindString("url");
    if (!url || !browser)
      return std::move(callback).Run(JsonError("invalid-args"));
    const bool bg = data.FindBool("background").value_or(false);
    const bool closed = data.FindBool("closed").value_or(false);
    const auto closed_id = data.FindInt("closed_id");
    auto weak = weak_.GetWeakPtr();
    {
      base::AutoReset<bool> keep(&keep_open_, true);
      if (closed) {
        Restore(*url, closed_id, bg);
      } else {
        NavigateTo(browser, GURL(*url), bg);
      }
    }
    std::move(callback).Run(JsonOk());
    if (!bg && weak)
      weak->Dismiss();
    return;
  }

  if (action == "history.forget_many") {
    const auto* items = data.FindList("items");
    if (!items || items->empty())
      return std::move(callback).Run(JsonError("invalid-args"));
    std::vector<GURL> urls;
    std::set<std::string> removed_urls;
    bool removed_closed = false;
    for (const auto& entry : *items) {
      if (!entry.is_dict())
        continue;
      const auto& d = entry.GetDict();
      if (d.FindBool("closed").value_or(false)) {
        if (auto cid = d.FindInt("closed_id"); cid && restore_) {
          const auto id = SessionID::FromSerializedValue(*cid);
          if (auto* archive = Archive::For(profile_))
            archive->ForgetClosedEntry(id);
          restore_->RemoveEntryById(id);
          removed_closed = true;
        }
      } else if (const auto* url = d.FindString("url"); url && !url->empty()) {
        urls.emplace_back(*url);
        removed_urls.insert(*url);
      }
    }
    if (!urls.empty()) {
      if (auto* archive = Archive::For(profile_))
        archive->AttachHistory();
      if (auto* service = HistoryServiceFactory::GetForProfile(
              profile_, ServiceAccessType::EXPLICIT_ACCESS)) {
        service->DeleteURLs(urls);
        std::erase_if(history_rows_, [&](const HistoryRow& r) {
          return !r.is_closed && removed_urls.contains(r.url);
        });
        Update();
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(&Panel::QueryHistory, weak_.GetWeakPtr()));
      }
    } else if (removed_closed) {
      QueryHistory();
    }
    return std::move(callback).Run(JsonOk());
  }

  if (action == "history.forget") {
    const auto* url = data.FindString("url");
    if (!url || url->empty())
      return std::move(callback).Run(JsonError("invalid-args"));
    if (data.FindBool("closed").value_or(false)) {
      if (auto cid = data.FindInt("closed_id"); cid && restore_) {
        const auto id = SessionID::FromSerializedValue(*cid);
        if (auto* archive = Archive::For(profile_))
          archive->ForgetClosedEntry(id);
        restore_->RemoveEntryById(id);
      }
      QueryHistory();
      return std::move(callback).Run(JsonOk());
    }
    if (auto* archive = Archive::For(profile_))
      archive->AttachHistory();
    auto* service = HistoryServiceFactory::GetForProfile(
        profile_, ServiceAccessType::EXPLICIT_ACCESS);
    if (service) {
      service->DeleteURLs({GURL(*url)});
      std::erase_if(history_rows_,
                    [&](const HistoryRow& r) { return r.url == *url; });
      Update();
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&Panel::QueryHistory, weak_.GetWeakPtr()));
    }
    return std::move(callback).Run(JsonOk());
  }

  if (action == "history.forget_site") {
    const auto* host = data.FindString("host");
    if (!host || host->empty())
      return std::move(callback).Run(JsonError("invalid-args"));
    const std::string scope = ResolveSiteScope(*host);
    if (scope.empty())
      return std::move(callback).Run(JsonError("invalid-args"));
    if (auto* archive = Archive::For(profile_))
      archive->ForgetSite(scope);
    auto* service = HistoryServiceFactory::GetForProfile(
        profile_, ServiceAccessType::EXPLICIT_ACCESS);
    if (!service)
      return std::move(callback).Run(JsonError("no-history"));
    history::QueryOptions options;
    options.max_count = 0;
    options.duplicate_policy = history::QueryOptions::REMOVE_ALL_DUPLICATES;
    service->QueryHistory(
        u"", options,
        base::BindOnce(
            [](base::WeakPtr<Panel> panel, std::string domain,
               CommandCallback done, history::QueryResults results) {
              if (!panel)
                return std::move(done).Run(JsonError("closed"));
              std::set<GURL> urls;
              for (const auto& row : results) {
                std::string h = base::ToLowerASCII(row.url().host());
                if (h == domain || h.ends_with("." + domain))
                  urls.insert(row.url());
              }
              const int removed_count = static_cast<int>(urls.size());
              auto finish = base::BindOnce(
                  [](base::WeakPtr<Panel> p, std::string dom, int removed,
                     CommandCallback cb, std::vector<bool> results) {
                    if (p)
                      p->QueryHistory();
                    if (std::ranges::contains(results, false))
                      return std::move(cb).Run(JsonError("forget-failed"));
                    std::move(cb).Run(JsonOk(
                        Dict().Set("removed", removed).Set("scope", dom)));
                  },
                  panel, domain, removed_count, std::move(done));
              auto barrier = base::BarrierCallback<bool>(2, std::move(finish));
              auto* svc = HistoryServiceFactory::GetForProfile(
                  panel->profile_, ServiceAccessType::EXPLICIT_ACCESS);
              if (svc && !urls.empty()) {
                // Non-null begin time satisfies HistoryService's DCHECK that
                // restrict_urls is not combined with DeletionTimeRange::AllTime.
                svc->ExpireHistoryBetween(
                    urls, std::nullopt, base::Time::Min(), base::Time::Max(),
                    /*user_initiated=*/true, base::BindOnce(barrier, true),
                    &panel->history_tracker_);
              } else {
                barrier.Run(urls.empty());
              }
              if (auto* remover = panel->profile_->GetBrowsingDataRemover()) {
                auto filter = content::BrowsingDataFilterBuilder::Create(
                    content::BrowsingDataFilterBuilder::Mode::kDelete);
                filter->AddRegisterableDomain(domain);
                auto* observer = new OneShotRemoverObserver(remover, barrier);
                remover->RemoveWithFilterAndReply(
                    base::Time(), base::Time::Max(),
                    content::BrowsingDataRemover::DATA_TYPE_COOKIES |
                        content::BrowsingDataRemover::DATA_TYPE_DOM_STORAGE |
                        content::BrowsingDataRemover::DATA_TYPE_CACHE,
                    content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB,
                    std::move(filter), observer);
              } else {
                barrier.Run(false);
              }
            },
            weak_.GetWeakPtr(), scope, std::move(callback)),
        &history_tracker_);
    return;
  }

  if (action == "history.clear") {
    const auto* range = data.FindString("range");
    if (!range)
      return std::move(callback).Run(JsonError("invalid-args"));
    const auto begin = RangeBegin(*range);
    if (!begin)
      return std::move(callback).Run(JsonError("invalid-range"));
    auto* service = HistoryServiceFactory::GetForProfile(
        profile_, ServiceAccessType::EXPLICIT_ACCESS);
    if (!service)
      return std::move(callback).Run(JsonError("no-history"));
    service->ExpireHistoryBetween(
        {}, std::nullopt, *begin, base::Time::Max(), /*user_initiated=*/true,
        base::BindOnce(
            [](base::WeakPtr<Panel> panel, CommandCallback done) {
              if (panel)
                panel->QueryHistory();
              std::move(done).Run(JsonOk());
            },
            weak_.GetWeakPtr(), std::move(callback)),
        &history_tracker_);
    return;
  }

  if (action == "history.open_legacy") {
    auto weak = weak_.GetWeakPtr();
    if (browser) {
      base::AutoReset<bool> keep(&keep_open_, true);
      NavigateTo(browser, GURL("chrome://history/"));
    }
    std::move(callback).Run(JsonOk());
    if (weak)
      weak->Dismiss();
    return;
  }

  if (action.starts_with("downloads.")) {
    if (action == "downloads.open_legacy") {
      auto weak = weak_.GetWeakPtr();
      if (browser) {
        base::AutoReset<bool> keep(&keep_open_, true);
        chrome::ExecuteCommand(browser, IDC_SHOW_DOWNLOADS);
      }
      std::move(callback).Run(JsonOk());
      if (weak)
        weak->Dismiss();
      return;
    }
    if (!download_manager_)
      return std::move(callback).Run(JsonError("no-download-manager"));
    if (action == "downloads.clear_all") {
      content::DownloadManager::DownloadVector all;
      download_manager_->GetAllDownloads(&all);
      for (download::DownloadItem* item : all) {
        if (item->GetState() != download::DownloadItem::IN_PROGRESS)
          item->Remove();
      }
      Update();
      return std::move(callback).Run(JsonOk());
    }
    if (action == "downloads.remove_many") {
      const auto* guids = data.FindList("guids");
      if (!guids || guids->empty())
        return std::move(callback).Run(JsonError("invalid-args"));
      for (const auto& val : *guids) {
        if (const auto* g = val.GetIfString()) {
          auto* item = download_manager_->GetDownloadByGuid(*g);
          // A running or paused download only stops when the person cancels it.
          if (item && item->GetState() != download::DownloadItem::IN_PROGRESS)
            item->Remove();
        }
      }
      Update();
      return std::move(callback).Run(JsonOk());
    }
    const auto* guid = data.FindString("guid");
    auto* item = guid ? download_manager_->GetDownloadByGuid(*guid) : nullptr;
    if (!item)
      return std::move(callback).Run(JsonError("no-such-download"));
    if (action == "downloads.pause") {
      item->Pause();
    } else if (action == "downloads.resume") {
      item->Resume(/*user_resume=*/true);
    } else if (action == "downloads.cancel") {
      item->Cancel(/*user_cancel=*/true);
    } else if (action == "downloads.open") {
      if (item->GetState() == download::DownloadItem::IN_PROGRESS)
        item->SetOpenWhenComplete(!item->GetOpenWhenComplete());
      else if (item->GetState() == download::DownloadItem::COMPLETE)
        item->OpenDownload();
    } else if (action == "downloads.show") {
      item->ShowDownloadInShell();
    } else if (action == "downloads.copy_link") {
      ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
      writer.WriteText(base::UTF8ToUTF16(item->GetURL().spec()));
    } else if (action == "downloads.remove") {
      item->Remove();
    } else if (action == "downloads.delete_file") {
      if (item->GetState() == download::DownloadItem::COMPLETE &&
          !item->GetFileExternallyRemoved()) {
        item->DeleteFile(base::BindOnce(
            [](base::WeakPtr<Panel> panel, std::string g, CommandCallback done,
               bool success) {
              if (!success) {
                if (panel)
                  panel->Update();
                std::move(done).Run(JsonError("delete-failed"));
                return;
              }
              if (panel && panel->download_manager_) {
                if (auto* d = panel->download_manager_->GetDownloadByGuid(g))
                  d->Remove();
                panel->Update();
              }
              std::move(done).Run(JsonOk());
            },
            weak_.GetWeakPtr(), *guid, std::move(callback)));
        return;
      }
      item->Remove();
    } else if (action == "downloads.discard") {
      DownloadItemModel model(item);
      DownloadCommands(model.GetWeakPtr())
          .ExecuteCommand(DownloadCommands::DISCARD);
    } else if (action == "downloads.retry") {
      if (auto* tracker = DownloadTracker::For(profile_)) {
        tracker->AcknowledgeItem(*guid);
      }
      const GURL url = item->GetURL();
      if (url.is_valid() && browser) {
        auto* web = browser->GetTabStripModel()->GetActiveWebContents();
        if (web) {
          constexpr auto annotation =
              net::DefineNetworkTrafficAnnotation("open_library_retry_download",
                                                  R"(
            semantics {
              sender: "Open Desktop Library"
              description: "Retries a user-initiated file download."
              trigger: "User clicks retry on a download entry in Library."
              data: "The original download URL."
              destination: OTHER
            }
            policy {
              cookies_allowed: YES
              cookies_store: "user"
              setting: "User-initiated action."
              policy_exception_justification: "Explicit user retry."
            })");
          auto params =
              content::DownloadRequestUtils::CreateDownloadForWebContentsMainFrame(
                  web, url, annotation);
          download_manager_->DownloadUrl(std::move(params));
        }
      }
    } else {
      return std::move(callback).Run(JsonError("unknown-download-action"));
    }
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "media.set_enabled") {
    prefs()->SetBoolean(kMediaEnabled,
                        data.FindBool("enabled").value_or(false));
    return std::move(callback).Run(JsonOk());
  }
  if (action == "media.rescan") {
    ScanMedia();
    return std::move(callback).Run(JsonOk());
  }
  if (action == "media.open" || action == "media.show") {
    const auto* path = data.FindString("path");
    if (!path || !scanned_media_paths_.contains(*path))
      return std::move(callback).Run(JsonError("no-such-media"));
    const base::FilePath fp = base::FilePath::FromUTF8Unsafe(*path);
    if (action == "media.open") {
      platform_util::OpenItem(profile_, fp, platform_util::OPEN_FILE,
                              base::DoNothing());
    } else {
      platform_util::ShowItemInFolder(profile_, fp);
    }
    return std::move(callback).Run(JsonOk());
  }

  if (action == "boosts.toggle") {
    const auto* domain = data.FindString("domain");
    const auto* id = data.FindString("id");
    if (!domain || !id)
      return std::move(callback).Run(JsonError("invalid-args"));
    auto state = boosts::GetState(profile_, *domain);
    const auto* active_id = state.FindString("active_id");
    const bool currently_active = active_id && *active_id == *id;
    boosts::UpdateParams params;
    params.domain = *domain;
    params.id = *id;
    params.active = !currently_active;
    if (!boosts::Update(profile_, params))
      return std::move(callback).Run(JsonError("no-such-boost"));
    boosts::ApplyToProfileTabs(profile_, *domain);
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "boosts.delete") {
    const auto* domain = data.FindString("domain");
    const auto* id = data.FindString("id");
    if (!domain || !id)
      return std::move(callback).Run(JsonError("invalid-args"));
    if (!boosts::Remove(profile_, *domain, *id))
      return std::move(callback).Run(JsonError("no-such-boost"));
    boosts::ApplyToProfileTabs(profile_, *domain);
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "boosts.edit") {
    const auto* domain = data.FindString("domain");
    const auto* id = data.FindString("id");
    if (!domain || !id || !browser)
      return std::move(callback).Run(JsonError("invalid-args"));
    const std::string target_domain = boosts::NormalizeDomain(*domain);
    if (target_domain.empty())
      return std::move(callback).Run(JsonError("invalid-domain"));
    // A pending navigation can still close Site Control on commit.
    auto ready = [&](tabs::TabInterface* tab) {
      auto* contents = tab->GetContents();
      return !contents->IsLoading() &&
             boosts::NormalizeDomain(contents->GetLastCommittedURL().host()) ==
                 target_domain;
    };
    tabs::TabInterface* matched = nullptr;
    auto* strip = browser->GetTabStripModel();
    if (auto* active = strip->GetActiveTab()) {
      if (ready(active))
        matched = active;
    }
    if (!matched) {
      for (auto* tab : *strip) {
        if (ready(tab)) {
          matched = tab;
          break;
        }
      }
    }
    const std::string boost_id = *id;
    auto weak = weak_.GetWeakPtr();
    if (matched) {
      {
        base::AutoReset<bool> keep(&keep_open_, true);
        ActivateInWindow(browser, matched);
      }
      auto* ctrl = site_control::SiteControlController::From(browser);
      bool opened = ctrl && ctrl->OpenBoostEditor(boost_id);
      std::move(callback).Run(
          opened ? JsonOk() : JsonError("editor-unavailable"));
      if (weak)
        weak->Dismiss();
      return;
    }
    NavigateParams params(browser, GURL("https://" + *domain + "/"),
                          ui::PAGE_TRANSITION_LINK);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    {
      base::AutoReset<bool> keep(&keep_open_, true);
      Navigate(&params);
    }
    auto* preview_contents = params.navigated_or_inserted_contents.get();
    if (!preview_contents)
      return std::move(callback).Run(JsonError("editor-unavailable"));
    new BoostEditCommitObserver(preview_contents, browser->GetWeakPtr(),
                                target_domain, boost_id);
    std::move(callback).Run(JsonOk());
    if (weak)
      weak->Dismiss();
    return;
  }

  if (action.starts_with("spaces.")) {
    if (!browser || browser->GetProfile() != profile_ ||
        !IsLibrarySection(profile_, "spaces"))
      return std::move(callback).Run(JsonError("no-browser"));
    auto& spaces = WindowSpaces::From(browser);
    if (action == "spaces.new" || action == "spaces.rename" ||
        action == "spaces.remove" || action == "spaces.move_tab" ||
        action == "spaces.reorder") {
      if (auto reason = SidebarRefusal(browser); !reason.empty())
        return std::move(callback).Run(JsonError(reason));
    }
    if (action == "spaces.activate") {
      const auto* id = data.FindString("id");
      auto* space = id ? spaces.Find(*id) : nullptr;
      if (!space || spaces.Locked(space->id))
        return std::move(callback).Run(JsonError("no-such-space"));
      auto weak = weak_.GetWeakPtr();
      {
        base::AutoReset<bool> keep(&keep_open_, true);
        RecordMove(browser->GetProfile(), kMoveSpace);
        ActivateSpace(browser, *space);
      }
      std::move(callback).Run(JsonOk());
      if (weak)
        weak->Dismiss();
      return;
    }
    if (action == "spaces.new") {
      auto* view = BrowserView::GetBrowserViewForBrowser(browser);
      auto weak = weak_.GetWeakPtr();
      std::move(callback).Run(JsonOk());
      if (weak)
        weak->Dismiss();
      Urlbar::Run(view, "new-space");
      return;
    }
    if (action == "spaces.rename") {
      const auto* id = data.FindString("id");
      const auto* name = data.FindString("name");
      auto* space = id ? spaces.Find(*id) : nullptr;
      if (!space || spaces.Locked(space->id) || !name ||
          !ValidSpace(*name, std::nullopt))
        return std::move(callback).Run(JsonError("invalid-space"));
      spaces.Rename(browser, *space, *name);
      Update();
      return std::move(callback).Run(JsonOk());
    }
    if (action == "spaces.remove") {
      const auto* id = data.FindString("id");
      if (!id || spaces.all().size() <= 1 || !spaces.Find(*id) ||
          spaces.Locked(*id))
        return std::move(callback).Run(JsonError("cannot-remove-space"));
      bool removed = false;
      {
        base::AutoReset<bool> keep(&keep_open_, true);
        removed = DeleteSpace(browser, *id);
      }
      Update();
      return std::move(callback).Run(
          removed ? JsonOk() : JsonError("close-vetoed"));
    }
    if (action == "spaces.activate_tab") {
      auto* tab = FindLibraryTab(data.FindString("tab_id"));
      if (!tab)
        return std::move(callback).Run(JsonError("no-such-tab"));
      auto weak = weak_.GetWeakPtr();
      {
        base::AutoReset<bool> keep(&keep_open_, true);
        ActivateInWindow(browser, tab);
      }
      std::move(callback).Run(JsonOk());
      if (weak)
        weak->Dismiss();
      return;
    }
    if (action == "spaces.close_tab") {
      auto* tab = FindLibraryTab(data.FindString("tab_id"));
      if (!tab)
        return std::move(callback).Run(JsonError("no-such-tab"));
      base::AutoReset<bool> keep(&keep_open_, true);
      CloseTab(tab);
      Update();
      return std::move(callback).Run(JsonOk());
    }
    if (action == "spaces.move_tab") {
      const auto* space_id = data.FindString("space_id");
      const auto* anchor_id = data.FindString("anchor_tab_id");
      const auto* folder_id = data.FindString("folder_id");
      const bool before = data.FindBool("before").value_or(false);
      auto* tab = FindLibraryTab(data.FindString("tab_id"));
      if (!tab || tab->IsSplit() || !space_id || !spaces.Find(*space_id) ||
          spaces.Locked(*space_id) ||
          (data.contains("anchor_tab_id") && !anchor_id) ||
          (data.contains("folder_id") && !folder_id)) {
        return std::move(callback).Run(JsonError("cannot-move-tab"));
      }
      const auto& moved = OpenTabData::From(tab);
      if (moved.kind() == TabKind::kEssential)
        return std::move(callback).Run(JsonError("cannot-move-tab"));
      MoveTarget target{.section = moved.kind(),
                        .space = *space_id,
                        .folder = folder_id ? *folder_id : "",
                        .before = before};
      if (!target.folder.empty())
        target.section = TabKind::kPinned;
      if (anchor_id) {
        auto* anchor = FindLibraryTab(anchor_id);
        if (!anchor || OpenTabData::From(anchor).kind() == TabKind::kEssential)
          return std::move(callback).Run(JsonError("cannot-move-tab"));
        target.neighbor = *anchor_id;
        target.section = OpenTabData::From(anchor).kind();
      }
      base::AutoReset<bool> keep(&keep_open_, true);
      // The Library can also show a tab of a window with its own Spaces.
      if (!MoveItems(tab->GetBrowserWindowInterface(), {OpenTabData::Id(tab)},
                     target)
               .empty())
        return std::move(callback).Run(JsonError("cannot-move-tab"));
      Update();
      return std::move(callback).Run(JsonOk());
    }
    if (action == "spaces.reorder") {
      const auto* id = data.FindString("id");
      const auto* target = data.FindString("target");
      const auto before = data.FindBool("before");
      if (!id || !target || !before || *id == *target || !spaces.Find(*id) ||
          !spaces.Find(*target) || spaces.Locked(*id) ||
          spaces.Locked(*target)) {
        return std::move(callback).Run(JsonError("cannot-reorder-space"));
      }
      std::vector<std::string> ids;
      for (const auto& space : spaces.all()) {
        if (space.id == *target && *before)
          ids.push_back(*id);
        if (space.id != *id)
          ids.push_back(space.id);
        if (space.id == *target && !*before)
          ids.push_back(*id);
      }
      spaces.ReorderSpaces(browser, ids);
      Update();
      return std::move(callback).Run(JsonOk());
    }
  }

  if (action == "routing.save_rule") {
    const auto* ref = data.FindString("reference");
    const auto* open_in = data.FindString("open_in");
    const auto* match_type = data.FindString("match_type");
    const auto* container = data.FindString("container");
    if (!ref || !open_in || !match_type ||
        (data.contains("container") && !container) ||
        !space_routing::IsValidMatchType(*match_type))
      return std::move(callback).Run(JsonError("invalid-rule"));
    std::string trimmed;
    base::TrimWhitespaceASCII(*ref, base::TRIM_ALL, &trimmed);
    if (trimmed.empty())
      return std::move(callback).Run(JsonError("empty-reference"));

    if ((*open_in != space_routing::kDefaultExternalRoute &&
         *open_in != space_routing::kMostRecentSpaceRoute &&
         (!browser || !WindowSpaces::From(browser).Find(*open_in))) ||
        (container && !container->empty() && !HasContainer(profile_, *container)))
      return std::move(callback).Run(JsonError("missing-destination"));

    auto cfg = space_routing::LoadRules(profile_);
    space_routing::RouteRule replacement{
        "", trimmed, *open_in, *match_type, container ? *container : ""};
    // A preference update can replace the rule while the editor is open.
    // Only a new draft omits both the ID and the original snapshot.
    if (data.contains("id") || data.contains("original")) {
      const auto* id = data.FindString("id");
      const auto* original = data.FindDict("original");
      if (!id || id->empty() || !original)
        return std::move(callback).Run(JsonError("invalid-rule"));
      auto it = std::ranges::find(cfg.rules, *id, &space_routing::RouteRule::id);
      if (it == cfg.rules.end())
        return std::move(callback).Run(JsonError("missing-rule"));
      const auto current = Dict()
                               .Set("id", it->id)
                               .Set("reference", it->reference)
                               .Set("open_in", it->open_in)
                               .Set("match_type", it->match_type)
                               .Set("container", it->container);
      if (*original != current)
        return std::move(callback).Run(JsonError("stale-rule"));
      replacement.id = *id;
      *it = std::move(replacement);
    } else {
      cfg.rules.push_back(std::move(replacement));
    }
    space_routing::SaveRules(profile_, std::move(cfg.rules),
                             cfg.default_external);
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "routing.delete_rule") {
    const auto* id = data.FindString("id");
    if (!id || id->empty())
      return std::move(callback).Run(JsonError("invalid-args"));
    auto cfg = space_routing::LoadRules(profile_);
    std::erase_if(cfg.rules,
                  [&](const space_routing::RouteRule& r) { return r.id == *id; });
    space_routing::SaveRules(profile_, std::move(cfg.rules),
                             cfg.default_external);
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "routing.set_default_external") {
    const auto* target = data.FindString("target");
    if (!target || target->empty())
      return std::move(callback).Run(JsonError("invalid-args"));
    auto cfg = space_routing::LoadRules(profile_);
    space_routing::SaveRules(profile_, std::move(cfg.rules), *target);
    Update();
    return std::move(callback).Run(JsonOk());
  }

  std::move(callback).Run(JsonError("unknown-library-action"));
}

void Panel::HandleSettingsCommand(const std::string& action,
                                  const Dict& data,
                                  CommandCallback callback) {
  if (action == "settings.set_pref") {
    const auto* key = data.FindString("key");
    const auto* val = data.Find("value");
    if (!key || !val)
      return std::move(callback).Run(JsonError("invalid-args"));

    if (*key == "update_automatic" && val->is_bool()) {
      updates::SetAutomatic(val->GetBool());
    } else if (*key == "restore_session" && val->is_bool()) {
      if (SessionStartupPref::TypeIsManaged(prefs()))
        return std::move(callback).Run(JsonError("managed-by-policy"));
      prefs()->SetInteger(prefs::kRestoreOnStartup,
                          val->GetBool() ? SessionStartupPref::kPrefValueLast
                                         : SessionStartupPref::kPrefValueNewTab);
    } else if (*key == "continue_where_left_off" && val->is_bool()) {
      prefs()->SetBoolean("open.spaces.continue_where_left_off", val->GetBool());
    } else if (*key == "check_default_browser" && val->is_bool()) {
      prefs()->SetBoolean("open.check_default_browser", val->GetBool());
    } else if (*key == "news_after_update" && val->is_bool()) {
      prefs()->SetBoolean(kNewsPref, val->GetBool());
    } else if (*key == "warn_on_quit" && val->is_bool()) {
      prefs()->SetBoolean("open.warn_on_quit_shortcut", val->GetBool());
    } else if (*key == "adblock" && val->is_bool()) {
      prefs()->SetBoolean(adblock::kEnabled, val->GetBool());
    } else if (*key == "library_enabled" && val->is_bool()) {
      prefs()->SetBoolean("open.library.enabled", val->GetBool());
    } else if (*key == "download_prompt" && val->is_bool()) {
      if (IsPrefLocked(prefs(), prefs::kPromptForDownload))
        return std::move(callback).Run(JsonError("managed-by-policy"));
      prefs()->SetBoolean(prefs::kPromptForDownload, val->GetBool());
    } else if (*key == "download_dir" && val->is_string()) {
      if (IsPrefLocked(prefs(), prefs::kDownloadDefaultDirectory))
        return std::move(callback).Run(JsonError("managed-by-policy"));
      const base::FilePath dir =
          base::FilePath::FromUTF8Unsafe(val->GetString());
      if (dir.empty())
        return std::move(callback).Run(JsonError("invalid-value"));
      prefs()->SetFilePath(prefs::kDownloadDefaultDirectory, dir);
      prefs()->SetFilePath(prefs::kSaveFileDefaultDirectory, dir);
    } else if (*key == "sync_normal_tabs" && val->is_bool()) {
      prefs()->SetBoolean("open.device_sync.normal_tabs", val->GetBool());
    } else if (*key == "sidebar_on_right" && val->is_bool()) {
      prefs()->SetBoolean(kRight, val->GetBool());
    } else if (*key == "compact" && val->is_bool()) {
      prefs()->SetBoolean("open.compact", val->GetBool());
    } else if (*key == "compact_flash" && val->is_bool()) {
      prefs()->SetBoolean("open.compact.flash", val->GetBool());
    } else if (*key == "show_newtab_vertical" && val->is_bool()) {
      prefs()->SetBoolean("open.tabs.show_newtab_vertical", val->GetBool());
    } else if (*key == "show_newtab_button_top" && val->is_bool()) {
      prefs()->SetBoolean("open.view.show_newtab_button_top", val->GetBool());
    } else if (*key == "replace_newtab" && val->is_bool()) {
      prefs()->SetBoolean("open.urlbar.replace_newtab", val->GetBool());
    } else if (*key == "open_pinned_in_new_tab" && val->is_bool()) {
      prefs()->SetBoolean("open.urlbar.open_pinned_in_new_tab", val->GetBool());
    } else if (*key == "select_recently_used" && val->is_bool()) {
      prefs()->SetBoolean("open.tabs.select_recently_used_on_close",
                          val->GetBool());
    } else if (*key == "rename_tabs" && val->is_bool()) {
      prefs()->SetBoolean("open.tabs.rename_tabs", val->GetBool());
    } else if (*key == "archive_hours" && val->is_int()) {
      if (!std::ranges::contains(kArchiveHours, val->GetInt()))
        return std::move(callback).Run(JsonError("invalid-value"));
      prefs()->SetInteger(kArchiveHoursPref, val->GetInt());
    } else if (*key == "separate_essentials" && val->is_bool()) {
      prefs()->SetBoolean("open.spaces.separate_essentials", val->GetBool());
    } else if (*key == "wrap_around" && val->is_bool()) {
      prefs()->SetBoolean("open.spaces.wrap_around", val->GetBool());
    } else if (*key == "pinned_close_behavior" && val->is_string()) {
      const auto& v = val->GetString();
      if (!ValidPinnedCloseBehavior(v))
        return std::move(callback).Run(JsonError("invalid-value"));
      prefs()->SetString("open.pinned.close_behavior", v);
    } else if (*key == "integrations_enabled" && val->is_bool()) {
      prefs()->SetBoolean("open.integrations.enabled", val->GetBool());
    } else if (*key == "calendar_enabled" && val->is_bool()) {
      const bool enable = val->GetBool();
      prefs()->SetBoolean("open.integrations.google_calendar.enabled", enable);
      if (enable) {
        prefs()->SetBoolean("open.integrations.enabled", true);
        prefs()->SetBoolean("open.integrations.google_calendar.prompted", true);
      }
    } else if (*key == "calendar_reminder_minutes" && val->is_int()) {
      const int mins = val->GetInt();
      if (mins != 0 && mins != 1 && mins != 5 && mins != 10)
        return std::move(callback).Run(JsonError("invalid-value"));
      prefs()->SetInteger("open.integrations.google_calendar.reminder_minutes",
                          mins);
    } else if (*key == "github_enabled" && val->is_bool()) {
      const bool enable = val->GetBool();
      prefs()->SetBoolean("open.integrations.github.enabled", enable);
      if (enable) {
        prefs()->SetBoolean("open.integrations.github.prompted", true);
      }
    } else if (*key == "default_external_route" && val->is_string()) {
      auto cfg = space_routing::LoadRules(profile_);
      space_routing::SaveRules(profile_, std::move(cfg.rules), val->GetString());
    } else if (*key == "glance_modifier" && val->is_string()) {
      const auto& v = val->GetString();
      if (v != "ctrl" && v != "alt" && v != "meta" && v != "none")
        return std::move(callback).Run(JsonError("invalid-value"));
      prefs()->SetString(kGlanceModifier, v);
    } else if (*key == "peek_other_sites" && val->is_bool()) {
      prefs()->SetBoolean(kPeekOtherSites, val->GetBool());
    } else if (*key == "peek_shift_click" && val->is_bool()) {
      prefs()->SetBoolean(kPeekShiftClick, val->GetBool());
    } else if (*key == "search_suggest_enabled" && val->is_bool()) {
      if (IsPrefLocked(prefs(), prefs::kSearchSuggestEnabled))
        return std::move(callback).Run(JsonError("managed-by-policy"));
      prefs()->SetBoolean(prefs::kSearchSuggestEnabled, val->GetBool());
    } else if (*key == "site_search_enabled" && val->is_bool()) {
      prefs()->SetBoolean("open.urlbar.site_search", val->GetBool());
    } else if (*key == "window_drag_enabled" && val->is_bool()) {
      prefs()->SetBoolean("open.window_drag.enabled", val->GetBool());
    } else if (*key == "loading_indicator" && val->is_bool()) {
      prefs()->SetBoolean("open.view.enable_loading_indicator", val->GetBool());
    } else if (*key == "gpc_enabled" && val->is_bool()) {
      prefs()->SetBoolean(universal_optout::prefs::kUniversalOptOutEnabled,
                          val->GetBool());
    } else if (*key == "protected_media_enabled" && val->is_bool()) {
      protected_media::SetEnabled(val->GetBool());
    } else if (*key == "auto_pip" && val->is_bool()) {
      prefs()->SetBoolean(media_controls::kAutoPipEnabledPref, val->GetBool());
    } else if (*key == "recommended_perf" && val->is_bool()) {
      SetRecommended(val->GetBool());
    } else if (*key == "hw_accel_enabled" && val->is_bool()) {
      if (!prefs()->GetBoolean(kRecommended)) {
        g_browser_process->local_state()->SetBoolean(
            prefs::kHardwareAccelerationModeEnabled, val->GetBool());
      }
    } else if (*key == "app_locale" && val->is_string()) {
#if !BUILDFLAG(IS_WIN)
      return std::move(callback).Run(JsonError("unsupported-on-platform"));
#else
      if (IsPrefLocked(g_browser_process->local_state(),
                       language::prefs::kApplicationLocale)) {
        return std::move(callback).Run(JsonError("managed-by-policy"));
      }
      g_browser_process->local_state()->SetString(
          language::prefs::kApplicationLocale, val->GetString());
#endif
    } else if (*key == "spellcheck_enabled" && val->is_bool()) {
      if (IsPrefLocked(prefs(), spellcheck::prefs::kSpellCheckEnable))
        return std::move(callback).Run(JsonError("managed-by-policy"));
#if !BUILDFLAG(IS_MAC)
      const auto lang_infos = GetSupportedLanguageInfoList(
          g_browser_process->GetApplicationLocale());
      base::flat_set<std::string> supported_codes;
      for (const auto& info : lang_infos)
        supported_codes.insert(info.code);
      const base::flat_set<std::string> hunspell(
          spellcheck::SpellCheckLanguages());
      const auto sc_codes = CollectSpellcheckLanguageCodes(
          ReadSupportedPreferredLanguageCodes(prefs(), supported_codes),
          hunspell);
      if (val->GetBool() && sc_codes.empty())
        return std::move(callback).Run(JsonError("no-supported-languages"));
      prefs()->SetBoolean(spellcheck::prefs::kSpellCheckEnable, val->GetBool());
      SyncSingleSpellcheckDictionary(sc_codes, val->GetBool());
#else
      prefs()->SetBoolean(spellcheck::prefs::kSpellCheckEnable, val->GetBool());
#endif
    } else {
      return std::move(callback).Run(JsonError("unknown-pref"));
    }
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.downloads.choose_dir") {
    if (IsPrefLocked(prefs(), prefs::kDownloadDefaultDirectory) ||
        !IsFileSelectionAllowed(prefs())) {
      return std::move(callback).Run(JsonError("managed-by-policy"));
    }
    SelectDownloadFolder();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.languages.add") {
    if (IsPrefLocked(prefs(), language::prefs::kSelectedLanguages) ||
        IsPrefLocked(prefs(), language::prefs::kAcceptLanguages)) {
      return std::move(callback).Run(JsonError("managed-by-policy"));
    }
    std::vector<std::string> codes;
    if (const auto* list = data.FindList("codes")) {
      for (const auto& entry : *list) {
        if (entry.is_string() && !entry.GetString().empty())
          codes.push_back(entry.GetString());
      }
    } else if (const auto* single = data.FindString("code");
               single && !single->empty()) {
      codes.push_back(*single);
    }
    if (codes.empty())
      return std::move(callback).Run(JsonError("invalid-args"));
    const auto lang_infos = GetSupportedLanguageInfoList(
        g_browser_process->GetApplicationLocale());
    base::flat_set<std::string> supported_codes;
    for (const auto& info : lang_infos)
      supported_codes.insert(info.code);
    auto translate_prefs = ChromeTranslateClient::CreateTranslatePrefs(prefs());
    bool added_any = false;
    for (const auto& code : codes) {
      if (!supported_codes.contains(code))
        continue;
      if (auto parsed =
              base::i18n::LanguageTagConverter::GetInstance().FromString(
                  code)) {
        translate_prefs->AddToLanguageList(*parsed, /*force_blocked=*/false);
        added_any = true;
      }
    }
    if (!added_any)
      return std::move(callback).Run(JsonError("invalid-language"));
#if !BUILDFLAG(IS_MAC)
    const base::flat_set<std::string> hunspell(
        spellcheck::SpellCheckLanguages());
    const auto sc_codes = CollectSpellcheckLanguageCodes(
        ReadSupportedPreferredLanguageCodes(prefs(), supported_codes),
        hunspell);
    if (prefs()->GetBoolean(spellcheck::prefs::kSpellCheckEnable))
      SyncSingleSpellcheckDictionary(sc_codes, true);
#endif
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.languages.remove") {
    const auto* code = data.FindString("code");
    if (!code || code->empty())
      return std::move(callback).Run(JsonError("invalid-args"));
    if (IsPrefLocked(prefs(), language::prefs::kSelectedLanguages) ||
        IsPrefLocked(prefs(), language::prefs::kAcceptLanguages)) {
      return std::move(callback).Run(JsonError("managed-by-policy"));
    }
    if (StringListPrefSet(prefs(), language::prefs::kForcedLanguages)
            .contains(*code)) {
      return std::move(callback).Run(JsonError("managed-by-policy"));
    }
    const auto lang_infos = GetSupportedLanguageInfoList(
        g_browser_process->GetApplicationLocale());
    base::flat_set<std::string> supported_codes;
    for (const auto& info : lang_infos)
      supported_codes.insert(info.code);
    const auto supported_preferred =
        ReadSupportedPreferredLanguageCodes(prefs(), supported_codes);
    if (!std::ranges::contains(supported_preferred, *code))
      return std::move(callback).Run(JsonError("invalid-language"));
    if (supported_preferred.size() <= 1)
      return std::move(callback).Run(JsonError("last-language"));
    auto parsed =
        base::i18n::LanguageTagConverter::GetInstance().FromString(*code);
    if (!parsed)
      return std::move(callback).Run(JsonError("invalid-language"));
    auto translate_prefs = ChromeTranslateClient::CreateTranslatePrefs(prefs());
    translate_prefs->RemoveFromLanguageList(*parsed);
    if (!IsPrefLocked(prefs(), spellcheck::prefs::kSpellCheckDictionaries)) {
      ScopedListPrefUpdate update(prefs(),
                                  spellcheck::prefs::kSpellCheckDictionaries);
      update->EraseValue(base::Value(*code));
    }
#if !BUILDFLAG(IS_MAC)
    const base::flat_set<std::string> hunspell(
        spellcheck::SpellCheckLanguages());
    const auto sc_codes = CollectSpellcheckLanguageCodes(
        ReadSupportedPreferredLanguageCodes(prefs(), supported_codes),
        hunspell);
    if (sc_codes.empty()) {
      if (!IsPrefLocked(prefs(), spellcheck::prefs::kSpellCheckEnable))
        prefs()->SetBoolean(spellcheck::prefs::kSpellCheckEnable, false);
    } else if (prefs()->GetBoolean(spellcheck::prefs::kSpellCheckEnable)) {
      SyncSingleSpellcheckDictionary(sc_codes, true);
    }
#endif
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.languages.move") {
    const auto* code = data.FindString("code");
    const auto* dir = data.FindString("direction");
    if (!code || code->empty() || !dir)
      return std::move(callback).Run(JsonError("invalid-args"));
    if (IsPrefLocked(prefs(), language::prefs::kSelectedLanguages) ||
        IsPrefLocked(prefs(), language::prefs::kAcceptLanguages)) {
      return std::move(callback).Run(JsonError("managed-by-policy"));
    }
    const auto forced_langs =
        StringListPrefSet(prefs(), language::prefs::kForcedLanguages);
    if (forced_langs.contains(*code))
      return std::move(callback).Run(JsonError("managed-by-policy"));
    auto where = translate::TranslatePrefs::kNone;
    if (*dir == "up")
      where = translate::TranslatePrefs::kUp;
    else if (*dir == "down")
      where = translate::TranslatePrefs::kDown;
    else if (*dir == "top")
      where = translate::TranslatePrefs::kTop;
    else
      return std::move(callback).Run(JsonError("invalid-direction"));
    const auto lang_infos = GetSupportedLanguageInfoList(
        g_browser_process->GetApplicationLocale());
    base::flat_set<std::string> supported_codes;
    std::vector<std::string> supported_vec;
    supported_vec.reserve(lang_infos.size());
    for (const auto& info : lang_infos) {
      supported_codes.insert(info.code);
      supported_vec.push_back(info.code);
    }
    std::vector<std::string> movable;
    for (const std::string& lang :
         ReadSupportedPreferredLanguageCodes(prefs(), supported_codes)) {
      if (!forced_langs.contains(lang))
        movable.push_back(lang);
    }
    const auto it = std::ranges::find(movable, *code);
    if (it == movable.end())
      return std::move(callback).Run(JsonError("invalid-language"));
    const size_t pos = static_cast<size_t>(it - movable.begin());
    if ((where == translate::TranslatePrefs::kUp ||
         where == translate::TranslatePrefs::kTop) &&
        pos == 0) {
      return std::move(callback).Run(JsonError("out-of-range"));
    }
    if (where == translate::TranslatePrefs::kDown && pos + 1 >= movable.size())
      return std::move(callback).Run(JsonError("out-of-range"));
    auto translate_prefs = ChromeTranslateClient::CreateTranslatePrefs(prefs());
    translate_prefs->RearrangeLanguage(*code, where, /*offset=*/1,
                                       supported_vec);
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.languages.set_spellcheck") {
#if BUILDFLAG(IS_MAC)
    return std::move(callback).Run(JsonError("unsupported-on-mac"));
#else
    const auto* code = data.FindString("code");
    const auto enabled = data.FindBool("enabled");
    if (!code || code->empty() || !enabled)
      return std::move(callback).Run(JsonError("invalid-args"));
    if (IsPrefLocked(prefs(), spellcheck::prefs::kSpellCheckDictionaries) ||
        StringListPrefSet(prefs(),
                          spellcheck::prefs::kSpellCheckForcedDictionaries)
            .contains(*code) ||
        StringListPrefSet(prefs(),
                          spellcheck::prefs::kSpellCheckBlocklistedDictionaries)
            .contains(*code)) {
      return std::move(callback).Run(JsonError("managed-by-policy"));
    }
    const base::flat_set<std::string> hunspell(
        spellcheck::SpellCheckLanguages());
    if (*enabled && !IsSpellcheckLanguageSupported(*code, hunspell))
      return std::move(callback).Run(JsonError("unsupported-language"));
    {
      ScopedListPrefUpdate update(prefs(),
                                  spellcheck::prefs::kSpellCheckDictionaries);
      update->EraseValue(base::Value(*code));
      if (*enabled)
        update->Append(*code);
    }
    Update();
    return std::move(callback).Run(JsonOk());
#endif
  }

  if (action == "settings.retry_protected_media") {
    protected_media::Retry();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.agents.level") {
    const auto* id = data.FindString("id");
    const auto* level = data.FindString("level");
    if (!id || !level || !agents::SetLevel(profile_, *id, *level))
      return std::move(callback).Run(JsonError("invalid-args"));
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.agents.remove") {
    const auto* id = data.FindString("id");
    if (!id)
      return std::move(callback).Run(JsonError("invalid-args"));
    agents::Remove(profile_, *id);
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.agents.ask") {
    agents::AskAgain(profile_);
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.set_default_browser") {
    base::MakeRefCounted<shell_integration::DefaultBrowserWorker>()
        ->StartSetAsDefault(base::BindOnce(
            [](base::WeakPtr<Panel> panel,
               shell_integration::DefaultWebClientState state) {
              if (panel) {
                panel->is_default_browser_ =
                    state == shell_integration::IS_DEFAULT;
                panel->Update();
              }
            },
            weak_.GetWeakPtr()));
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.containers.create") {
    const auto* name = data.FindString("name");
    const auto* color = data.FindString("color");
    const auto* icon = data.FindString("icon");
    if (!name)
      return std::move(callback).Run(JsonError("invalid-args"));
    std::string id =
        CreateContainer(profile_, *name, color ? *color : "blue",
                        icon ? *icon : "fingerprint");
    if (id.empty())
      return std::move(callback).Run(JsonError("empty-name"));
    Update();
    return std::move(callback).Run(JsonOk(Dict().Set("id", id)));
  }

  if (action == "settings.containers.update") {
    const auto* id = data.FindString("id");
    const auto* name = data.FindString("name");
    const auto* color = data.FindString("color");
    const auto* icon = data.FindString("icon");
    if (!id || !name ||
        !UpdateContainer(profile_, *id, *name, color ? *color : "blue",
                         icon ? *icon : "fingerprint"))
      return std::move(callback).Run(JsonError("invalid-container"));
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.containers.delete") {
    const auto* id = data.FindString("id");
    if (!id || !HasContainer(profile_, *id))
      return std::move(callback).Run(JsonError("no-such-container"));
    // Only the last prompt from this panel can authorize closing these tabs.
    // Compare identities even when a replacement leaves the count unchanged.
    auto pending = std::exchange(pending_deletion_, std::nullopt);
    const auto* token = data.FindString("confirmation");
    const auto* pins = data.FindString("pins");
    if (pins && *pins != "remove" && *pins != "keep")
      return std::move(callback).Run(JsonError("invalid-pins"));
    const int pinned = CountContainerPins(profile_, *id);
    auto* store = SidebarStore::For(profile_);
    if (pinned && store && !store->Refusal().empty())
      return std::move(callback).Run(JsonError(store->Refusal()));
    auto tabs = ContainerTabIds(profile_, *id);
    const bool matches = token && pending && pending->id == *id &&
                         pending->token == *token && pending->tab_ids == tabs;
    const bool confirming = token || data.FindBool("confirmed").value_or(false);
    // The user decides about the pins. Nothing removes them by default.
    if ((!matches && (confirming || !tabs.empty())) || (pinned && !pins)) {
      pending_deletion_ = ContainerDeletion{
          *id, base::Uuid::GenerateRandomV4().AsLowercaseString(),
          std::move(tabs)};
      const int count = static_cast<int>(pending_deletion_->tab_ids.size());
      Update();
      return std::move(callback).Run(
          base::WriteJson(Dict()
                              .Set("ok", false)
                              .Set("error", "confirm-required")
                              .Set("tab_count", count)
                              .Set("pinned_count", pinned)
                              .Set("confirmation", pending_deletion_->token))
              .value());
    }
    if (!(pins && *pins == "keep" ? DeleteContainerAndKeepPins(profile_, *id)
                                   : DeleteContainer(profile_, *id))) {
      Update();
      return std::move(callback).Run(JsonError("close-vetoed"));
    }
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.containers.reorder") {
    const auto* list = data.FindList("order");
    if (!list)
      return std::move(callback).Run(JsonError("invalid-args"));
    std::vector<std::string> ids;
    for (const auto& item : *list) {
      if (item.is_string())
        ids.push_back(item.GetString());
    }
    ReorderContainers(profile_, ids);
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action.starts_with("settings.search.")) {
    auto* service = TemplateURLServiceFactory::GetForProfile(profile_);
    if (!service)
      return std::move(callback).Run(JsonError("no-search-service"));
    if (action == "settings.search.set_default") {
      const auto* id = data.FindString("id");
      for (TemplateURL* engine : service->GetTemplateURLs()) {
        if (id && engine->sync_guid() == *id) {
          service->SetIsActiveTemplateURL(engine, true);
          service->SetUserSelectedDefaultSearchProvider(engine);
          Update();
          return std::move(callback).Run(JsonOk());
        }
      }
      return std::move(callback).Run(JsonError("no-such-engine"));
    }
    if (action == "settings.search.set_active") {
      const auto* id = data.FindString("id");
      const auto active = data.FindBool("active");
      if (!id || !active)
        return std::move(callback).Run(JsonError("invalid-args"));
      for (TemplateURL* engine : service->GetTemplateURLs()) {
        if (engine->sync_guid() == *id) {
          if (!*active && engine == service->GetDefaultSearchProvider())
            return std::move(callback).Run(JsonError("cannot-disable-default"));
          service->SetIsActiveTemplateURL(engine, *active);
          Update();
          return std::move(callback).Run(JsonOk());
        }
      }
      return std::move(callback).Run(JsonError("no-such-engine"));
    }
    if (action == "settings.search.set_keyword") {
      const auto* id = data.FindString("id");
      const auto* kw = data.FindString("keyword");
      if (!id || !kw)
        return std::move(callback).Run(JsonError("invalid-args"));
      std::string trimmed;
      base::TrimWhitespaceASCII(*kw, base::TRIM_ALL, &trimmed);
      std::u16string kw16 = base::UTF8ToUTF16(trimmed);
      const auto& cleared = prefs()->GetDict("open.search.cleared_aliases");
      TemplateURL* target = nullptr;
      for (TemplateURL* engine : service->GetTemplateURLs()) {
        if (engine->sync_guid() == *id) {
          target = engine;
        } else if (!kw16.empty() && !cleared.contains(engine->sync_guid()) &&
                   engine->keyword() == kw16) {
          return std::move(callback).Run(JsonError("duplicate-keyword"));
        }
      }
      if (!target)
        return std::move(callback).Run(JsonError("no-such-engine"));
      if (kw16.empty()) {
        {
          ScopedDictPrefUpdate update(prefs(), "open.search.cleared_aliases");
          update->Set(target->sync_guid(), true);
        }
        service->ResetTemplateURL(
            target, target->short_name(),
            base::UTF8ToUTF16("__open_no_alias_" + target->sync_guid()),
            target->url());
      } else {
        {
          ScopedDictPrefUpdate update(prefs(), "open.search.cleared_aliases");
          update->Remove(target->sync_guid());
        }
        service->ResetTemplateURL(target, target->short_name(), kw16,
                                  target->url());
      }
      Update();
      return std::move(callback).Run(JsonOk());
    }
    if (action == "settings.search.add") {
      const auto* name = data.FindString("name");
      const auto* kw = data.FindString("keyword");
      const auto* url = data.FindString("url");
      if (!name || !kw || !url || name->empty() || kw->empty() ||
          url->find("%s") == std::string::npos)
        return std::move(callback).Run(JsonError("invalid-engine"));
      TemplateURLData turl;
      turl.SetShortName(base::UTF8ToUTF16(*name));
      turl.SetKeyword(base::UTF8ToUTF16(*kw));
      std::string replaced = *url;
      base::ReplaceFirstSubstringAfterOffset(&replaced, 0, "%s",
                                             "{searchTerms}");
      turl.SetURL(replaced);
      service->Add(std::make_unique<TemplateURL>(turl));
      Update();
      return std::move(callback).Run(JsonOk());
    }
    if (action == "settings.search.remove") {
      const auto* id = data.FindString("id");
      for (TemplateURL* engine : service->GetTemplateURLs()) {
        if (id && engine->sync_guid() == *id && engine->prepopulate_id() == 0 &&
            engine != service->GetDefaultSearchProvider()) {
          service->Remove(engine);
          Update();
          return std::move(callback).Run(JsonOk());
        }
      }
      return std::move(callback).Run(JsonError("cannot-remove"));
    }
  }

  if (action == "settings.shortcuts.confirm" ||
      action == "settings.shortcuts.cancel") {
    const auto* token = data.FindString("confirmation");
    if (!token || !pending_shortcut_ || pending_shortcut_->token != *token)
      return std::move(callback).Run(JsonError("stale-confirmation"));
    auto pending = std::exchange(pending_shortcut_, std::nullopt);
    if (action == "settings.shortcuts.confirm") {
      CommitShortcutEdit(profile_, pending->edit);
      Update();
    }
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.shortcuts.bind" ||
      action == "settings.shortcuts.reset") {
    pending_shortcut_.reset();
    const auto* act = data.FindString("action");
    if (!act)
      return std::move(callback).Run(JsonError("invalid-args"));
    std::optional<int> code;
    int modifiers = 0;
    if (action == "settings.shortcuts.bind") {
      const auto* key = data.FindString("key");
      if (!key)
        return std::move(callback).Run(JsonError("invalid-args"));
      code = ParseShortcutKey(*key);
      modifiers = ParseShortcutModifiers(
          data.FindBool("ctrl").value_or(false),
          data.FindBool("alt").value_or(false),
          data.FindBool("shift").value_or(false),
          data.FindBool("meta").value_or(false));
    }
    auto edit = PrepareShortcutEdit(profile_, *act, code, modifiers);
    if (!edit)
      return std::move(callback).Run(JsonError(edit.error()));
    if (!edit->conflicts.empty()) {
      List conflicts;
      for (const auto& other : edit->conflicts) {
        conflicts.Append(Dict()
                             .Set("action", other.action)
                             .Set("title", other.title)
                             .Set("chord", other.Chord(true)));
      }
      pending_shortcut_ = ShortcutConfirmation{
          base::Uuid::GenerateRandomV4().AsLowercaseString(), std::move(*edit)};
      return std::move(callback).Run(
          base::WriteJson(Dict()
                              .Set("ok", false)
                              .Set("error", "conflict")
                              .Set("confirmation", pending_shortcut_->token)
                              .Set("title", pending_shortcut_->edit.target.title)
                              .Set("conflicts", std::move(conflicts)))
              .value());
    }
    CommitShortcutEdit(profile_, *edit);
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.shortcuts.clear") {
    const auto* act = data.FindString("action");
    if (!act || !ClearShortcutBinding(profile_, *act))
      return std::move(callback).Run(JsonError("cannot-clear"));
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.shortcuts.reset_all") {
    ResetAllShortcuts(profile_);
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.shortcuts.set_conflict") {
    const auto* act = data.FindString("action");
    const auto* policy = data.FindString("policy");
    if (!act || !policy ||
        SetShortcutConflict(profile_, *act, *policy) != ShortcutPrefError::kOk)
      return std::move(callback).Run(JsonError("invalid-conflict"));
    Update();
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.open_url") {
    const auto* url = data.FindString("url");
    if (!url || !GURL(*url).SchemeIs("chrome"))
      return std::move(callback).Run(JsonError("invalid-url"));
    auto* target = DialogTarget(profile_);
    if (!target)
      return std::move(callback).Run(JsonError("no-browser"));
    Dismiss();
    NavigateTo(target, GURL(*url));
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.open_space_routing") {
    if (auto* target = DialogTarget(profile_)) {
      Dismiss();
      GetPanels(target)->ToggleLibrary("space-routing");
    }
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.open_import") {
    if (auto* target = DialogTarget(profile_)) {
      Dismiss();
      target->GetWindow()->Activate();
      GetPanels(target)->ShowImport();
    }
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.open_little") {
    if (auto* target = DialogTarget(profile_)) {
      auto* tab = target->GetTabStripModel()->GetActiveTab();
      OpenLittleWindow(profile_, GURL(),
                       tab ? OpenTabData::From(tab).container() : "");
    }
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.start_drag") {
    if (auto* widget = GetWidget();
        widget && !base::CommandLine::ForCurrentProcess()->HasSwitch(
                      "automation-socket")) {
      const int ox = data.FindInt("offset_x").value_or(0);
      const int oy = data.FindInt("offset_y").value_or(0);
      widget->RunMoveLoop(gfx::Vector2d(ox, oy),
                          views::Widget::MoveLoopSource::kMouse,
                          views::Widget::MoveLoopEscapeBehavior::kDontHide);
    }
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.release_notes") {
    // The address comes from the update feed.
    const GURL notes(updates::GetStatus().notes_url);
    if (auto* target = DialogTarget(profile_)) {
      if (notes.SchemeIsHTTPOrHTTPS())
        NavigateTo(target, notes);
      else
        ShowNews(target);
    }
    return std::move(callback).Run(JsonOk());
  }

  if (action == "settings.open_about") {
    if (auto* target = DialogTarget(profile_)) {
      if (auto* panels = GetPanels(target))
        panels->Show("about");
    }
    return std::move(callback).Run(JsonOk());
  }

  std::move(callback).Run(JsonError("unknown-settings-action"));
}

bool Panel::IsSpellcheckLanguageSupported(
    const std::string& code,
    const base::flat_set<std::string>& hunspell_supported) const {
  if (hunspell_supported.contains(code))
    return true;
#if BUILDFLAG(IS_WIN)
  if (win_dictionaries_initialized_ && spellcheck::UseBrowserSpellChecker()) {
    if (auto* service = SpellcheckServiceFactory::GetForContext(profile_)) {
      if (service->UsesWindowsDictionary(code))
        return true;
    }
  }
#endif
  return false;
}

#if !BUILDFLAG(IS_MAC)
std::vector<std::string> Panel::CollectSpellcheckLanguageCodes(
    const std::vector<std::string>& supported_preferred,
    const base::flat_set<std::string>& hunspell_supported) const {
  std::vector<std::string> out;
  base::flat_set<std::string> seen;
  const auto spell_forced = StringListPrefSet(
      prefs(), spellcheck::prefs::kSpellCheckForcedDictionaries);
  const auto spell_blocked = StringListPrefSet(
      prefs(), spellcheck::prefs::kSpellCheckBlocklistedDictionaries);
  const auto spell_user =
      StringListPrefSet(prefs(), spellcheck::prefs::kSpellCheckDictionaries);
  for (const std::string& code : supported_preferred) {
    if (IsSpellcheckLanguageSupported(code, hunspell_supported) ||
        spell_forced.contains(code)) {
      if (seen.insert(code).second)
        out.push_back(code);
    }
  }
  auto add_extra = [&](const std::string& code) {
    if (!seen.contains(code)) {
      const bool forced = spell_forced.contains(code);
      const bool blocked = spell_blocked.contains(code);
      const bool supported =
          IsSpellcheckLanguageSupported(code, hunspell_supported);
      if (forced || (supported && !blocked)) {
        seen.insert(code);
        out.push_back(code);
      }
    }
  };
  for (const auto& entry :
       prefs()->GetList(spellcheck::prefs::kSpellCheckForcedDictionaries)) {
    if (entry.is_string())
      add_extra(entry.GetString());
  }
  for (const auto& entry :
       prefs()->GetList(spellcheck::prefs::kSpellCheckDictionaries)) {
    if (entry.is_string() && spell_user.contains(entry.GetString()))
      add_extra(entry.GetString());
  }
  return out;
}

void Panel::SyncSingleSpellcheckDictionary(
    const std::vector<std::string>& spellcheck_codes,
    bool enabled) {
  if (spellcheck_codes.size() != 1)
    return;
  if (IsPrefLocked(prefs(), spellcheck::prefs::kSpellCheckDictionaries))
    return;
  const std::string& single = spellcheck_codes.front();
  if (StringListPrefSet(prefs(),
                        spellcheck::prefs::kSpellCheckForcedDictionaries)
          .contains(single) ||
      StringListPrefSet(prefs(),
                        spellcheck::prefs::kSpellCheckBlocklistedDictionaries)
          .contains(single)) {
    return;
  }
  ScopedListPrefUpdate update(prefs(),
                              spellcheck::prefs::kSpellCheckDictionaries);
  update->EraseValue(base::Value(single));
  if (enabled)
    update->Append(single);
}
#endif

#if BUILDFLAG(IS_WIN)
void Panel::OnSpellcheckDictionariesInitialized() {
  win_dictionaries_initialized_ = true;
  Update();
}
#endif

void Panel::SelectDownloadFolder() {
  if (select_folder_dialog_ ||
      IsPrefLocked(prefs(), prefs::kDownloadDefaultDirectory) ||
      !IsFileSelectionAllowed(prefs())) {
    return;
  }
  auto* contents = web_contents();
  select_folder_dialog_ = ui::SelectFileDialog::Create(
      this, std::make_unique<ChromeSelectFilePolicy>(contents));
  ui::SelectFileDialog::FileTypeInfo info;
  info.allowed_paths = ui::SelectFileDialog::FileTypeInfo::NATIVE_PATH;
  base::FilePath current =
      prefs()->GetFilePath(prefs::kDownloadDefaultDirectory);
  if (current.empty())
    base::PathService::Get(chrome::DIR_DEFAULT_DOWNLOADS, &current);
  gfx::NativeWindow parent =
      contents ? contents->GetTopLevelNativeWindow() : gfx::NativeWindow();
  select_folder_dialog_->SelectFile(
      ui::SelectFileDialog::SELECT_FOLDER, u"Download location", current, &info,
      0, base::FilePath::StringType(), parent, nullptr);
}

void Panel::FileSelected(const ui::SelectedFileInfo& file, int index) {
  select_folder_dialog_ = nullptr;
  if (IsPrefLocked(prefs(), prefs::kDownloadDefaultDirectory))
    return;
  prefs()->SetFilePath(prefs::kDownloadDefaultDirectory, file.path());
  prefs()->SetFilePath(prefs::kSaveFileDefaultDirectory, file.path());
  Update();
}

void Panel::FileSelectionCanceled() {
  select_folder_dialog_ = nullptr;
}

void Panel::Activate(const std::string& id) {
  auto* browser = owner() ? window() : nullptr;
  auto* profile = profile_.get();
  if (kind_ == "about") {
    if (id == "copy") {
      CopyInfo();
    } else if (id == "update" && !update_action_.empty()) {
      if (section_ == "ready") {
        section_ = "restarting";
        update_label_ = "Restarting…";
        update_action_.clear();
        Update();
        chrome::AttemptRestart();
      } else if (section_ == "move") {
        section_ = "moving";
        update_label_ = "Moving to Applications…";
        update_action_.clear();
        Update();
        updates::MoveToApplications(
            base::BindOnce(&Panel::UpdateStatus, weak_.GetWeakPtr(),
                           VersionUpdater::FAILED, 0, false, false,
                           std::string(), 0,
                           u"Open Desktop could not be moved. Drag it to "
                           u"Applications in Finder"));
      } else if (section_ == "available" && updates::GetStatus().supported) {
        updates::Download();
      } else if (update_action_ == "Download") {
        if (auto* target = DialogTarget(profile))
          NavigateTo(target,
                     GURL(kReleasesUrl));
      } else {
        CheckForUpdate();
      }
    } else {
      for (const auto& link : kAboutLinks) {
        if (id == link.id) {
          if (auto* target = DialogTarget(profile)) {
            if (id == "notes")
              ShowNews(target);
            else
              NavigateTo(target, GURL(link.url));
          }
          break;
        }
      }
    }
    return;
  }
  if (kind_ == "settings" || (kind_ == "about" && id == "credits")) {
    for (const auto& link : kLinks) {
      if (id == link.id) {
        auto* target = browser ? browser : DialogTarget(profile);
        if (!target)
          return;
        if (kind_ != "about")
          Dismiss();
        NavigateTo(target, GURL(std::string("chrome://") + link.text));
        return;
      }
    }
    if (kind_ == "settings") {
      if (id == "about" || id == "little" || id == "routing") {
        auto* target = DialogTarget(profile);
        if (!target)
          return;
        if (id == "about") {
          if (auto* panels = GetPanels(target))
            panels->Show("about");
        } else if (id == "little") {
          auto* tab = target->GetTabStripModel()->GetActiveTab();
          OpenLittleWindow(profile, GURL(), OpenTabData::From(tab).container());
        } else {
          Dismiss();
          GetPanels(target)->ToggleLibrary("space-routing");
        }
      } else if (id == "recommended")
        SetRecommended(!prefs()->GetBoolean(kRecommended));
      else if (id == "hardware") {
        if (!prefs()->GetBoolean(kRecommended)) {
          auto* local = g_browser_process->local_state();
          local->SetBoolean(
              prefs::kHardwareAccelerationModeEnabled,
              !local->GetBoolean(prefs::kHardwareAccelerationModeEnabled));
          Update();
        }
      } else if (id == "integrations-calendar") {
        const bool next =
            !(prefs()->GetBoolean("open.integrations.enabled") &&
              prefs()->GetBoolean("open.integrations.google_calendar.enabled"));
        prefs()->SetBoolean("open.integrations.google_calendar.enabled", next);
        if (next) {
          prefs()->SetBoolean("open.integrations.enabled", true);
          prefs()->SetBoolean("open.integrations.google_calendar.prompted",
                              true);
        }
      } else if (id == "integrations-github") {
        const bool next =
            !prefs()->GetBoolean("open.integrations.github.enabled");
        prefs()->SetBoolean("open.integrations.github.enabled", next);
        if (next) {
          prefs()->SetBoolean("open.integrations.github.prompted", true);
        }
      } else {
        for (const auto& row : kSettings) {
          if (id == row.id && row.pref && !IsPrefLocked(prefs(), row.pref))
            prefs()->SetBoolean(row.pref, !prefs()->GetBoolean(row.pref));
        }
      }
    }
    return;
  }
  if (kind_ == "library") {
    if (section_ == "history" && id == "closed-tabs") {
      prefs()->SetBoolean(kClosed, !prefs()->GetBoolean(kClosed));
      return;
    }
    if (!std::ranges::contains(Model()->items, id, &Item::id))
      return;
    if (section_ == "history") {
      auto weak = weak_.GetWeakPtr();
      {
        base::AutoReset<bool> keep(&keep_open_, true);
        if (prefs()->GetBoolean(kClosed))
          Restore(id);
        else
          NavigateTo(browser, GURL(id));
      }
      if (weak)
        weak->Dismiss();
    } else if (section_ == "spaces") {
      auto& spaces = WindowSpaces::From(browser);
      auto* space = spaces.Find(id);
      if (!space || spaces.Locked(id))
        return;
      auto weak = weak_.GetWeakPtr();
      {
        base::AutoReset<bool> keep(&keep_open_, true);
        RecordMove(browser->GetProfile(), kMoveSpace);
        ActivateSpace(browser, *space);
      }
      if (weak)
        weak->Dismiss();
    } else if (section_ == "downloads") {
      auto weak = weak_.GetWeakPtr();
      {
        base::AutoReset<bool> keep(&keep_open_, true);
        chrome::ExecuteCommand(browser, IDC_SHOW_DOWNLOADS);
      }
      if (weak)
        weak->Dismiss();
    }
    return;
  }
  if (kind_ == "little") {
    if (id == "dismiss-intro") {
      prefs()->SetBoolean("open.little.intro_dismissed", true);
      Update();
    } else if (id.starts_with("container:")) {
      SwitchLittleContainer(browser, id.substr(10));
    } else if (id.starts_with("profile:")) {
      SwitchLittleProfile(browser, base::FilePath::FromUTF8Unsafe(id.substr(8)));
    } else if (id.starts_with("reveal:") || id.starts_with("dismiss:")) {
      downloads_->Activate(id);
    } else {
      AdoptLittleTabs(browser, id);
    }
    return;
  }
  if (kind_ == "app-menu" && (id == "settings" || id == "about" ||
                              id == "library" || id == "site-control")) {
    Dismiss();
    if (id == "site-control") {
      if (auto* site = site_control::SiteControlController::From(browser))
        site->Open();
    } else if (id == "library")
      GetPanels(browser)->ToggleLibrary("");
    else
      GetPanels(browser)->Show(id);
    return;
  }
  if (kind_ == "welcome") {
    if (section_ == "essentials") {
      unsigned index;
      if (base::StringToUint(id, &index) && index < std::size(kStarters) &&
          !std::erase(essentials_, index))
        essentials_.push_back(index);
    } else if (section_ == "colors") {
      unsigned rgb;
      if (id.size() != 6 || !base::HexStringToUInt(id, &rgb))
        return;
      ThemeServiceFactory::GetForProfile(profile)->SetUserColor(
          SkColorSetA(rgb, 255));
      auto& spaces = WindowSpaces::From(browser);
      auto* space = spaces.Find(spaces.active());
      space->theme_json = SpaceTheme(rgb);
      if (SidebarRefusal(browser).empty())
        spaces.UpdateSpace(browser, *space);
      accent_ = "#" + id;
    } else if (section_ == "block-ads" && (id == "block" || id == "allow")) {
      block_ads_ = id == "block";
      Update();
    } else if (section_ == "import" && zen_) {
      if (id == "sidebar" && zen_->sidebar)
        zen_parts_.sidebar = !zen_parts_.sidebar;
      else if (id == "bookmarks" && zen_->bookmark_bar)
        zen_parts_.bookmarks = !zen_parts_.bookmarks;
      else if (id == "history" && zen_->history)
        zen_parts_.history = !zen_parts_.history;
      Update();
    } else if (section_ == "import" && !importing_ && !imported_) {
      unsigned i;
      if (id == "fresh")
        source_.reset();
      else if (base::StringToUint(id, &i) && i < sources_.size())
        source_ = i;
      import_error_.clear();
      Update();
    } else if (section_ == "search") {
      auto* service = TemplateURLServiceFactory::GetForProfile(profile);
      for (const auto& engine : service->GetTemplateURLs()) {
        if (engine->sync_guid() == id && engine->prepopulate_id()) {
          service->SetUserSelectedDefaultSearchProvider(engine);
          Update();
          return;
        }
      }
    } else if (section_ == "default-browser" && id == "default") {
      base::MakeRefCounted<shell_integration::DefaultBrowserWorker>()
          ->StartSetAsDefault(base::DoNothing());
    }
  }
}

void Panel::FinishImport(std::optional<base::DictValue> data) {
  auto* store = SidebarStore::For(window()->GetProfile());
  if (store && !store->Settled()) {
    return store->WhenSettled(base::BindOnce(
        &Panel::FinishImport, weak_.GetWeakPtr(), std::move(data)));
  }
  importing_ = false;
  if (data) {
    if (sources_[*source_].format == ImportSource::kSidebar) {
      auto result = ImportArcSidebar(window(), *data, nullptr);
      imported_ = result && result->FindInt("spaces_imported").value() > 0;
    } else {
      imported_ =
          ImportBookmarks(window(), *data->FindList("bookmarks")).has_value();
    }
  }
  if (!imported_) {
    import_error_ =
        "Could not import this profile. Close the other browser and try again.";
    Update();
    return;
  }
  if (import_only_)
    Update();
  else
    Advance({});
}

void Panel::ImportOnly() {
  import_only_ = true;
  step_ = 1;
  section_ = kWelcome[step_].id;
  Update();
}

bool Panel::ZenSource() const {
  return source_ && sources_[*source_].format == ImportSource::kZen;
}

bool Panel::ZenSidebarAdded() const {
  return zen_result_ && zen_parts_.sidebar && !zen_result_->sidebar_failed;
}

void Panel::ReviewZen(std::optional<ZenProfile> profile) {
  importing_ = false;
  if (!profile || (!profile->sidebar && !profile->bookmark_bar &&
                   !profile->history)) {
    import_error_ = "Could not read this profile. Nothing was imported.";
  } else {
    zen_parts_ = {.sidebar = profile->sidebar.has_value(),
                  .bookmarks = profile->bookmark_bar.has_value(),
                  .history = profile->history.has_value()};
    zen_ = std::move(profile);
  }
  Update();
}

void Panel::ZenProgress(int done, int total) {
  const int percent = static_cast<int>(int64_t{100} * done / total);
  if (percent == zen_percent_)
    return;
  zen_percent_ = percent;
  Update();
}

void Panel::FinishZen(ZenImportResult result) {
  importing_ = false;
  imported_ = true;
  zen_result_ = std::move(result);
  zen_importer_.reset();
  Update();
}

std::string Panel::ImportPayload() const {
  Dict payload;
  payload.Set("only", import_only_);
  payload.Set("review", ZenSource());
  if (zen_) {
    payload.Set("stage", "found");
    if (const auto& sidebar = zen_->sidebar) {
      payload.Set("sidebar",
                  Dict()
                      .Set("on", zen_parts_.sidebar)
                      .Set("older", zen_->older_sidebar)
                      .Set("spaces", static_cast<int>(sidebar->spaces.size()))
                      .Set("folders", static_cast<int>(sidebar->folders.size()))
                      .Set("essentials", sidebar->essentials)
                      .Set("pins", static_cast<int>(sidebar->pins.size()) -
                                       sidebar->essentials)
                      .Set("tabs", static_cast<int>(sidebar->tabs.size()))
                      .Set("splits", sidebar->splits)
                      .Set("containers",
                           static_cast<int>(sidebar->containers.size())));
    }
    if (zen_->bookmark_bar) {
      payload.Set("bookmarks", Dict()
                                   .Set("on", zen_parts_.bookmarks)
                                   .Set("count", zen_->bookmark_count));
    }
    if (zen_->history) {
      payload.Set("history",
                  Dict()
                      .Set("on", zen_parts_.history)
                      .Set("count", static_cast<int>(zen_->history->size())));
    }
  } else if (zen_importer_) {
    payload.Set("stage", "progress");
    payload.Set("percent", zen_percent_);
  } else if (zen_result_) {
    const auto& result = *zen_result_;
    payload.Set("stage", "result");
    payload.Set("added", Dict()
                             .Set("spaces", result.spaces)
                             .Set("folders", result.folders)
                             .Set("essentials", result.essentials)
                             .Set("pins", result.pins)
                             .Set("tabs", result.tabs)
                             .Set("bookmarks", result.bookmarks)
                             .Set("history", result.history));
    payload.Set("present", result.present);
    base::ListValue failed, skipped;
    if (result.sidebar_failed)
      failed.Append("sidebar");
    if (result.bookmarks_failed)
      failed.Append("bookmarks");
    if (result.history_failed)
      failed.Append("history");
    for (const auto& item : result.skipped)
      skipped.Append(Dict().Set("what", item.what).Set("count", item.count));
    payload.Set("failed", std::move(failed));
    payload.Set("skipped", std::move(skipped));
  }
  return base::WriteJson(payload).value();
}

void Panel::Leave() {
  auto* browser = window();
  const auto id = zen_result_ ? zen_result_->space : std::string();
  GetPanels(browser)->Dismiss();
  if (const auto* space = WindowSpaces::From(browser).Find(id))
    ActivateSpace(browser, *space);
}

void Panel::Advance(const std::vector<uint32_t>& essentials) {
  if (kind_ != "welcome" || importing_)
    return;
  if (section_ == "import" && zen_) {
    if (!zen_parts_.sidebar && !zen_parts_.bookmarks && !zen_parts_.history)
      return;
    importing_ = true;
    zen_percent_ = 0;
    // The importer is a member, so its callbacks cannot outlive this.
    zen_importer_ = std::make_unique<ZenImporter>(
        window(), std::move(*zen_), zen_parts_,
        base::BindRepeating(&Panel::ZenProgress, base::Unretained(this)),
        base::BindOnce(&Panel::FinishZen, base::Unretained(this)));
    zen_.reset();
    Update();
    zen_importer_->Start();
    return;
  }
  if (section_ == "import" && ZenSource() && !imported_) {
    importing_ = true;
    import_error_.clear();
    Update();
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&ReadZenProfile, sources_[*source_].file.DirName()),
        base::BindOnce(&Panel::ReviewZen, weak_.GetWeakPtr()));
    return;
  }
  if (import_only_ && (imported_ || !source_)) {
    Leave();
    return;
  }
  if (section_ == "import" && source_ && !imported_) {
    importing_ = true;
    Update();
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&ReadImportSource, sources_[*source_]),
        base::BindOnce(&Panel::FinishImport, weak_.GetWeakPtr()));
    return;
  }
  if (section_ == "block-ads") {
    prefs()->SetBoolean(adblock::kEnabled, block_ads_);
  }
  if (section_ == "essentials") {
    essentials_.clear();
    for (auto index : essentials)
      if (index < std::size(kStarters) &&
          !std::ranges::contains(essentials_, index))
        essentials_.push_back(index);
  }
  if (step_ + 1 < std::size(kWelcome)) {
    // The imported Spaces have their own colors and favorites.
    do {
      section_ = kWelcome[++step_].id;
    } while (ZenSidebarAdded() &&
             (section_ == "colors" || section_ == "essentials"));
    Update();
    return;
  }
  if (!settled_)
    Settle();
  Leave();
}

void Panel::Settle() {
  settled_ = true;
  auto* browser = window();
  auto* strip = browser->GetTabStripModel();
  for (auto index : essentials_) {
    const auto& app = kStarters[index];
    GURL url(std::string("https://") + app.id + "/");
    // Null if the history database cannot open. The Essential still counts.
    if (auto* history = HistoryServiceFactory::GetForProfile(
            profile_, ServiceAccessType::EXPLICIT_ACCESS)) {
      history->AddPage(url, base::Time::Now(), {}, 0, GURL(), {},
                       ui::PAGE_TRANSITION_TYPED, history::SOURCE_BROWSED,
                       history::VisitResponseCodeCategory::kNot404, false);
    }
    content::WebContents::CreateParams params(browser->GetProfile());
    params.initially_hidden = true;
    params.desired_renderer_state =
        content::WebContents::CreateParams::kNoRendererProcess;
    auto contents = content::WebContents::Create(params);
    auto entry = content::NavigationController::CreateNavigationEntry(
        url, content::Referrer(), std::nullopt, std::nullopt,
        ui::PAGE_TRANSITION_TYPED, false, "", browser->GetProfile(), nullptr);
    entry->SetTitle(base::UTF8ToUTF16(app.text));
    std::vector<std::unique_ptr<content::NavigationEntry>> entries;
    entries.push_back(std::move(entry));
    contents->GetController().Restore(0, content::RestoreType::kRestored,
                                      &entries);
    auto* web = contents.get();
    strip->AppendWebContents(std::move(contents), false);
    auto* essential = tabs::TabInterface::GetFromContents(web);
    SetTabKind(essential, TabKind::kEssential);
    // Local artwork gives each lazy tab an icon without contacting a site.
    constexpr auto colors = std::to_array<const char*>(
        {"7053bf", "5265ca", "007abe", "76286a", "282830", "912135", "393939",
         "1f6ea5", "157655"});
    static_assert(std::size(colors) == std::size(kStarters));
    auto svg = base::StringPrintf(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 32 32'>"
        "<rect width='32' height='32' rx='9' fill='#%s'/>"
        "<text x='16' y='23' text-anchor='middle' fill='white' "
        "font-family='sans-serif' font-weight='bold' "
        "font-size='20'>%c</text></svg>",
        colors[index], app.text[0]);
    auto& data = OpenTabData::From(essential);
    data.ApplyIdentity(essential, url, app.text, data.container(),
                       "data:image/svg+xml;base64," + base::Base64Encode(svg));
  }
  if (!ZenSidebarAdded())
    FileBasics(browser);
}

void Panel::Land(LandCallback callback) {
  if (section_ != "finish" || settled_)
    return std::move(callback).Run(std::nullopt);
  landing_ = mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback),
                                                         std::nullopt);
  Settle();
  if (zen_result_) {
    if (const auto* space =
            WindowSpaces::From(window()).Find(zen_result_->space))
      ActivateSpace(window(), *space);
  }
  // The sidebar and the page get their final size below the setup.
  owner()->InvalidateLayout();
#if BUILDFLAG(IS_MAC)
  owner()->GetWidget()->LayoutRootViewIfNecessary();
  RaiseNativeView(web_contents());
#endif
  // The balloon carries the picture into view after about four seconds. The
  // sidebar has this time to draw the new tabs.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(&Panel::Portray, weak_.GetWeakPtr()),
      base::Milliseconds(1500));
}

void Panel::Portray() {
  // The copied layers show the sidebar, but not the page. The page gives its
  // own picture.
  auto* page = window()->GetTabStripModel()->GetActiveWebContents();
  auto* view = page && !OpenTabData::IsLockTab(page)
                   ? page->GetRenderWidgetHostView()
                   : nullptr;
  if (!view)
    return PortrayWindow(SkBitmap());
  view->CopyFromSurface(
      {}, {}, base::Seconds(1),
      base::BindOnce(
          [](base::WeakPtr<Panel> panel,
             const content::CopyFromSurfaceResult& result) {
            if (panel)
              panel->PortrayWindow(result.has_value() ? result->bitmap
                                                      : SkBitmap());
          },
          weak_.GetWeakPtr()));
}

void Panel::PortrayWindow(const SkBitmap& page) {
  auto* window_layer = GetWidget()->GetLayer();
  const float scale = window_layer->device_scale_factor();
  auto* contents = owner()->GetActiveContentsWebView();
  gfx::RectF place(contents->ConvertRectToWidget(contents->GetLocalBounds()));
  place.Scale(scale);
  portrait_ =
      std::make_unique<ui::LayerTreeOwner>(CopyLayers(window_layer, layer()));
  // A request draws a hidden layer for its own picture only.
  portrait_->root()->SetVisible(false);
  window_layer->Add(portrait_->root());
  portrait_->root()->RequestCopyOfOutput(
      std::make_unique<viz::CopyOutputRequest>(
          viz::CopyOutputRequest::ResultFormat::RGBA,
          viz::CopyOutputRequest::ResultDestination::kSystemMemory,
          base::BindOnce(&Panel::Portrayed, weak_.GetWeakPtr(), page, place,
                         kContentCardRadius * scale)));
}

void Panel::Portrayed(const SkBitmap& page,
                      const gfx::RectF& place,
                      float radius,
                      std::unique_ptr<viz::CopyOutputResult> result) {
  portrait_.reset();
  auto access = result->ScopedAccessSkBitmap();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE},
      base::BindOnce(
          [](const SkBitmap& window, const SkBitmap& page,
             const gfx::RectF& place,
             float radius) -> std::optional<std::string> {
            if (!window.readyToDraw())
              return std::nullopt;
            SkBitmap picture;
            if (!picture.tryAllocPixels(window.info()))
              return std::nullopt;
            SkCanvas canvas(picture);
            canvas.drawImage(window.asImage(), 0, 0);
            if (page.readyToDraw()) {
              const SkRect rect = gfx::RectFToSkRect(place);
              canvas.clipRRect(SkRRect::MakeRectXY(rect, radius, radius), true);
              canvas.drawImageRect(page.asImage(), rect,
                                   SkSamplingOptions(SkFilterMode::kLinear));
            }
            auto bytes = gfx::PNGCodec::FastEncodeBGRASkBitmap(picture, true);
            if (!bytes)
              return std::nullopt;
            return "data:image/png;base64," + base::Base64Encode(*bytes);
          },
          access.GetOutScopedBitmap(), page, place, radius),
      std::move(landing_));
}

void Panel::Back() {
  if (kind_ == "little") {
    chrome::ExecuteCommand(window(), IDC_BACK);
  } else if (kind_ == "welcome" && zen_) {
    zen_.reset();
    Update();
  } else if (kind_ == "welcome" && !importing_ && import_only_) {
    Leave();
  } else if (kind_ == "welcome" && !importing_ && step_ > 1) {
    do {
      section_ = kWelcome[--step_].id;
    } while (ZenSidebarAdded() &&
             (section_ == "colors" || section_ == "essentials"));
    Update();
  }
}

void Panel::Dismiss() {
  if (kind_ == "settings" || kind_ == "about")
    GetWidget()->Close();
  else if (import_only_ && !importing_)
    Leave();
  else if (kind_ != "welcome" && kind_ != "little")
    GetPanels(window())->Dismiss();
}

Panel* FindDialog(Profile* profile, const std::string& kind) {
  auto& widget = Dialogs::For(profile).WidgetFor(kind);
  return widget && !widget->IsClosed()
             ? static_cast<Panel*>(widget->GetClientContentsView())
             : nullptr;
}

Panels::Panels(BrowserView* owner, views::View* host)
    : owner_(owner), host_(host) {
  space_routing::SetLittleWindowOpener(&OpenLittleWindow);
  changes_.Init(owner->browser()->GetProfile()->GetPrefs());
  changes_.Add("open.library.enabled", base::BindRepeating(
                                           [](Panels* panels) {
                                             if (panels->Find("library"))
                                               panels->Dismiss();
                                           },
                                           base::Unretained(this)));
  for (const auto* pref : {kSidebarExpanded, kSingleToolbar, kRight})
    changes_.Add(pref, base::BindRepeating(&Panels::LayoutChanged,
                                           base::Unretained(this)));
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&Panels::MaybeWelcome, weak_.GetWeakPtr()));
}
Panels::~Panels() = default;

void Panels::MaybeWelcome() {
  auto* profile = owner_->browser()->GetProfile();
  auto* prefs = profile->GetPrefs();
  auto* vertical =
      tabs::VerticalTabStripStateController::From(owner_->browser());
  const bool collapsed = !prefs->GetBoolean(kSidebarExpanded);
  if ((vertical && (vertical->GetCollapseState() !=
                    tabs::VerticalTabStripCollapseState::kExpanded) !=
                       collapsed) ||
      !prefs->GetBoolean(kSingleToolbar) || prefs->GetBoolean(kRight)) {
    LayoutChanged();
  }
  auto* command = base::CommandLine::ForCurrentProcess();
  if (profile->IsOffTheRecord() ||
      WindowSpaces::From(owner_->browser()).little() ||
      command->HasSwitch("kiosk"))
    return;
  if (prefs->GetBoolean(kSeen)) {
    ShowNewsAfterUpdate(owner_->browser());
    return;
  }
  if (command->HasSwitch("no-first-run") && !prefs->HasPrefPath(kSeen))
    return;
  prefs->SetBoolean(kSeen, true);
  SkipNews();
  if (command->HasSwitch("headless") && !command->HasSwitch("automation-socket"))
    return;
  owner_->GetWidget()->SetBounds(Centered(owner_, gfx::Size(1440, 900)));
  Show("welcome");
  // The setup hides the page until the balloon lands. It is ready by then.
  PrepareBasics(owner_->browser());
}

Panel* Panels::Find(const std::string& kind) const {
  if (kind == "settings" || kind == "about")
    return FindDialog(owner_->browser()->GetProfile(), kind);
  if (kind == "little")
    return little_;
  return overlay_ && overlay_->kind() == kind ? overlay_.get() : nullptr;
}

Panel* Panels::Show(const std::string& kind,
                    const std::string& initial_section,
                    bool allow_hidden) {
  if (auto* site = site_control::SiteControlController::From(owner_->browser()))
    site->Close();
  if (kind == "settings" || kind == "about") {
    if (auto* dialog = FindDialog(owner_->browser()->GetProfile(), kind)) {
#if BUILDFLAG(IS_MAC)
      dialog->GetWidget()->MoveToActiveFullscreenSpace();
#endif
      dialog->GetWidget()->Activate();
      return dialog;
    }
    auto* profile = owner_->browser()->GetProfile()->GetOriginalProfile();
    auto& dialogs = Dialogs::For(profile);
    auto& widget = dialogs.WidgetFor(kind);
    auto& delegate = dialogs.DelegateFor(kind);
    if (kind == "settings" || !BUILDFLAG(IS_MAC))
      dialogs.SettingsSaver().reset();
    widget.reset();  // Release the closed widget before its delegate.
    delegate = std::make_unique<views::WidgetDelegate>();
    delegate->SetCanResize(false);
    delegate->SetCanMaximize(false);
    delegate->SetTitle(kind == "settings" ? u"Settings"
                                          : u"About Open Desktop");
    widget = std::make_unique<views::Widget>();
#if BUILDFLAG(IS_MAC)
    constexpr auto kDialogType = views::Widget::InitParams::TYPE_WINDOW;
#else
    constexpr auto kDialogType = views::Widget::InitParams::TYPE_WINDOW_FRAMELESS;
#endif
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET, kDialogType);
    params.delegate = delegate.get();
    params.name = kind == "settings" ? "Settings" : "About Open Desktop";
#if BUILDFLAG(IS_MAC)
    auto* anchor_view = owner_.get();
#else
    auto* regular = RegularWindow(profile);
    auto* anchor_view =
        regular ? BrowserView::GetBrowserViewForBrowser(regular) : owner_.get();
#endif
    const gfx::Size size =
        kind == "settings" ? gfx::Size(760, 780) : gfx::Size(280, 398);
    gfx::Rect bounds = Centered(anchor_view, size);
    if (kind == "settings") {
      int saved_x = profile->GetPrefs()->GetInteger(kSettingsWinX);
      int saved_y = profile->GetPrefs()->GetInteger(kSettingsWinY);
#if BUILDFLAG(IS_MAC)
      // A display to the left or above the primary has negative coordinates.
      const bool saved = profile->GetPrefs()->HasPrefPath(kSettingsWinX) &&
                         profile->GetPrefs()->HasPrefPath(kSettingsWinY);
#else
      const bool saved = saved_x >= 0 && saved_y >= 0;
#endif
      if (saved) {
        auto work = display::Screen::Get()
                        ->GetDisplayNearestWindow(
                            anchor_view->GetWidget()->GetNativeWindow())
                        .work_area();
        gfx::Rect candidate(saved_x, saved_y, size.width(), size.height());
        candidate.AdjustToFit(work);
        bounds = candidate;
      }
    }
#if BUILDFLAG(IS_MAC)
    // A titled Widget owns a NonClientView. Supply its client before Init.
    delegate->SetCanMinimize(false);
    delegate->SetCanFullscreen(false);
    auto* panel = delegate->SetContentsView(
        std::make_unique<Panel>(profile, nullptr, kind));
    // AppKit also asks CanActivate() for key status on click and reopen.
    params.activatable = views::Widget::InitParams::Activatable::kNo;
    params.native_widget = CreateMacDialogWidget(widget.get());
    params.bounds = bounds;
    widget->Init(std::move(params));
    widget->SetCanAppearInExistingFullscreenSpaces(true);
    // Keep the renderer drawing while the WebUI is concealed.
    widget->SetOpacity(1.f / 1024);
#else
    widget->Init(std::move(params));
    widget->SetBounds(bounds);
    auto* panel = widget->SetContentsView(
        std::make_unique<Panel>(profile, nullptr, kind));
#endif
    if (kind == "settings") {
      dialogs.SettingsSaver() =
          std::make_unique<DialogBoundsSaver>(profile, widget.get());
    }
    panel->Start();
#if BUILDFLAG(IS_MAC)
    // ShowInactive alone orders below the main window on the same screen.
    // Order in front without becoming key so the compositor can draw.
    widget->ShowInactive();
    widget->MoveToActiveFullscreenSpace();
#else
    widget->Show();
#endif
    return panel;
  }
  auto panel =
      std::make_unique<Panel>(owner_->browser()->GetProfile(), owner_, kind);
  if (kind == "little") {
    little_ = host_->AddChildView(std::move(panel));
    little_->SetBoundsRect(host_->GetLocalBounds());
    little_->Start();
    owner_->InvalidateLayout();
    return little_;
  }
  CloseTabContextMenu(owner_);
  Dismiss();
  if (kind == "library")
    chrome::UpdateCommandEnabled(owner_->browser(),
                                 IDC_TOGGLE_VERTICAL_TABS_COLLAPSE, false);
  overlay_ = host_->AddChildView(std::move(panel));
  overlay_->SetBoundsRect(host_->GetLocalBounds());
  if (kind == "library" && !initial_section.empty())
    overlay_->PrepareInitialSection(initial_section, allow_hidden);
  if (kind == "app-menu")
    PinPopover(owner_, PopoverOwner::kAppMenu, true);
  if (kind == "welcome")
    owner_->GetWidget()->OnSizeConstraintsChanged();
  overlay_->Start();
  owner_->InvalidateLayout();
  return overlay_;
}

int Panels::LibraryWidth() const {
  auto* lib = Find("library");
  if (!lib)
    return 0;
  if (lib->library_width() > 0)
    return lib->library_width();
  const int win_w = owner_->width();
  if (win_w <= 0)
    return lib->section() == "spaces" ? 820 : 418;
  return lib->section() == "spaces" ? std::min(820, win_w * 90 / 100)
                                    : std::min(418, win_w * 95 / 100);
}

void Panels::Dismiss() {
  if (!overlay_)
    return;
  auto kind = overlay_->kind();
  if (kind == "library")
    chrome::UpdateCommandEnabled(owner_->browser(),
                                 IDC_TOGGLE_VERTICAL_TABS_COLLAPSE, true);
  auto removed =
      host_->RemoveChildViewT(std::exchange(overlay_, nullptr).get());
  if (kind == "welcome")
    owner_->GetWidget()->OnSizeConstraintsChanged();
  if (kind == "app-menu")
    PinPopover(owner_, PopoverOwner::kAppMenu, false);
  owner_->InvalidateLayout();
  if (auto* tab = owner_->browser()->GetTabStripModel()->GetActiveWebContents())
    tab->Focus();
}

void Panels::ShowImport() {
  if (!Find("welcome"))
    Show("welcome")->ImportOnly();
}

bool Panels::ToggleLibrary(const std::string& section,
                           bool allow_hidden,
                           bool keep_open) {
  CloseTabContextMenu(owner_);
  auto* browser = owner_->browser();
  auto* prefs = browser->GetProfile()->GetPrefs();
  if (WindowSpaces::From(browser).little() || Find("welcome"))
    return false;
  if (!prefs->GetBoolean("open.library.enabled")) {
    if (keep_open) {
      chrome::ExecuteCommand(browser, IDC_SHOW_DOWNLOADS);
      return true;
    }
    return false;
  }
  auto* panel = Find("library");
  if (panel && (section.empty() || panel->section() == section)) {
    if (keep_open) {
      panel->Update();
      return true;
    }
    Dismiss();
    return true;
  }
  if (!panel) {
    panel = Show("library", section, allow_hidden);
    return true;
  }
  if (!section.empty()) {
    if (allow_hidden) {
      panel->ShowSectionTemporarily(section);
    } else {
      panel->SelectSection(section);
    }
  }
  return true;
}

bool Panels::Escape() {
  if (WindowSpaces::From(owner_->browser()).urlbar_only()) {
    owner_->GetWidget()->Close();
    return true;
  }
  if (Find("library") && overlay_->filtering()) {
    overlay_->Filter("");
    return true;
  }
  if (overlay_ && !Find("welcome")) {
    Dismiss();
    return true;
  }
  return false;
}

void Panels::LayoutChanged() {
  auto* window = owner_->browser();
  auto* prefs = window->GetProfile()->GetPrefs();
  auto* vertical = tabs::VerticalTabStripStateController::From(window);
  const bool collapsed = !prefs->GetBoolean(kSidebarExpanded);
  if (auto* strip = owner_->vertical_tab_strip_region_view_for_testing())
    strip->InvalidateLayout();
#if BUILDFLAG(IS_MAC)
  // Moving the sidebar keeps its width but changes the space that the
  // toolbar must reserve for the window buttons.
  if (auto* toolbar = owner_->toolbar())
    toolbar->InvalidateLayout();
#endif
  // A strip that still collapses is not collapsed yet. Compare where it goes.
  if (vertical && (vertical->GetCollapseState() !=
                   tabs::VerticalTabStripCollapseState::kExpanded) != collapsed)
    vertical->RequestCollapse(collapsed);
  if (overlay_)
    overlay_->Update();
  owner_->InvalidateLayout();
}

void Panels::TabChanged(content::WebContents* contents) {
  if (auto* lib = Find("library"); lib && !lib->keep_open())
    Dismiss();
  else if (Find("app-menu"))
    Dismiss();
  if (little_)
    little_->Update();
}

}  // namespace open_desktop
