#include "open/panels.h"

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
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_live_tab_context.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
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
                          {"essentials", "Keep your favorites close"},
                          {"default-browser", "Open links here"},
                          {"finish", "You’re ready to browse"}});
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
    {"links", "little", "New Little Window"},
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
}  // namespace

std::string AppVersion() {
  return std::string(version_info::GetVersionNumber()) + " (" +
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

Panel::Panel(BrowserView* view, std::string kind)
    : PanelBase(view), kind_(std::move(kind)) {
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
    restore_ = TabRestoreServiceFactory::GetForProfile(window()->GetProfile());
    if (restore_) {
      restore_->AddObserver(this);
      restore_->LoadTabsFromLastSession();
    }
    section_ = prefs()->GetString(kLast);
    auto sections = Navigation();
    if (!HasSection(section_) || prefs()->GetList(kHidden).contains(section_))
      section_ = (*std::ranges::find_if(sections, [](const auto& row) {
                   return row->selected;
                 }))->id;
    changes_.Init(prefs());
    changes_.Add(kClosed, base::BindRepeating(&Panel::QueryHistory,
                                              base::Unretained(this)));
  } else if (kind_ == "welcome") {
    section_ = kWelcome[0].id;
  }
}

Panel::~Panel() {
  if (restore_)
    restore_->RemoveObserver(this);
}

BEGIN_METADATA(Panel)
END_METADATA

PrefService* Panel::prefs() const {
  return window()->GetProfile()->GetPrefs();
}

bool Panel::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if (kind_ == "about" && accelerator.key_code() == ui::VKEY_ESCAPE) {
    Dismiss();
    return true;
  }
  return PanelBase::AcceleratorPressed(accelerator);
}

void Panel::Start() {
  if (kind_ == "about")
    AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
  Load(GURL("chrome://open-sidebar/panels.html"));
  if (kind_ == "library")
    QueryHistory();
  if (kind_ != "little")
    RequestFocus();
}

