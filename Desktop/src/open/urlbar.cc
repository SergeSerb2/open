#include "open/urlbar.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/case_conversion.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/toolbar_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/common/webui_url_constants.h"
#include "components/ntp_tiles/custom_links_store.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_controller_config.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_provider_client.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "open/overlays.h"
#include "open/shortcuts.h"
#include "open/surfaces.h"
#include "open/tab_actions.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/url_util.h"

namespace open_desktop {
namespace {
using Kind = mojom::ResultKind;
using Mode = mojom::SearchMode;
using Scheme = ThemeService::BrowserColorScheme;
using Window = BrowserWindowInterface;
using Row = mojom::UrlbarResultPtr;
using Event = blink::WebInputEvent;

// Catalog and availability follow spec/ub-actions.md B2. Commands for surfaces
// without a browser implementation are excluded from the picker.
struct Action {
  std::string_view id;
  std::string_view title;
  int command = 0;
};
constexpr int kUnavailable = -1;
constexpr Action kActions[] = {
    {"compact-mode-toggle", "Toggle Compact Mode"},
    {"theme-picker", "Open Theme Picker", IDC_SHOW_CUSTOMIZE_CHROME_SIDE_PANEL},
    {"library", "Open Library"},
    {"new-split-view", "New Split View"},
    {"expand-view", "Expand current view"},
    {"new-space", "New Space"},
    {"new-folder", "New Folder"},
    {"collapse-folders", "Collapse All Folders"},
    {"expand-folders", "Expand All Folders"},
    {"copy-url", "Copy Current URL"},
    {"key_preferences", "Settings", IDC_OPTIONS},
    {"key_privatebrowsing", "Open Private Window", IDC_NEW_INCOGNITO_WINDOW},
    {"key_newNavigator", "Open New Window", IDC_NEW_WINDOW},
    {"blank-window", "New Blank Window"},
    {"little-window", "New Little Open Window"},
    {"pin-tab", "Pin Tab"},
    {"unpin-tab", "Unpin Tab"},
    {"space-routing", "Open Space Routing", kUnavailable},
    {"new-boost", "New Boost", kUnavailable},
    {"space-forward", "Next Space"},
    {"space-backward", "Previous Space"},
    {"close-tab", "Close Tab", IDC_CLOSE_TAB},
    {"key_restoreLastClosedTabOrWindowOrSession", "Reopen Closed Tab",
     IDC_RESTORE_TAB},
    {"duplicate-tab", "Duplicate Current Tab", IDC_DUPLICATE_TAB},
    {"pinned-tab-reset-shortcut", "Reset Pinned Tab"},
    {"key_reload", "Reload Tab", IDC_RELOAD},
    {"reload-no-cache", "Reload Tab Without Cache", IDC_RELOAD_BYPASSING_CACHE},
    {"next-tab", "Next Tab", IDC_SELECT_NEXT_TAB},
    {"previous-tab", "Previous Tab", IDC_SELECT_PREVIOUS_TAB},
    {"reset-zoom", "Reset Zoom Level", IDC_ZOOM_NORMAL},
    {"screenshot", "Capture Screenshot", IDC_SHARING_HUB_SCREENSHOT},
    {"tabs-right", "Toggle Tabs on right", kUnavailable},
    {"add-essential", "Add to Essentials"},
    {"remove-essential", "Remove from Essentials"},
    {"key_find", "Find in Page", IDC_FIND},
    {"key_openAddons", "Manage Extensions", IDC_MANAGE_EXTENSIONS},
    {"appearance-system", "Switch to Automatic Appearance"},
    {"appearance-light", "Switch to Light Mode"},
    {"appearance-dark", "Switch to Dark Mode"},
    {"printKb", "Print", IDC_PRINT},
};

Scheme Appearance(std::string_view id) {
  return id == "appearance-system"  ? Scheme::kSystem
         : id == "appearance-light" ? Scheme::kLight
                                    : Scheme::kDark;
}

bool Available(Window* window, const Action& action) {
  auto* tab = window->GetTabStripModel()->GetActiveTab();
  if (!tab || action.command == kUnavailable)
    return false;
  if (action.command)
    return chrome::SupportsCommand(window, action.command) &&
           chrome::IsCommandEnabled(window, action.command);
  auto id = action.id;
  auto& spaces = WindowSpaces::From(window);
  const auto& data = OpenTabData::From(tab);
  auto* profile = window->GetProfile();
  const bool locked = spaces.Locked(spaces.active());
  bool editable = !profile->IsOffTheRecord() && !tab->IsSplit() &&
                  !data.parent() && !data.lock_tab() && !locked;
  if (id == "new-split-view")
    return Urlbar::CanStage(window);
  if (id == "expand-view")
    return tab->IsSplit();
  if (id == "pin-tab")
    return editable && data.kind() == TabKind::kNormal;
  if (id == "unpin-tab")
    return editable && data.kind() == TabKind::kPinned;
  if (id == "add-essential")
    return editable && data.kind() != TabKind::kEssential;
  if (id == "remove-essential")
    return editable && data.kind() == TabKind::kEssential;
  if (id == "pinned-tab-reset-shortcut")
    return tab->IsPinned() && data.Changed(tab);
  if (id == "space-forward" || id == "space-backward")
    return spaces.all().size() > 1;
  if (id == "new-space")
    return !profile->IsOffTheRecord();
  if (id == "new-folder")
    return !locked && !profile->IsOffTheRecord();
  if (id == "collapse-folders" || id == "expand-folders") {
    if (locked)
      return false;
    return std::ranges::any_of(spaces.folders(), [&](const Folder& f) {
      return f.space == spaces.active() &&
             f.collapsed == (id == "expand-folders");
    });
  }
  if (id.starts_with("appearance-"))
    return ThemeServiceFactory::GetForProfile(profile)
               ->GetBrowserColorScheme() != Appearance(id);
  return true;
}

// Only decode parameter names for comparison. Keep the bytes, ordering and
// multiplicity of all retained fields, including signed values and the
// fragment.
GURL StripTracking(const GURL& url) {
  if (!url.SchemeIsHTTPOrHTTPS() || !url.has_query())
    return url;
  constexpr std::string_view trackers[] = {"utm_source",
                                           "utm_medium",
                                           "utm_campaign",
                                           "utm_term",
                                           "utm_content",
                                           "utm_id",
                                           "utm_source_platform",
                                           "utm_creative_format",
                                           "utm_marketing_tactic",
                                           "fbclid",
                                           "gclid",
                                           "dclid",
                                           "mc_eid",
                                           "mc_cid",
                                           "msclkid",
                                           "igshid"};
  auto fields = base::SplitStringPiece(url.query(), "&", base::KEEP_WHITESPACE,
                                       base::SPLIT_WANT_ALL);
  if (!std::erase_if(fields, [&](std::string_view field) {
        auto key = base::UnescapeURLComponent(field.substr(0, field.find('=')),
                                              base::UnescapeRule::NORMAL);
        return std::ranges::contains(trackers, base::ToLowerASCII(key));
      }))
    return url;
  const std::string query = base::JoinString(fields, "&");
  GURL::Replacements change;
  if (fields.empty())
    change.ClearQuery();
  else
    change.SetQueryStr(query);
  return url.ReplaceComponents(change);
}

void CopyUrl(Window* window, bool markdown) {
  bool strip =
      window->GetProfile()->GetPrefs()->GetBoolean("open.strip_on_share");
  std::vector<std::u16string> urls;
  for (auto* tab : *window->GetTabStripModel()) {
    if (!tab->IsSelected())
      continue;
    auto value = base::UTF8ToUTF16(
        (strip ? StripTracking(tab->GetURL()) : tab->GetURL()).spec());
    urls.push_back(markdown ? u"[" + tab->GetTitle() + u"](" + value + u")"
                            : value);
  }
  ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
  writer.WriteText(base::JoinString(urls, u"\n"));
}

// Scoring constants from the measured behavior in ub-actions B4.
int Score(std::u16string_view query, std::u16string_view label) {
  if (query.empty())
    return 100;
  if (query == label)
    return 1000000;
  if (label.starts_with(query))
    return 100000 + query.size();
  int score = 0;
  size_t next = 0;
  int consecutive = 0;
  for (char16_t c : query) {
    size_t pos = label.find(c, next);
    if (pos == label.npos)
      return 0;
    score += 10;
    if (!pos || std::u16string_view(u" -_").contains(label[pos - 1]))
      score += 15;
    if (next && pos == next)
      score += 20 * (++consecutive);
    else {
      consecutive = 0;
      if (next)
        score -= std::min<size_t>(pos - next, 10);
    }
    next = pos + 1;
  }
  return score;
}

std::vector<Row> Actions(Window* window,
                         Mode mode,
                         const std::u16string& text) {
  auto query = base::i18n::ToLower(text);
  const bool global = mode == Mode::kNone;
  if (global && (!window->GetProfile()->GetPrefs()->GetBoolean(
                     "open.urlbar.quick_actions") ||
                 query.size() < 3 || query.size() >= 2048 ||
                 url::FindAndCompareScheme(query, "http", nullptr) ||
                 url::FindAndCompareScheme(query, "https", nullptr) ||
                 query.contains(u"://")))
    return {};
  const auto& learned =
      window->GetProfile()->GetPrefs()->GetDict("open.action_scores");
  struct Candidate {
    int score;
    int priority;
    Row row;
  };
  std::vector<Candidate> choices;
  auto add = [&](Kind kind, std::string id, std::string title,
                 std::optional<std::string> badge = {},
                 std::optional<std::string> icon = {},
                 std::optional<std::string> shortcut = {}) {
    int score = Score(
        query, base::i18n::ToLower(base::UTF8ToUTF16(badge ? *badge : title)));
    if (score <= (global ? 92 : 30))
      return;
    auto row = mojom::UrlbarResult::New();
    row->id = id;
    row->kind = kind;
    row->title = title;
    row->badge = badge;
    row->icon = icon;
    row->shortcut = shortcut;
    choices.push_back({score, learned.FindInt(id).value_or(0), std::move(row)});
  };
  if (mode != Mode::kSpaces) {
    for (const auto& action : kActions) {
      if (!Available(window, action))
        continue;
      std::optional<std::string> shortcut;
      ui::Accelerator key;
      auto id = action.id;
      if (id == "pin-tab" || id == "unpin-tab")
        id = "toggle-pin-tab";
      else if (id == "new-split-view")
        id = "new-empty-split-view";
      else if (id == "library")
        id = "library-toggle";
      else if (id == "blank-window")
        id = "new-unsynced-window";
      else if (id == "little-window")
        id = "new-little-window";
      if (const auto* binding = FindShortcut(id))
        shortcut = binding->Chord(true);
      else if (action.command &&
               GetAcceleratorForCommandId(action.command, &key))
        shortcut = base::UTF16ToUTF8(key.GetShortcutText());
      add(Kind::kAction, std::string(action.id), std::string(action.title), {},
          {}, shortcut);
    }
    if (auto* container = ExtensionsContainer::From(*window)) {
      for (const auto& id :
           ToolbarActionsModel::Get(window->GetProfile())->action_ids()) {
        auto* ext = container->GetActionForId(id);
        if (ext &&
            ext->IsEnabled(window->GetTabStripModel()->GetActiveWebContents()))
          add(Kind::kExtension, id, "Extension",
              base::UTF16ToUTF8(ext->GetActionName()));
      }
    }
  }
  auto& spaces = WindowSpaces::From(window);
  if (!window->GetProfile()->IsOffTheRecord()) {
    for (const auto& space : spaces.all())
      if (space.id != spaces.active())
        add(Kind::kSpace, space.id, "Focus on", space.name, space.icon);
  }
  std::ranges::stable_sort(choices, std::greater<>(), &Candidate::score);
  const size_t limit = global ? 5 : 99;
  if (choices.size() > limit)
    choices.resize(limit);
  std::ranges::stable_sort(choices, std::greater<>(), &Candidate::priority);
  std::vector<Row> rows;
  for (auto& c : choices) {
    rows.push_back(std::move(c.row));
  }
  return rows;
}

// Sidebar suggestions have their own matching rules. A custom label replaces
// the document title, and every token must occur in that one label.
bool CanSwitch(Window* window, tabs::TabInterface* tab) {
  auto* active = window->GetTabStripModel()->GetActiveTab();
  const auto& url = tab->GetContents()->GetLastCommittedURL();
  const auto& data = OpenTabData::From(tab);
  return active && !IsActiveInWindow(window, tab) && url.is_valid() &&
         url == tab->GetContents()->GetVisibleURL() &&
         url != active->GetContents()->GetLastCommittedURL() &&
         !data.parent() && data.Visible(WindowSpaces::From(window)) &&
         (data.custom_title().empty() ||
          SidebarUI::IsLabelUrlCurrent(tab->GetContents()));
}

std::string FolderPath(WindowSpaces& spaces, const Folder& folder) {
  std::vector<std::string> path;
  for (auto* f = &folder; f;
       f = f->parent ? spaces.FindFolder(*f->parent) : nullptr) {
    path.push_back(f->name);
  }
  path.push_back(spaces.Find(folder.space)->name);
  std::ranges::reverse(path);
  return base::JoinString(path, " / ");
}

const Folder* CurrentFolder(WindowSpaces& spaces,
                            const mojom::UrlbarResult& row) {
  const auto* folder = spaces.FindFolder(row.id);
  if (!folder || spaces.Locked(folder->space) || !spaces.Find(folder->space) ||
      FolderPath(spaces, *folder) != row.badge)
    return nullptr;
  return folder;
}

void RevealFolder(Window* window, const mojom::UrlbarResult& row) {
  auto& spaces = WindowSpaces::From(window);
  const auto* folder = CurrentFolder(spaces, row);
  if (!folder)
    return;
  const auto space = folder->space;
  ActivateSpace(window, *spaces.Find(space));
  // Switching can transfer tabs between windows. Resolve the path again
  // before expanding anything in the destination.
  folder = CurrentFolder(spaces, row);
  if (!folder || spaces.active() != space || folder->space != space)
    return;
  std::vector<std::string> ancestors;
  for (auto* f = folder; f;
       f = f->parent ? spaces.FindFolder(*f->parent) : nullptr) {
    ancestors.push_back(f->id);
  }
  std::ranges::reverse(ancestors);
  for (const auto& ancestor : ancestors) {
    const auto* current = spaces.FindFolder(ancestor);
    if (!current || current->space != space || spaces.Locked(space))
      return;
    spaces.SetFolderCollapsed(window, ancestor, false);
  }
  auto* sidebar = VisibleSidebar(BrowserView::GetBrowserViewForBrowser(window));
  if (sidebar) {
    if (auto* ui = SidebarUI::ForContents(sidebar->web_contents()))
      ui->RevealFolder(row.id);
  }
}

// A staged choice must be insertable without dissolving another group or
// moving an existing tab out of its Folder.
bool CanFill(tabs::TabInterface* anchor, tabs::TabInterface* tab) {
  const auto& data = OpenTabData::From(tab);
  return anchor != tab && !tab->IsSplit() && !data.parent() && !data.glance() &&
         !data.live_folder_item_id() && data.kind() != TabKind::kEssential &&
         tab->IsPinned() == anchor->IsPinned() &&
         data.folder() == OpenTabData::From(anchor).folder() &&
         data.space() == OpenTabData::From(anchor).space();
}

void AddSidebarResults(Window* window,
                       bool staged,
                       const std::u16string& text,
                       const std::set<GURL>& open_urls,
                       std::vector<Row>& rows) {
  auto* profile = window->GetProfile();
  if (profile->IsOffTheRecord() ||
      !profile->GetPrefs()->GetBoolean("open.urlbar.suggest_openpage"))
    return;

  const auto lower = base::i18n::ToLower(text);
  const auto tokens =
      base::SplitStringPiece(lower, base::kWhitespaceUTF16,
                             base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  if (tokens.empty())
    return;
  size_t length = 0;
  for (auto token : tokens)
    length += token.size();
  auto score = [&](std::u16string_view title) {
    auto label = base::i18n::ToLower(title);
    for (auto token : tokens) {
      if (!label.contains(token))
        return 0.0;
    }
    return static_cast<double>(length) / label.size();
  };

  const size_t limit = AutocompleteResult::GetMaxMatches();
  if (limit < 2)
    return;
  size_t next = std::min<size_t>(1, rows.size());
  for (auto* tab : SidebarTabs(window)) {
    if (!CanSwitch(window, tab) ||
        (staged && !CanFill(window->GetTabStripModel()->GetActiveTab(), tab)))
      continue;
    const auto& data = OpenTabData::From(tab);
    const auto title = data.Title(tab);
    const auto& url = tab->GetURL();
    if (!score(title) &&
        !(open_urls.contains(url) && score(base::UTF8ToUTF16(url.spec()))))
      continue;
    auto row = mojom::UrlbarResult::New();
    row->kind = Kind::kSwitchTab;
    row->tab_id = OpenTabData::Id(tab);
    row->id = "tab:" + *row->tab_id + ":" + url.spec();
    row->title = base::UTF16ToUTF8(title);
    row->url = url.spec();
    if (url.SchemeIsHTTPOrHTTPS())
      row->favicon = "chrome://favicon2/?size=16&scale_factor=2x&page_url=" +
                     base::EscapeQueryParamValue(url.spec(), false);
    // Keep the heuristic, but do not repeat a matching history suggestion.
    auto duplicates = std::remove_if(
        rows.begin() + next, rows.end(),
        [&](const Row& existing) { return existing->url == row->url; });
    rows.erase(duplicates, rows.end());
    rows.insert(rows.begin() + next++, std::move(row));
    if (next >= limit)
      break;
  }

  auto& spaces = WindowSpaces::From(window);
  struct Match {
    double score;
    raw_ptr<const Folder> folder;
  };
  std::vector<Match> folders;
  for (const auto& folder : spaces.folders()) {
    if (spaces.Locked(folder.space) || !spaces.Find(folder.space))
      continue;
    if (double value = score(base::UTF8ToUTF16(folder.name)))
      folders.push_back({value, &folder});
  }
  std::ranges::stable_sort(folders, std::greater<>(), &Match::score);
  if (folders.empty() && next <= 1)
    return;
  next = 0;
  for (const auto& match : folders) {
    // Full matches follow the heuristic. Weaker matches occupy progressively
    // later slots. Resolve ties in sidebar order, including a short popup.
    size_t slot =
        1 + std::lround((1 - std::min(1.0, match.score)) * (limit - 2));
    next = std::min(rows.size(), std::max(next, slot));
    if (next >= limit)
      break;
    auto row = mojom::UrlbarResult::New();
    row->kind = Kind::kFolder;
    row->id = match.folder->id;
    row->title = "Open";
    row->badge = FolderPath(spaces, *match.folder);
    rows.insert(rows.begin() + next++, std::move(row));
  }
  if (rows.size() > limit)
    rows.resize(limit);
}

bool IsAction(Kind kind) {
  return kind == Kind::kAction || kind == Kind::kSpace ||
         kind == Kind::kExtension;
}

const char* Type(Kind kind) {
  switch (kind) {
    case Kind::kSpace:
      return "space";
    case Kind::kAction:
    case Kind::kExtension:
      return "action";
    case Kind::kTopSite:
      return "top-site";
    case Kind::kSearch:
      return "search";
    case Kind::kSwitchTab:
      return "tab";
    case Kind::kFolder:
      return "folder";
    default:
      return "url";
  }
}
}  // namespace

bool Urlbar::Implements(std::string_view id) {
  auto it = std::ranges::find(kActions, id, &Action::id);
  return id == "copy-url-markdown" ||
         (it != std::end(kActions) && it->command != kUnavailable);
}

bool Urlbar::CanOpen(Window* window, bool newtab) {
  auto* tab = window->GetTabStripModel()->GetActiveTab();
  if (!tab)
    return false;
  const auto& spaces = WindowSpaces::From(window);
  const auto& data = OpenTabData::From(tab);
  // An Essential stays usable when the Space locks, but new tabs would
  // belong to the locked Space. An unlocked Space may also have a blank.
  return !data.Locked(spaces) &&
         (!spaces.Locked(spaces.active()) ||
          (!newtab && data.kind() == TabKind::kEssential));
}

bool Urlbar::Run(BrowserView* owner, std::string_view id) {
  auto* window = owner->browser();
  auto* tab = window->GetTabStripModel()->GetActiveTab();
  if (id == "copy-url" || id == "copy-url-markdown") {
    CopyUrl(window, id == "copy-url-markdown");
    ShowToast(owner, "copy-url", "Copied current URL!");
    return true;
  }
  auto it = std::ranges::find(kActions, id, &Action::id);
  if (it == std::end(kActions) || !Available(window, *it))
    return false;
  if (it->command)
    return chrome::ExecuteCommand(window, it->command);
  auto& spaces = WindowSpaces::From(window);
  if (id == "new-split-view")
    return RunAction(window, "new-empty-split-view");
  if (id == "new-folder")
    return CreateFolder(window, {}, "New Folder", nullptr).has_value();
  if (id == "new-space") {
    auto space = spaces.Create(window, "New Space", std::nullopt);
    ActivateSpace(window, *spaces.Find(space));
  } else if (id == "collapse-folders" || id == "expand-folders") {
    for (const auto& f : spaces.folders())
      if (f.space == spaces.active())
        spaces.SetFolderCollapsed(window, f.id, id == "collapse-folders");
  } else if (id == "space-forward" || id == "space-backward") {
    return HandleSpaceShortcut(
        window,
        ui::Accelerator(id == "space-forward" ? ui::VKEY_RIGHT : ui::VKEY_LEFT,
                        GetSpaceShortcutModifiers().cycle));
  } else if (id == "pin-tab" || id == "unpin-tab" || id == "add-essential" ||
             id == "remove-essential") {
    return SetTabKind(tab, id == "pin-tab"         ? TabKind::kPinned
                           : id == "add-essential" ? TabKind::kEssential
                                                   : TabKind::kNormal)
        .empty();
  } else if (id == "pinned-tab-reset-shortcut")
    ResetPin(tab, false);
  else if (id == "expand-view")
    RemovePane(tab);
  else if (id == "blank-window")
    return OpenUnsyncedWindow(window->GetProfile()) != nullptr;
  else if (id.starts_with("appearance-"))
    ThemeServiceFactory::GetForProfile(window->GetProfile())
        ->SetBrowserColorScheme(Appearance(id));
  else
    return false;
  return true;
}

bool Urlbar::CanStage(Window* window) {
  auto& spaces = WindowSpaces::From(window);
  if (window->GetType() != Window::TYPE_NORMAL || spaces.little() ||
      !spaces.placeholder_tab().empty() || !CanOpen(window, true))
    return false;
  auto* bar = FloatingUrlbar(BrowserView::GetBrowserViewForBrowser(window));
  auto* active = window->GetTabStripModel()->GetActiveTab();
  const auto& data = OpenTabData::From(active);
  return !(bar && bar->staged()) && data.Visible(spaces) && !data.parent() &&
         !data.glance() && !data.live_folder_item_id() &&
         data.kind() != TabKind::kEssential &&
         (!active->IsSplit() || SplitPanes(active).size() < 4);
}

// Only the picker owns the reservation. Keep identities across input and
// navigation, and resolve the live group again before changing the strip.
struct Urlbar::PendingSplit {
  PendingSplit(tabs::TabInterface* active, std::string_view layout)
      : space(OpenTabData::From(active).space()), layout(layout) {
    for (auto* pane : active->IsSplit() ? SplitPanes(active) : Panes{active}) {
      ids.push_back(OpenTabData::Id(pane));
      if (pane == active)
        index = ids.size();
    }
    CHECK_GT(index, 0u);
  }

