#include "open/panels.h"
#include "open/site_control.h"
#include "base/json/json_writer.h"
#include "base/base64.h"
#include "base/strings/stringprintf.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "open/little_downloads.h"
#include "open/sidebar_import.h"
#include "ui/views/controls/webview/webview.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"

#include <algorithm>
#include <array>
#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/system/sys_info.h"
#include "base/task/single_thread_task_runner.h"
#include "base/version_info/version_info.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_live_tab_context.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/common/pref_names.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "open/chromium_revision.h"
#include "open/little_window.h"
#include "open/overlays.h"
#include "open/shortcuts.h"
#include "open/tab_actions.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/display/screen.h"
#include "ui/views/widget/widget.h"

namespace open_desktop {
namespace {
using Item = mojom::PanelItem;
using Window = BrowserWindowInterface;
constexpr char kHidden[] = "open.library.hidden_tabs";
constexpr char kLast[] = "open.library.last_tab";
constexpr char kClosed[] = "open.library.history.closed_tabs";
constexpr char kRecommended[] = "open.recommended_perf";
constexpr char kLayout[] = "open.layout";
constexpr char kRight[] = "open.sidebar.on_right";
constexpr char kSeen[] = "open.welcome.seen";
struct Label {
  const char* id;
  const char* text;
};
constexpr Label kSections[] = {{"space-routing", "Space Routing"},
                               {"media", "Media"},
                               {"downloads", "Downloads"},
                               {"boosts", "Boosts"},
                               {"spaces", "Spaces"},
                               {"history", "History"}};
constexpr Label kPanes[] = {
    {"general", "General"},   {"appearance", "Appearance"},
    {"tabs", "Tabs"},         {"containers", "Containers"},
    {"links", "Links"},       {"search", "Search"},
    {"language", "Language"}, {"shortcuts", "Shortcuts"},
    {"advanced", "Advanced"}};
constexpr auto kWelcome =
    std::to_array<Label>({{"splash", "Welcome to Open"},
                          {"import", "Make yourself at home"},
                          {"colors", "Choose a color for your Space"},
                          {"search", "Choose a search engine"},
                          {"block-ads", "Block intrusive ads?"},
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
    {"notes", "Release notes", "https://github.com/SergeSerb2/open/releases"},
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
    {"general", "downloads", "Downloads"},
    {"general", "library", "Enable Library", "open.library.enabled"},
    {"appearance", "layout", "Browser layout"},
    {"appearance", "compact", "Compact Mode", "open.compact"},
    {"appearance", "flash",
     "Show the sidebar after exiting fullscreen in Compact Mode",
     "open.compact.flash"},
    {"appearance", "right", "Show sidebar on the right", kRight},
    {"tabs", "replace", "Use the command bar for new tabs",
     "open.urlbar.replace_newtab"},
    {"tabs", "pinned", "Open other sites from pinned tabs in a new tab",
     "open.urlbar.open_pinned_in_new_tab"},
    {"containers", "containers", "Manage site data"},
    {"links", "routing", "Space Routing"},
    {"links", "little", "New Little Open Window"},
    {"search", "search", "Manage search engines"},
    {"language", "languages", "Website languages"},
    {"advanced", "recommended", "Use recommended performance settings",
     kRecommended},
    {"advanced", "hardware", "Use hardware acceleration when available",
     prefs::kHardwareAccelerationModeEnabled}};
constexpr Label kLinks[] = {{"downloads", "settings/downloads"},
                            {"containers", "settings/content/all"},
                            {"search", "settings/searchEngines"},
                            {"languages", "settings/languages"},
                            {"more", "settings/"},
                            {"privacy", "settings/privacy"},
                            {"passwords", "password-manager/"},
                            {"permissions", "settings/content"},
                            {"accessibility", "settings/accessibility"},
                            {"credits", "credits/"}};

void NavigateTo(Window* window, const GURL& url) {
  NavigateParams params(window, url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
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
    settings_.reset();
    about_.reset();
  }
  std::unique_ptr<views::Widget>& WidgetFor(const std::string& kind) {
    return kind == "settings" ? settings_ : about_;
  }

 private:
  std::unique_ptr<views::Widget> settings_;
  std::unique_ptr<views::Widget> about_;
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

bool IsLibrarySection(Profile* profile, const std::string& section) {
  return std::ranges::contains(kSections, section, &Label::id) &&
         !(profile->IsOffTheRecord() &&
           (section == "space-routing" || section == "spaces"));
}

Panel::Panel(Profile* profile, BrowserView* view, std::string kind)
    : PanelBase(profile, view), profile_(profile), kind_(std::move(kind)) {
  if (kind_ == "settings") {
    section_ = "general";
    changes_.Init(prefs());
    for (const auto& row : kSettings) {
      if (row.pref && std::string_view(row.id) != "hardware")
        changes_.Add(row.pref, base::BindRepeating(&Panel::Update,
                                                   base::Unretained(this)));
    }
    changes_.Add(kLayout,
                 base::BindRepeating(&Panel::Update, base::Unretained(this)));
  } else if (kind_ == "library") {
    restore_ = TabRestoreServiceFactory::GetForProfile(profile_);
    if (restore_) {
      restore_->AddObserver(this);
      restore_->LoadTabsFromLastSession();
    }
    section_ = prefs()->GetString(kLast);
    auto sections = Navigation();
    auto first = std::ranges::find(sections, true, &Item::selected);
    if (first == sections.end()) {
      // Private windows can inherit a rail with only Spaces visible.
      // Keep History accessible in the private preference overlay.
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
              if (panel->section_ == "import")
                panel->Update();
            },
            weak_.GetWeakPtr()));
  } else if (kind_ == "little") {
    downloads_ = std::make_unique<LittleDownloads>(this);
  }
}

Panel::~Panel() {
  if (restore_)
    restore_->RemoveObserver(this);
}

BEGIN_METADATA(Panel)
END_METADATA

PrefService* Panel::prefs() const {
  return profile_->GetPrefs();
}

bool Panel::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if ((kind_ == "about" && accelerator.key_code() == ui::VKEY_ESCAPE) ||
      (kind_ == "settings" && accelerator.key_code() == ui::VKEY_W)) {
    Dismiss();
    return true;
  }
  return PanelBase::AcceleratorPressed(accelerator);
}

void Panel::Start() {
  if (kind_ == "about")
    AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
  if (kind_ == "settings")
    AddAccelerator(ui::Accelerator(ui::VKEY_W, ui::EF_PLATFORM_ACCELERATOR));
  Load(GURL("chrome://open-sidebar/panels.html"));
  if (kind_ == "about") {
    updater_ = VersionUpdater::Create(web_contents());
    CheckForUpdate();
  }
  if (kind_ == "library")
    QueryHistory();
  if (kind_ != "little")
    RequestFocus();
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
    for (const auto& pane : kPanes)
      rows.push_back(Item::New(pane.id, pane.text, "", section_ == pane.id));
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
  if (kind_ == "library")
    QueryHistory();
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
  history_.clear();
  if (section_ != "history")
    return;
  const bool closed = prefs()->GetBoolean(kClosed);
  History(closed,
          base::BindOnce(
              [](base::WeakPtr<Panel> panel, bool closed, PanelItems items) {
                if (panel && panel->prefs()->GetBoolean(kClosed) == closed) {
                  panel->history_ = std::move(items);
                  panel->Update();
                }
              },
              weak_.GetWeakPtr(), closed));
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

std::string Panel::Restore(const std::string& url) {
  if (!restore_)
    return {};
  for (const auto& entry : restore_->entries()) {
    auto* nav = ClosedEntry(*entry);
    if (nav && nav->virtual_url().spec() == url) {
      auto* browser = window();
      auto result = restore_->RestoreEntryById(
          BrowserLiveTabContext::From(browser), entry->id,
          ui::mojom::WindowOpenDisposition::kNewForegroundTab);
      if (result && !result->empty())
        return OpenTabData::Id(browser->GetTabStripModel()->GetActiveTab());
      break;
    }
  }
  return {};
}

void Panel::Filter(const std::string& query) {
  if (kind_ != "settings" && kind_ != "library")
    return;
  query_ = query;
  Update();
}

bool Panel::SetLayout(const std::string& layout) {
  if (kind_ != "settings" ||
      (layout != "single" && layout != "multiple" && layout != "collapsed"))
    return false;
  prefs()->SetString(kLayout, layout);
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

void Panel::RestartChanged() {
  if (section_ == "restarting" &&
      !g_browser_process->local_state()->GetBoolean(prefs::kWasRestarted))
    UpdateStatus(VersionUpdater::NEARLY_UPDATED, 0, false, false, {}, 0, {});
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
                         const std::u16string&) {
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
      update_label_ = "Update failed";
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
#elif BUILDFLAG(IS_WIN)
  model->platform = "windows";
#else
  model->platform = "linux";
#endif
  model->section = section_;
  model->navigation = Navigation();
  model->right = prefs()->GetBoolean(kRight);
  model->query = query_;
  model->layout = prefs()->GetString(kLayout);
  model->customizing = customizing_;
  model->closed_tabs = prefs()->GetBoolean(kClosed);
  model->copied = copied();
  model->back_enabled = step_ > 1;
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
      auto* owner = std::string_view(row.id) == "hardware"
                        ? g_browser_process->local_state()
                        : prefs();
      if (owner != prefs() && prefs()->GetBoolean(kRecommended))
        continue;
      add(row.id, row.label, row.pref ? "toggle" : "link",
          row.pref && owner->GetBoolean(row.pref));
    }
    if (tokens.empty() && section_ == "shortcuts") {
      for (const auto& shortcut : RegisteredShortcuts())
        if (shortcut.code)
          add(std::string(shortcut.action), shortcut.title,
              shortcut.Chord(true));
    }
  } else if (kind_ == "library") {
    if (section_ == "history") {
      for (const auto& row : history_)
        add(row->id, row->label, row->detail);
    } else if (section_ == "spaces") {
      auto& spaces = WindowSpaces::From(window());
      for (const auto& space : spaces.all())
        add(space.id, space.name, "", space.id == spaces.active());
    } else if (section_ == "downloads") {
      add("show-downloads", "Open Downloads");
    }
  } else if (kind_ == "welcome") {
    model->title = kWelcome[step_].text;
    model->accent = accent_;
    if (section_ == "import") {
      model->busy = detecting_ || importing_;
      model->message = import_error_;
      if (imported_) {
        model->message = "Import complete";
      } else {
        add("fresh", "Start fresh", "", !source_);
        for (size_t i = 0; i < sources_.size(); ++i)
          add(base::NumberToString(i), sources_[i].label, sources_[i].profile,
              source_ == i);
      }
    } else if (section_ == "block-ads") {
      add("block", "Yes, block intrusive ads", "", block_ads_);
      add("allow", "No, allow ads", "", !block_ads_);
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
    model->title = FindShortcut("glance-expand")->Chord(true);
    auto* tab = window()->GetTabStripModel()->GetActiveWebContents();
    model->back_enabled = tab && tab->GetController().CanGoBack();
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

void Panel::Observe(mojo::PendingRemote<mojom::PanelPage> page) {
  PanelBase::Observe(std::move(page));
  for (auto& reply : awaiting_page_)
    page_->ReadRendered(std::move(reply));
  awaiting_page_.clear();
}

void Panel::ReadRendered(RenderReply reply) {
  // The first state request can precede Observe. A missing script, a lost
  // renderer or a failed bind must fail the request within the socket timeout.
  auto read = base::BindRepeating(
      [](RenderReply& done, bool rendered, const std::string& anchor) {
        if (done)
          std::move(done).Run(rendered, anchor);
      },
      base::OwnedRef(std::move(reply)));
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(read, false, std::string()), base::Seconds(5));
  if (page_)
    page_->ReadRendered(std::move(read));
  else
    awaiting_page_.push_back(std::move(read));
}

#if BUILDFLAG(IS_MAC)
void SetMenuMaterial(content::WebContents* contents, const gfx::RectF& bounds);
#endif

void Panel::SetSolidRects(std::vector<mojom::SolidRectPtr> rects) {
  UpdateRects(rects);
#if BUILDFLAG(IS_MAC)
  if (kind_ == "little" || kind_ == "app-menu")
    RaiseNativeView(web_contents());
  if (kind_ == "app-menu" && !rects.empty()) {
    const auto& r = *rects.front();
    SetMenuMaterial(web_contents(), gfx::RectF(r.x, r.y, r.width, r.height));
  }
#endif
}

void Panel::Update() {
  if (page_)
    page_->Update(Model());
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
      } else if (update_action_ == "Download") {
        if (auto* target = DialogTarget(profile))
          NavigateTo(target,
                     GURL("https://github.com/SergeSerb2/open/releases"));
      } else {
        CheckForUpdate();
      }
    } else {
      for (const auto& link : kAboutLinks) {
        if (id == link.id) {
          if (auto* target = DialogTarget(profile))
            NavigateTo(target, GURL(link.url));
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
          GetPanels(target)->Show("about");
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
      } else {
        for (const auto& row : kSettings)
          if (id == row.id && row.pref)
            prefs()->SetBoolean(row.pref, !prefs()->GetBoolean(row.pref));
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
      if (prefs()->GetBoolean(kClosed))
        Restore(id);
      else
        NavigateTo(browser, GURL(id));
    } else if (section_ == "spaces") {
      auto* space = WindowSpaces::From(browser).Find(id);
      Dismiss();
      ActivateSpace(browser, *space);
    } else if (section_ == "downloads") {
      Dismiss();
      chrome::ExecuteCommand(browser, IDC_SHOW_DOWNLOADS);
    }
    return;
  }
  if (kind_ == "little") {
    if (id == "dismiss-intro") {
      prefs()->SetBoolean("open.little.intro_dismissed", true);
      Update();
    } else if (id.starts_with("container:")) {
      SwitchLittleContainer(browser, id.substr(10));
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
      auto color = SkColorSetA(rgb, 255);
      ThemeServiceFactory::GetForProfile(profile)->SetUserColor(color);
      auto& spaces = WindowSpaces::From(browser);
      auto* space = spaces.Find(spaces.active());
      auto channels = base::ListValue()
                          .Append(int(SkColorGetR(color)))
                          .Append(int(SkColorGetG(color)))
                          .Append(int(SkColorGetB(color)));
      auto primary = base::DictValue()
                         .Set("isPrimary", true)
                         .Set("c", std::move(channels));
      space->theme_json =
          base::WriteJson(base::DictValue().Set(
                              "gradientColors",
                              base::ListValue().Append(std::move(primary))))
              .value();
      spaces.UpdateSpace(browser, *space);
      accent_ = "#" + id;
    } else if (section_ == "block-ads" && (id == "block" || id == "allow")) {
      block_ads_ = id == "block";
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
  Advance({});
}

void Panel::Advance(const std::vector<uint32_t>& essentials) {
  if (kind_ != "welcome" || importing_)
    return;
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
    HostContentSettingsMapFactory::GetForProfile(profile_)
        ->SetDefaultContentSetting(
            ContentSettingsType::ADS,
            block_ads_ ? CONTENT_SETTING_BLOCK : CONTENT_SETTING_ALLOW);
  }
  if (section_ == "essentials") {
    essentials_.clear();
    for (auto index : essentials)
      if (index < std::size(kStarters) &&
          !std::ranges::contains(essentials_, index))
        essentials_.push_back(index);
  }
  if (step_ + 1 < std::size(kWelcome)) {
    section_ = kWelcome[++step_].id;
    Update();
    return;
  }
  auto* browser = window();
  auto* strip = browser->GetTabStripModel();
  auto* starter = strip->GetActiveTab();
  for (auto index : essentials_) {
    const auto& app = kStarters[index];
    GURL url(std::string("https://") + app.id + "/");
    auto* history = HistoryServiceFactory::GetForProfile(
        profile_, ServiceAccessType::EXPLICIT_ACCESS);
    history->AddPage(url, base::Time::Now(), {}, 0, GURL(), {},
                     ui::PAGE_TRANSITION_TYPED, history::SOURCE_BROWSED,
                     history::VisitResponseCodeCategory::kNot404, false);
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
  if (starter && !starter->IsPinned())
    (void)CreateFolder(browser, {starter}, "Open basics", nullptr);
  GetPanels(browser)->Dismiss();
}

void Panel::Back() {
  if (kind_ == "little") {
    chrome::ExecuteCommand(window(), IDC_BACK);
  } else if (kind_ == "welcome" && !importing_ && step_ > 1) {
    section_ = kWelcome[--step_].id;
    Update();
  }
}

void Panel::Dismiss() {
  if (kind_ == "settings" || kind_ == "about")
    GetWidget()->Close();
  else if (kind_ != "welcome" && kind_ != "little")
    GetPanels(window())->Dismiss();
}

Panel* FindDialog(Profile* profile, const std::string& kind) {
  auto& widget = Dialogs::For(profile).WidgetFor(kind);
  return widget && !widget->IsClosed()
             ? static_cast<Panel*>(widget->GetContentsView())
             : nullptr;
}

Panels::Panels(BrowserView* owner, views::View* host)
    : owner_(owner), host_(host) {
  changes_.Init(owner->browser()->GetProfile()->GetPrefs());
  changes_.Add("open.library.enabled", base::BindRepeating(
                                           [](Panels* panels) {
                                             if (panels->Find("library"))
                                               panels->Dismiss();
                                           },
                                           base::Unretained(this)));
  for (const auto* pref : {kLayout, kRight})
    changes_.Add(pref, base::BindRepeating(&Panels::LayoutChanged,
                                           base::Unretained(this)));
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&Panels::MaybeWelcome, weak_.GetWeakPtr()));
}
Panels::~Panels() = default;

void Panels::MaybeWelcome() {
  LayoutChanged();
  auto* profile = owner_->browser()->GetProfile();
  auto* prefs = profile->GetPrefs();
  auto* command = base::CommandLine::ForCurrentProcess();
  if (profile->IsOffTheRecord() || prefs->GetBoolean(kSeen) ||
      WindowSpaces::From(owner_->browser()).little() ||
      (command->HasSwitch("no-first-run") && !prefs->HasPrefPath(kSeen)) ||
      command->HasSwitch("kiosk"))
    return;
  prefs->SetBoolean(kSeen, true);
  if (command->HasSwitch("headless") && !command->HasSwitch("automation-socket"))
    return;
  owner_->GetWidget()->SetBounds(Centered(owner_, gfx::Size(1200, 720)));
  Show("welcome");
}

Panel* Panels::Find(const std::string& kind) const {
  if (kind == "settings" || kind == "about")
    return FindDialog(owner_->browser()->GetProfile(), kind);
  if (kind == "little")
    return little_;
  return overlay_ && overlay_->kind() == kind ? overlay_.get() : nullptr;
}

Panel* Panels::Show(const std::string& kind) {
  if (auto* site = site_control::SiteControlController::From(owner_->browser()))
    site->Close();
  if (kind == "settings" || kind == "about") {
    if (auto* dialog = FindDialog(owner_->browser()->GetProfile(), kind)) {
      dialog->GetWidget()->Activate();
      return dialog;
    }
    auto* profile = owner_->browser()->GetProfile()->GetOriginalProfile();
    auto& widget = Dialogs::For(profile).WidgetFor(kind);
    widget = std::make_unique<views::Widget>();
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
    params.name = kind == "settings" ? "Settings" : "About Open Desktop";
    auto* regular = RegularWindow(profile);
    const auto bounds = Centered(
        regular ? BrowserView::GetBrowserViewForBrowser(regular) : owner_.get(),
        kind == "settings" ? gfx::Size(760, 780) : gfx::Size(280, 398));
    widget->Init(std::move(params));
    // Set the DIP bounds once the native widget has its display scale.
    widget->SetBounds(bounds);
    auto* panel = widget->SetContentsView(
        std::make_unique<Panel>(profile, nullptr, kind));
    panel->Start();
    widget->Show();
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
  if (kind == "app-menu")
    PinPopover(owner_, PopoverOwner::kAppMenu, true);
  if (kind == "welcome")
    owner_->GetWidget()->OnSizeConstraintsChanged();
  overlay_->Start();
  owner_->InvalidateLayout();
  return overlay_;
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

bool Panels::ToggleLibrary(const std::string& section) {
  CloseTabContextMenu(owner_);
  auto* browser = owner_->browser();
  auto* prefs = browser->GetProfile()->GetPrefs();
  if (!prefs->GetBoolean("open.library.enabled") ||
      WindowSpaces::From(browser).little() || Find("welcome"))
    return false;
  auto* panel = Find("library");
  if (panel && (section.empty() || panel->section() == section)) {
    Dismiss();
    return true;
  }
  if (!panel)
    panel = Show("library");
  if (!section.empty())
    panel->SelectSection(section);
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
  const bool collapsed = prefs->GetString(kLayout) == "collapsed";
  if (auto* strip = owner_->vertical_tab_strip_region_view_for_testing())
    strip->InvalidateLayout();
  if (vertical && vertical->IsCollapsed() != collapsed)
    vertical->RequestCollapse(collapsed);
  if (overlay_)
    overlay_->Update();
  owner_->InvalidateLayout();
}

void Panels::TabChanged(content::WebContents* contents) {
  if (Find("library") || Find("app-menu"))
    Dismiss();
  if (little_)
    little_->Update();
}

}  // namespace open_desktop