PanelItems Panel::Navigation() const {
  PanelItems rows;
  if (kind_ == "library") {
    for (const auto& entry : kSections) {
      if (window()->GetProfile()->IsOffTheRecord() &&
          (std::string_view(entry.id) == "space-routing" ||
           std::string_view(entry.id) == "spaces"))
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
      window()->GetProfile(), ServiceAccessType::EXPLICIT_ACCESS);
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

mojom::PanelModelPtr Panel::Model() {
  auto model = mojom::PanelModel::New();
  model->kind = kind_;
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
    auto text = base::ToLowerASCII(label + " " + detail);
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
    if (section_ == "essentials") {
      for (uint32_t i = 0; i < std::size(kStarters); ++i)
        add(base::NumberToString(i), kStarters[i].text, kStarters[i].id,
            std::ranges::contains(essentials_, i));
    } else if (section_ == "search") {
      auto* service =
          TemplateURLServiceFactory::GetForProfile(window()->GetProfile());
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
    auto* tab = window()->GetTabStripModel()->GetActiveWebContents();
    model->back_enabled = tab && tab->GetController().CanGoBack();
    if (auto* regular = RegularWindow(window()->GetProfile())) {
      auto& spaces = WindowSpaces::From(regular);
      for (const auto& space : spaces.all())
        add(space.id, space.name, "", space.id == spaces.active());
    }
  } else if (kind_ == "about") {
    model->title = "Open Desktop";
    add("copy", AppVersion(), EngineVersion());
  } else if (kind_ == "site-control") {
    auto* tab = window()->GetTabStripModel()->GetActiveWebContents();
    model->title = tab->GetLastCommittedURL().GetHost();
    add("permissions", "Site permissions");
  } else if (kind_ == "app-menu") {
    add("site-control", "Site controls");
    add("library", "Library");
    add("settings", "Settings");
    add("about", "About Open Desktop");
  }
  return model;
}

void Panel::Update() {
  if (page_)
    page_->Update(Model());
}

void Panel::Activate(const std::string& id) {
  auto* browser = window();
  auto* profile = browser->GetProfile();
  if (kind_ == "about" && id == "copy") {
    CopyInfo();
    return;
  }
  if (kind_ == "settings" || (kind_ == "about" && id == "credits") ||
      (kind_ == "site-control" && id == "permissions")) {
    for (const auto& link : kLinks) {
      if (id == link.id) {
        if (kind_ != "about")
          Dismiss();
        NavigateTo(browser, GURL(std::string("chrome://") + link.text));
        return;
      }
    }
    if (kind_ == "settings") {
      if (id == "about")
        GetPanels(browser)->Show("about");
      else if (id == "little")
        OpenLittleWindow(profile, GURL(), "");
      else if (id == "routing") {
        Dismiss();
        GetPanels(browser)->ToggleLibrary("space-routing");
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
    AdoptLittleTabs(browser, id);
    return;
  }
  if (kind_ == "app-menu" && (id == "settings" || id == "about" ||
                              id == "library" || id == "site-control")) {
    Dismiss();
    if (id == "library")
      GetPanels(browser)->ToggleLibrary("");
    else
      GetPanels(browser)->Show(id);
    return;
  }
  if (kind_ == "welcome") {
    if (section_ == "colors") {
      constexpr auto colors = std::to_array<SkColor>(
          {0xff527966, 0xff556aac, 0xff996889, 0xffad6745});
      unsigned index;
      if (base::StringToUint(id, &index) && index < std::size(colors))
        ThemeServiceFactory::GetForProfile(profile)->SetUserColor(
            colors[index]);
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
    } else if (section_ == "import" && id == "import") {
      NavigateParams params(browser, GURL("chrome://settings/importData"),
                            ui::PAGE_TRANSITION_LINK);
      params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
      Navigate(&params);
    }
  }
}

void Panel::Advance(const std::vector<uint32_t>& essentials) {
  if (kind_ != "welcome")
    return;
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
    SetTabKind(tabs::TabInterface::GetFromContents(web), TabKind::kEssential);
  }
  if (starter && !starter->IsPinned())
    (void)CreateFolder(browser, {starter}, "Open basics", nullptr);
  GetPanels(browser)->Dismiss();
}

void Panel::Back() {
  if (kind_ == "little") {
    chrome::ExecuteCommand(window(), IDC_BACK);
  } else if (kind_ == "welcome" && step_ > 1) {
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
  for (auto* browser : GetAllBrowserWindowInterfaces()) {
    if (browser->GetProfile() == profile) {
      if (auto* panels = GetPanels(browser)) {
        if (auto* dialog = panels->Find(kind))
          return dialog;
      }
    }
  }
  return nullptr;
}

Panels::Panels(BrowserView* owner, views::View* host)
    : owner_(owner), host_(host) {
  changes_.Init(owner->browser()->GetProfile()->GetPrefs());
  for (const auto* pref : {kLayout, kRight})
    changes_.Add(pref, base::BindRepeating(&Panels::LayoutChanged,
                                           base::Unretained(this)));
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&Panels::MaybeWelcome, weak_.GetWeakPtr()));
}
Panels::~Panels() = default;

void Panels::MaybeWelcome() {
  auto* profile = owner_->browser()->GetProfile();
  auto* prefs = profile->GetPrefs();
  auto* command = base::CommandLine::ForCurrentProcess();
  if (profile->IsOffTheRecord() || prefs->GetBoolean(kSeen) ||
      WindowSpaces::From(owner_->browser()).little() ||
      (command->HasSwitch("no-first-run") && !prefs->HasPrefPath(kSeen)) ||
      command->HasSwitch("kiosk"))
    return;
  prefs->SetBoolean(kSeen, true);
  if (command->HasSwitch("headless"))
    return;
  owner_->GetWidget()->SetBounds(Centered(owner_, gfx::Size(1200, 720)));
  Show("welcome");
}

Panel* Panels::Find(const std::string& kind) const {
  if (kind == "settings" || kind == "about") {
    const auto& widget = kind == "settings" ? settings_ : about_;
    return widget && !widget->IsClosed()
               ? static_cast<Panel*>(widget->GetContentsView())
               : nullptr;
  }
  return overlay_ && overlay_->kind() == kind ? overlay_.get() : nullptr;
}

Panel* Panels::Show(const std::string& kind) {
  if (kind == "settings" || kind == "about") {
    if (auto* dialog = FindDialog(owner_->browser()->GetProfile(), kind)) {
      dialog->GetWidget()->Activate();
      return dialog;
    }
    auto& widget = kind == "settings" ? settings_ : about_;
    widget = std::make_unique<views::Widget>();
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
    params.name = kind == "settings" ? "Settings" : "About Open Desktop";
    params.bounds = Centered(
        owner_, kind == "settings" ? gfx::Size(760, 780) : gfx::Size(280, 300));
    widget->Init(std::move(params));
    auto* panel =
        widget->SetContentsView(std::make_unique<Panel>(owner_, kind));
    panel->Start();
    widget->Show();
    return panel;
  }
  Dismiss();
  overlay_ = host_->AddChildView(std::make_unique<Panel>(owner_, kind));
  overlay_->SetBoundsRect(host_->GetLocalBounds());
  if (kind == "site-control" || kind == "app-menu")
    PinPopover(owner_, true);
  overlay_->Start();
  owner_->InvalidateLayout();
  return overlay_;
}

void Panels::Dismiss() {
  if (!overlay_)
    return;
  auto kind = overlay_->kind();
  auto removed =
      host_->RemoveChildViewT(std::exchange(overlay_, nullptr).get());
  if (kind == "site-control" || kind == "app-menu")
    PinPopover(owner_, false);
  owner_->InvalidateLayout();
  if (auto* tab = owner_->browser()->GetTabStripModel()->GetActiveWebContents())
    tab->Focus();
}

bool Panels::ToggleLibrary(const std::string& section) {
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
  if (overlay_ && !Find("little") && !Find("welcome")) {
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
  if (vertical && vertical->IsCollapsed() != collapsed)
    vertical->RequestCollapse(collapsed);
  if (overlay_)
    overlay_->Update();
  owner_->InvalidateLayout();
}

void Panels::TabChanged(content::WebContents* contents) {
  if (Find("library") || Find("site-control") || Find("app-menu"))
    Dismiss();
  if (Find("little"))
    overlay_->Update();
}

}  // namespace open_desktop