  Panes Resolve(Window* window) const {
    auto& spaces = WindowSpaces::From(window);
    auto* anchor = OpenTabData::Find(ids[index - 1]);
    if (!anchor || anchor->GetBrowserWindowInterface() != window ||
        !spaces.placeholder_tab().empty() || spaces.active() != space ||
        spaces.Locked(space) ||
        (anchor->IsSplit() && SplitLayout(anchor) != layout))
      return {};
    auto panes = anchor->IsSplit() ? SplitPanes(anchor) : Panes{anchor};
    if (panes.size() != ids.size())
      return {};
    for (size_t i = 0; i < panes.size(); ++i) {
      const auto& data = OpenTabData::From(panes[i]);
      if (OpenTabData::Id(panes[i]) != ids[i] || !data.Visible(spaces) ||
          data.parent() || data.glance() || data.kind() == TabKind::kEssential ||
          data.live_folder_item_id())
        return {};
    }
    return panes;
  }

  bool Current(Window* window) const {
    auto panes = Resolve(window);
    return !panes.empty() &&
           window->GetTabStripModel()->GetActiveTab() == panes[index - 1];
  }

  void Fill(Window* window, tabs::TabInterface* tab) const {
    auto panes = Resolve(window);
    if (panes.empty() || tab->GetBrowserWindowInterface() != window ||
        !CanFill(panes[index - 1], tab))
      return;
    panes.insert(panes.begin() + index, tab);
    if (CreateSplit(std::move(panes), layout).empty())
      ActivateTab(tab);
  }

  const std::string space;
  const std::string layout;
  std::vector<std::string> ids;
  size_t index = 0;
};

Urlbar::Urlbar(BrowserView* owner, bool newtab, uint32_t session)
    : UrlbarBase(owner), session_(session) {
  model_->newtab = newtab;
  auto* prefs = window()->GetProfile()->GetPrefs();
  model_->acrylic = prefs->GetBoolean("open.theme.acrylic_urlbar");
  model_->show_spaces = !window()->GetProfile()->IsOffTheRecord() &&
                        !prefs->GetBoolean("open.urlbar.hide_one_offs") &&
                        prefs->GetBoolean("open.urlbar.shortcuts.spaces");
  auto* client = owner->GetLocationBarView()->GetOmniboxController()->client();
  autocomplete_ = std::make_unique<AutocompleteController>(
      client->CreateAutocompleteProviderClient(),
      AutocompleteControllerConfig{
          .provider_types = AutocompleteClassifier::DefaultOmniboxProviders()});
  autocomplete_->AddObserver(this);
}
Urlbar::~Urlbar() {
  autocomplete_->RemoveObserver(this);
  if (auto* slot = slot_.view(); slot && slot->parent()) {
    auto removed = slot->parent()->RemoveChildViewT(slot);
  }
}
OmniboxView* Urlbar::field() const {
  return owner()->GetLocationBarView()->GetOmniboxView();
}

void Urlbar::Open(const std::u16string& value, std::string_view split_layout) {
  if (!split_layout.empty()) {
    split_ = std::make_unique<PendingSplit>(
        window()->GetTabStripModel()->GetActiveTab(), split_layout);
    auto slot = std::make_unique<EmptySplitPane>(
        split_->index, split_->ids.size() + 1, split_layout);
    slot_.SetView(owner()->multi_contents_view()->AddChildView(std::move(slot)));
    strip_.Observe(window()->GetTabStripModel());
  }
  Load(GURL("chrome://open-sidebar/overlays/urlbar/urlbar.html"));
  field()->SetFocus(false);
  field()->SetUserText(value, false);
  field()->SelectAll(false);
  Edit();
  spaces_changed_ = WindowSpaces::From(window()).Observe(
      base::BindRepeating(&Urlbar::SpacesChanged, base::Unretained(this)));
}
void Urlbar::Edit() {
  std::u16string value = field()->GetText();
  if (model_->mode == Mode::kNone && value.starts_with(u"` ") &&
      window()->GetProfile()->GetPrefs()->GetBoolean(
          "open.urlbar.shortcuts.spaces")) {
    model_->mode = Mode::kSpaces;
    value.erase(0, 2);
    field()->SetUserText(value, false);
  }
  model_->value = base::UTF16ToUTF8(value);
  selected_.clear();
  select_default_ = true;
  if (model_->mode == Mode::kNone) {
    auto* client =
        owner()->GetLocationBarView()->GetOmniboxController()->client();
    AutocompleteInput input(value, client->GetPageClassification(false),
                            client->GetSchemeClassifier());
    input.set_prevent_inline_autocomplete(true);
    input.set_current_url(client->GetURL());
    if (value.empty())
      input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
    // Start publishes synchronous results through OnResultChanged.
    autocomplete_->Start(input);
  } else {
    autocomplete_->Stop(AutocompleteStopReason::kClobbered);
    Refresh();
  }
}

void Urlbar::OnResultChanged(AutocompleteController*, bool) {
  if (model_->mode == Mode::kNone)
    Refresh();
}

void Urlbar::OnTabStripModelChanged(TabStripModel*,
                                   const TabStripModelChange&,
                                   const TabStripSelectionChange&) {
  // A background pane can close without an active-tab change. Validate
  // after the strip finishes rebuilding the group. Replacing the picker
  // destroys this timer with it.
  strip_changed_.Start(FROM_HERE, base::TimeDelta(), this,
                       &Urlbar::SpacesChanged);
}

void Urlbar::OnTabStripModelDestroyed(TabStripModel*) {
  strip_changed_.Stop();
  strip_.Reset();
}

void Urlbar::SpacesChanged() {
  if (WindowSpaces::From(window()).closing())
    return;
  // Lock Now in a peer can hide results without changing this window's tab
  // or causing another autocomplete notification.
  if (!CanOpen(window(), newtab()) || (split_ && !split_->Current(window()))) {
    CloseUrlbar(owner(), false);
    return;
  }
  Refresh();
}

void Urlbar::Refresh() {
  const auto text = base::UTF8ToUTF16(model_->value);
  auto rows = Actions(window(), model_->mode, text);
  if (model_->mode == Mode::kNone) {
    std::vector<Row> suggestions;
    std::map<std::string, int> occurrences;
    std::set<GURL> open_urls;
    std::set<GURL> pinned;
    auto* profile = window()->GetProfile();
    if (text.empty() && !profile->IsOffTheRecord()) {
      auto* prefs = profile->GetPrefs();
      ntp_tiles::CustomLinksStore store(prefs);
      for (const auto& link : store.RetrieveLinks()) {
        if (link.is_most_visited || !link.url.SchemeIsHTTPOrHTTPS() ||
            !pinned.insert(link.url).second ||
            !prefs->GetBoolean("open.urlbar.show_pinned"))
          continue;
        auto row = mojom::UrlbarResult::New();
        row->kind = Kind::kTopSite;
        row->id = "site:" + link.url.spec();
        row->title = base::UTF16ToUTF8(link.title);
        row->url = link.url.spec();
        suggestions.push_back(std::move(row));
      }
    }
    for (const auto& match : autocomplete_->result()) {
      const auto& url = match.destination_url;
      if (!url.is_valid() || url.SchemeIs("javascript") || pinned.contains(url))
        continue;
      const bool open = match.type == omnibox::AutocompleteMatchType::kOpenTab;
      if (open || match.has_tab_match.value_or(false))
        open_urls.insert(url);
      // Rebuild open-tab results from the active Space below.
      if (open)
        continue;
      auto row = mojom::UrlbarResult::New();
      // Different providers can emit the same URL. Keep distinct DOM keys
      // even for repeated matches of the same type and destination.
      auto key =
          base::NumberToString(static_cast<int>(match.type)) + ":" + url.spec();
      row->id = "url:" + base::NumberToString(occurrences[key]++) + ":" + key;
      bool search = AutocompleteMatch::IsSearchType(match.type);
      row->kind = search ? Kind::kSearch
                  : match.type == omnibox::AutocompleteMatchType::kBookmarkTitle
                      ? Kind::kBookmark
                  : model_->value.empty() ? Kind::kTopSite
                                          : Kind::kHistory;
      row->title = base::UTF16ToUTF8(search || match.description.empty()
                                         ? match.contents
                                         : match.description);
      row->url = url.spec();
      if (!search && url.SchemeIsHTTPOrHTTPS())
        row->favicon = "chrome://favicon2/?size=16&scale_factor=2x&page_url=" +
                       base::EscapeQueryParamValue(url.spec(), false);
      suggestions.push_back(std::move(row));
    }
    const auto& learned =
        window()->GetProfile()->GetPrefs()->GetDict("open.action_scores");
    size_t next = 0;
    for (auto& row : rows) {
      int priority = learned.FindInt(row->id).value_or(0);
      size_t slot = priority > 0 ? 0 : std::max(1, -priority);
      next = std::min(suggestions.size(), std::max(next, slot));
      suggestions.insert(suggestions.begin() + next++, std::move(row));
    }
    if (text.empty() &&
        suggestions.size() > AutocompleteResult::GetMaxMatches(true))
      suggestions.resize(AutocompleteResult::GetMaxMatches(true));
    AddSidebarResults(window(), staged(), text, open_urls, suggestions);
    rows = std::move(suggestions);
  }
  model_->results = std::move(rows);
  // A missing selection stays unselected until the next edit or explicit
  // selection. Never submit a different destination at the old index.
  if (!selected_.empty() &&
      !std::ranges::contains(model_->results, selected_,
                             &mojom::UrlbarResult::id))
    selected_.clear();
  if (select_default_ && !model_->results.empty() &&
      ((model_->mode == Mode::kCommands && field()->GetText().size() > 1) ||
       (model_->mode == Mode::kNone && !model_->value.empty()))) {
    selected_ = model_->results.front()->id;
    select_default_ = false;
  }
  Update();
}

void Urlbar::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  UrlbarBase::OnBoundsChanged(previous_bounds);
  if (page_)
    Update();
}

void Urlbar::Update() {
  auto* location = owner()->GetLocationBarView();
  const auto frame = GetFrameMode(owner());
  const auto& behavior =
      window()->GetProfile()->GetPrefs()->GetString("open.urlbar.behavior");
  model_->single_toolbar = !frame.horizontal;
  model_->anchor.reset();
  if (!staged() && behavior == "default" && !frame.little &&
      !owner()->IsFullscreen()) {
    auto bounds = location->GetBoundsInScreen();
    bounds.Offset(-GetBoundsInScreen().OffsetFromOrigin());
    model_->anchor = mojom::SolidRect::New(bounds.x(), bounds.y(),
                                           bounds.width(), bounds.height());
  }
  auto range = field()->GetSelectionBounds();
  model_->start = range.GetMin();
  model_->end = range.GetMax();
  for (auto& row : model_->results)
    row->selected = row->id == selected_;
  if (page_)
    page_->Update(model_.Clone());
}
void Urlbar::FocusField(uint32_t start, uint32_t end) {
  if (start > end || end > field()->GetText().size())
    return;
  field()->SetFocus(false);
  field()->SetSelectionBounds(gfx::Range(start, end));
  Update();
}
void Urlbar::SelectResult(const std::string& id) {
  if (!std::ranges::contains(model_->results, id, &mojom::UrlbarResult::id))
    return;
  selected_ = id;
  select_default_ = false;
  Update();
}
void Urlbar::ClearSearchMode() {
  field()->SetFocus(false);
  model_->mode = Mode::kNone;
  Edit();
}
void Urlbar::SearchSpaces() {
  if (!model_->show_spaces)
    return;
  field()->SetFocus(false);
  model_->mode = Mode::kSpaces;
  Edit();
}

void Urlbar::ShowNotification(std::string title,
                              std::string description,
                              std::vector<Button> buttons) {
  buttons_ = std::move(buttons);
  std::vector<std::string> labels;
  for (const auto& button : buttons_)
    labels.push_back(button.label);
  model_->notification = mojom::UrlbarNotification::New(
      ++revision_, std::move(title), std::move(description), std::move(labels));
  Update();
}

void Urlbar::ClickNotification(uint32_t revision, uint32_t index) {
  if (revision != revision_ || index >= buttons_.size())
    return;
  auto callback = std::move(buttons_[index].callback);
  buttons_.clear();
  model_->notification.reset();
  field()->SetFocus(false);
  Update();
  // The callback may close this address bar or its window.
  std::move(callback).Run();
}

void Urlbar::Dismiss() {
  CloseUrlbar(owner(), true);
}

bool Urlbar::Key(int code, int mods) {
  if (field()->IsImeShowingPopup())
    return false;
  if (!mods && code == ui::VKEY_ESCAPE) {
    Dismiss();
    return true;
  }
  if (!mods && code == ui::VKEY_TAB && field()->GetText().empty()) {
    model_->mode =
        model_->mode == Mode::kCommands ? Mode::kNone : Mode::kCommands;
    Edit();
    return true;
  }
  if (!mods && code == ui::VKEY_BACK && model_->mode != Mode::kNone &&
      model_->value.empty()) {
    ClearSearchMode();
    return true;
  }
  bool next = (!mods && code == ui::VKEY_DOWN) ||
              (mods == Event::kControlKey && code == ui::VKEY_N);
  bool prev = (!mods && code == ui::VKEY_UP) ||
              (mods == Event::kControlKey && code == ui::VKEY_P);
  if (next || prev ||
      (code == ui::VKEY_TAB && (!mods || mods == Event::kShiftKey))) {
    auto& rows = model_->results;
    if (!rows.empty()) {
      auto it = std::ranges::find(rows, selected_, &mojom::UrlbarResult::id);
      if (prev || mods == Event::kShiftKey) {
        if (it == rows.begin())
          it = rows.end();
        --it;
      } else if (it == rows.end() || ++it == rows.end()) {
        it = rows.begin();
      }
      SelectResult((*it)->id);
    }
    return true;
  }
  if (code == ui::VKEY_RETURN) {
    if (!selected_.empty())
      Accept(selected_, mods);
    else if (select_default_ && model_->mode == Mode::kSpaces &&
             !model_->results.empty())
      PickResult(model_->results.front()->id);
    return true;
  }
  return false;
}

void Urlbar::PickResult(const std::string& id) {
  Accept(id, 0);
}

void Urlbar::Accept(const std::string& id, int mods) {
  auto it = std::ranges::find_if(model_->results,
                                 [&](const Row& row) { return row->id == id; });
  if (it == model_->results.end())
    return;
  auto picked = (*it).Clone();
  auto* browser = window();
  auto* view = owner();
  const bool newtab = model_->newtab;
  if (!CanOpen(browser, newtab) || (split_ && !split_->Current(browser))) {
    CloseUrlbar(view, false);
    return;
  }
  auto* prefs = browser->GetProfile()->GetPrefs();
  if ((picked->kind == Kind::kFolder || picked->kind == Kind::kSwitchTab) &&
      !prefs->GetBoolean("open.urlbar.suggest_openpage"))
    return;
  if (picked->kind == Kind::kFolder &&
      !CurrentFolder(WindowSpaces::From(browser), *picked))
    return;
  // Check availability before a modifier can turn a stale command into a
  // navigation. Run() checks again after the popup closes.
  if (picked->kind == Kind::kAction) {
    auto action = std::ranges::find(kActions, picked->id, &Action::id);
    if (action == std::end(kActions) || !Available(browser, *action))
      return;
  }
  if (picked->kind == Kind::kSwitchTab) {
    auto* tab = OpenTabData::Find(*picked->tab_id);
    if (!tab || !std::ranges::contains(SidebarTabs(browser), tab) ||
        !CanSwitch(browser, tab) || tab->GetURL().spec() != picked->url ||
        (split_ && !CanFill(browser->GetTabStripModel()->GetActiveTab(), tab))) {
      CloseUrlbar(view, false);
      return;
    }
  }
  if (mods && prefs->GetBoolean("open.urlbar.enable_overrides")) {
    if (picked->kind == Kind::kSwitchTab) {
      picked->kind = Kind::kHistory;
    } else if (IsAction(picked->kind)) {
      auto destination = std::ranges::find_if(
          model_->results,
          [](const Row& r) { return r->url && r->kind != Kind::kSwitchTab; });
      if (destination == model_->results.end())
        return;
      picked = (*destination).Clone();
    }
  }
  if (model_->mode == Mode::kNone || field()->GetText().size() > 1) {
    ScopedDictPrefUpdate learned(prefs, "open.action_scores");
    for (const auto& row : model_->results) {
      if (!IsAction(row->kind))
        continue;
      int value = std::clamp(learned->FindInt(row->id).value_or(0) +
                                 (row->id == picked->id ? 1 : -1),
                             -5, 5);
      if (value)
        learned->Set(row->id, value);
      else
        learned->Remove(row->id);
    }
  }
  // Transfer ownership just like the shortcut, without first focusing
  // the page underneath the command list.
  if (picked->kind == Kind::kAction && picked->id == "new-split-view") {
    RunAction(browser, picked->id);
    return;
  }
  auto split = std::move(split_);
  CloseUrlbar(view, false);
  if (FloatingUrlbar(view) || (split && !split->Current(browser)))
    return;
  // Closing destroyed the surface. Only browser-owned state and the copied
  // result are live from here on.
  auto& spaces = WindowSpaces::From(browser);
  if (picked->kind == Kind::kAction)
    RunAction(browser, picked->id);
  else if (picked->kind == Kind::kSpace) {
    if (auto* space = spaces.Find(picked->id))
      ActivateSpace(browser, *space);
  } else if (picked->kind == Kind::kExtension) {
    auto* container = ExtensionsContainer::From(*browser);
    auto* action = container ? container->GetActionForId(picked->id) : nullptr;
    if (action &&
        action->IsEnabled(browser->GetTabStripModel()->GetActiveWebContents()))
      action->ExecuteUserAction(
          ToolbarActionViewModel::InvocationSource::kCommand);
  } else if (picked->kind == Kind::kFolder) {
    RevealFolder(browser, *picked);
  } else if (picked->kind == Kind::kSwitchTab) {
    auto* tab = OpenTabData::Find(*picked->tab_id);
    if (tab && CanSwitch(browser, tab) && tab->GetURL().spec() == picked->url) {
      if (split && !CanFill(browser->GetTabStripModel()->GetActiveTab(), tab))
        return;
      // Do not trade the source pane away when adopting a peer's last tab.
      ActivateInWindow(browser, tab, /*exchange_active=*/!split);
      if (split && browser->GetTabStripModel()->GetActiveTab() == tab)
        split->Fill(browser, tab);
    }
  } else {
    GURL url(*picked->url);
    auto* active = browser->GetTabStripModel()->GetActiveTab();
    if (!active)
      return;
    bool other_host = active->IsPinned() &&
                      active->GetURL().host() != url.host() &&
                      prefs->GetBoolean("open.urlbar.open_pinned_in_new_tab");
    const bool empty = active->GetURL() == chrome::kChromeUINewTabURL ||
                       active->GetURL() == chrome::kChromeUINewTabPageURL;
    const bool create_tab = split || (newtab && !empty) || other_host;
    if (!CanOpen(browser, create_tab))
      return;
    NavigateParams params(browser, url, ui::PAGE_TRANSITION_TYPED);
    params.disposition =
        create_tab ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
                   : ui::mojom::WindowOpenDisposition::kCurrentTab;
    if (!split) {
      Navigate(&params);
      return;
    }
    params.open_skip_space_routing = true;
    params.open_container = OpenTabData::From(active).container();
    auto insertion = spaces.SetInsertionSpace(split->space);
    Navigate(&params);
    auto* contents = params.navigated_or_inserted_contents.get();
    auto* tab = browser->GetTabStripModel()->GetActiveTab();
    if (!tab || tab->GetContents() != contents || tab == active)
      return;
    auto panes = split->Resolve(browser);
    if (panes.empty())
      return;
    if (panes.front()->IsPinned()) {
      const auto folder = OpenTabData::From(panes.front()).folder();
      if (folder)
        MoveTabToFolder(tab, spaces.FindFolder(*folder));
      else
        SetTabKind(tab, TabKind::kPinned);
    }
    split->Fill(browser, tab);
  }
}

base::DictValue Urlbar::State() const {
  base::ListValue results;
  for (const auto& row : model_->results) {
    results.Append(
        base::DictValue()
            .Set("title", row->title)
            .Set("type", Type(row->kind))
            .Set("selected", row->selected)
            .Set("url", row->url ? base::Value(*row->url) : base::Value())
            .Set("tab", row->tab_id ? base::Value(*row->tab_id) : base::Value())
            .Set("folder", row->kind == Kind::kFolder ? base::Value(row->id)
                                                      : base::Value())
            .Set("path", row->kind == Kind::kFolder ? base::Value(*row->badge)
                                                    : base::Value())
            .Set("action", row->kind == Kind::kAction ? base::Value(row->id)
                                                      : base::Value())
            .Set("space", row->kind == Kind::kSpace ? base::Value(row->id)
                                                    : base::Value()));
  }
  return base::DictValue()
      .Set("open", true)
      .Set("session", static_cast<int>(session_))
      .Set("split_index", split_ ? base::Value(static_cast<int>(split_->index))
                                 : base::Value())
      .Set("newtab", newtab())
      .Set("floating", !model_->anchor)
      .Set("query", model_->value)
      .Set("complete", model_->mode != Mode::kNone || autocomplete_->done())
      .Set("selection_start", static_cast<int>(model_->start))
      .Set("selection_end", static_cast<int>(model_->end))
      .Set("search_mode",
           model_->mode == Mode::kNone
               ? base::Value()
               : base::Value(model_->mode == Mode::kCommands ? "commands"
                                                             : "spaces"))
      .Set("results", std::move(results));
}
BEGIN_METADATA(Urlbar)
END_METADATA
}  // namespace open_desktop
