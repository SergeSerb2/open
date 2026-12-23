#include "open/urlbar.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/i18n/case_conversion.h"
#include "base/json/json_reader.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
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
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/common/webui_url_constants.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_controller_config.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_provider_client.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/url_formatter.h"
#include "open/basics.h"
#include "open/boosts.h"
#include "open/overlays.h"
#include "open/panels.h"
#include "open/shortcuts.h"
#include "open/site_control.h"
#include "open/tab_actions.h"
#include "open/translate/bar_entry.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/compositor/layer.h"
#include "ui/events/event_constants.h"
#include "url/url_util.h"

namespace open_desktop {
namespace {
using Kind = mojom::ResultKind;
using Mode = mojom::SearchMode;
using Scheme = ThemeService::BrowserColorScheme;
using Window = BrowserWindowInterface;
using Row = UrlbarRow;
using Event = blink::WebInputEvent;
using Words = std::vector<std::u16string>;

// Enter with this key opens a page in the background and keeps the bar open.
#if BUILDFLAG(IS_MAC)
constexpr int kBackgroundKey = Event::kMetaKey;
#else
constexpr int kBackgroundKey = Event::kControlKey;
#endif
constexpr char kExplained[] = "open.urlbar.explained_results";
constexpr base::TimeDelta kExit = base::Milliseconds(80);
constexpr size_t kMaxRows = 8;
// Late results only fill the rows below these.
constexpr size_t kMaxFirstRows = 6;

// The catalog starts from spec/ub-actions.md B2. Available() leaves out every
// action that would do nothing now.
struct Action {
  std::string_view id;
  std::string_view title;
  int command = 0;
  // Other ways to ask for the action, separated by "|".
  std::string_view phrases = {};
};
constexpr Action kActions[] = {
    {"compact-mode-toggle", "Toggle Compact Mode", 0,
     "hide sidebar|show sidebar|focus mode"},
    {"theme-picker", "Open Theme Picker", IDC_SHOW_CUSTOMIZE_CHROME_SIDE_PANEL,
     "change theme|customize colors"},
    {"library", "Open Library", 0, "downloads|history|archive|media"},
    {"new-split-view", "New Split View", IDC_NEW_SPLIT_TAB,
     "split tab|side by side"},
    {"expand-view", "Expand current view", 0, "close split|unsplit"},
    {"split-view-swap-next", "Swap With Next Pane", 0,
     "swap pane|move pane right|move pane down|reorder split"},
    {"split-view-swap-previous", "Swap With Previous Pane", 0,
     "swap pane|move pane left|move pane up|reorder split"},
    {"new-space", "New Space", 0, "create space|add space"},
    {"change-space-color", "Change Space Color", 0,
     "space color|space theme|gradient|change color"},
    {"new-folder", "New Folder", 0, "create folder|group tabs"},
    {"collapse-folders", "Collapse All Folders"},
    {"expand-folders", "Expand All Folders"},
    {"copy-url", "Copy Current URL", 0, "copy link|copy address|share link"},
    {"key_preferences", "Settings", IDC_OPTIONS, "preferences|options"},
    {"key_privatebrowsing", "Open Private Window", IDC_NEW_INCOGNITO_WINDOW,
     "incognito|new private window"},
    {"key_newNavigator", "Open New Window", IDC_NEW_WINDOW},
    {"blank-window", "New Blank Window"},
    {"little-window", "New Little Open Window", 0, "small window|quick window"},
    {"pin-tab", "Pin Tab"},
    {"unpin-tab", "Unpin Tab"},
    {"space-routing", "Open Space Routing", 0, "link routing|open links in"},
    {"new-boost", "New Boost", 0, "customize site|change site style|edit css"},
    {"space-forward", "Next Space"},
    {"space-backward", "Previous Space"},
    {"close-tab", "Close Tab", IDC_CLOSE_TAB},
    {"key_restoreLastClosedTabOrWindowOrSession", "Reopen Closed Tab",
     IDC_RESTORE_TAB, "undo close|restore tab"},
    {"duplicate-tab", "Duplicate Current Tab", IDC_DUPLICATE_TAB,
     "copy tab|clone tab"},
    {"rename-tab", "Rename Tab", 0, "change label|edit tab title"},
    {"pinned-tab-reset-shortcut", "Reset Pinned Tab"},
    {"key_reload", "Reload Tab", IDC_RELOAD, "refresh page"},
    {"reload-no-cache", "Reload Tab Without Cache", IDC_RELOAD_BYPASSING_CACHE,
     "hard refresh|force reload"},
    {"next-tab", "Next Tab", IDC_SELECT_NEXT_TAB},
    {"previous-tab", "Previous Tab", IDC_SELECT_PREVIOUS_TAB},
    {"reset-zoom", "Reset Zoom Level", IDC_ZOOM_NORMAL},
    {"screenshot", "Capture Screenshot", IDC_SHARING_HUB_SCREENSHOT,
     "take screenshot|screen capture"},
    {"tabs-right", "Move Sidebar to the Other Side", 0,
     "sidebar on right|sidebar on left|tabs on right|tabs on left"},
    {"add-essential", "Add to Essentials", 0, "favorite tab"},
    {"remove-essential", "Remove from Essentials"},
    {"key_find", "Find in Page", IDC_FIND, "search page|search in page"},
    {"key_openAddons", "Manage Extensions", IDC_MANAGE_EXTENSIONS,
     "addons|plugins"},
    {"appearance-system", "Switch to Automatic Appearance", 0, "system theme"},
    {"appearance-light", "Switch to Light Mode", 0, "light theme"},
    {"appearance-dark", "Switch to Dark Mode", 0, "dark theme"},
    {"printKb", "Print", IDC_PRINT, "save as pdf"},
    {"bookmark-page", "Bookmark This Page", IDC_BOOKMARK_THIS_TAB,
     "add bookmark|save page"},
    {"mute-site", "Mute or Unmute Site", IDC_WINDOW_MUTE_SITE, "sound|silence"},
    {"passwords", "Manage Passwords", IDC_SHOW_PASSWORD_MANAGER,
     "logins|passkeys"},
    {"clear-data", "Clear Browsing Data", IDC_CLEAR_BROWSING_DATA,
     "delete history|delete cookies|clear cache"},
    {"dev-tools", "Open Developer Tools", IDC_DEV_TOOLS, "inspect|console"},
    {"view-source", "View Page Source", IDC_VIEW_SOURCE, "html source"},
    {"translate-page", "Translate page", 0, "translate|language"},
};

Scheme Appearance(std::string_view id) {
  return id == "appearance-system"  ? Scheme::kSystem
         : id == "appearance-light" ? Scheme::kLight
                                    : Scheme::kDark;
}

bool Available(Window* window, const Action& action) {
  auto* tab = window->GetTabStripModel()->GetActiveTab();
  if (!tab)
    return false;
  auto& spaces = WindowSpaces::From(window);
  const auto& data = OpenTabData::From(tab);
  const bool locked = spaces.Locked(spaces.active());
  if (action.command == IDC_NEW_SPLIT_TAB && !CanStartNativeSplit(window))
    return false;
  // Accel+W on a Space blank closes the window. Never advertise that as
  // Close Tab.
  if (data.lock_tab() && action.command == IDC_CLOSE_TAB)
    return false;
  if (action.command)
    return chrome::SupportsCommand(window, action.command) &&
           chrome::IsCommandEnabled(window, action.command);
  auto id = action.id;
  auto* profile = window->GetProfile();
  const bool essential_editable =
      !profile->IsOffTheRecord() && !data.parent() && !data.lock_tab() && !locked;
  bool editable = essential_editable && !tab->IsSplit();
  if (id == "copy-url")
    return !LacksPageFor(window, IDC_COPY_URL);
  if (id == "expand-view")
    return tab->IsSplit();
  if (id == "split-view-swap-next" || id == "split-view-swap-previous")
    return !spaces.little() && !data.parent() && tab->IsSplit();
  if (id == "library" || id == "space-routing")
    return profile->GetPrefs()->GetBoolean("open.library.enabled") &&
           !spaces.little();
  if (id == "new-boost")
    return !spaces.little() && boosts::IsEnabled(profile) &&
           tab->GetContents()->GetLastCommittedURL().SchemeIsHTTPOrHTTPS();
  if (id == "translate-page")
    return translate::CanShowBar(tab->GetContents());
  if (id == "pin-tab")
    return editable && data.kind() == TabKind::kNormal;
  if (id == "unpin-tab")
    return editable && data.kind() == TabKind::kPinned;
  if (id == "rename-tab") {
    return !spaces.little() && !data.lock_tab() && !data.parent() && !locked &&
           data.kind() != TabKind::kEssential &&
           profile->GetPrefs()->GetBoolean("open.tabs.rename_tabs");
  }
  if (id == "add-essential")
    return essential_editable && data.kind() != TabKind::kEssential;
  if (id == "remove-essential")
    return essential_editable && data.kind() == TabKind::kEssential;
  if (id == "pinned-tab-reset-shortcut")
    return tab->IsPinned() && data.Changed(tab);
  if (id == "space-forward" || id == "space-backward")
    return spaces.all().size() > 1;
  if (id == "new-space")
    return !profile->IsOffTheRecord();
  if (id == "change-space-color")
    return !locked && !spaces.little() && !profile->IsOffTheRecord() &&
           SidebarRefusal(window).empty();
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

Words SplitWords(std::u16string_view text) {
  return base::SplitString(base::i18n::ToLower(text), base::kWhitespaceUTF16,
                           base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
}

// Every query word starts a word of the text.
bool StartsWords(const Words& query, std::u16string_view text) {
  const auto lower = base::i18n::ToLower(text);
  const auto words =
      base::SplitStringPiece(lower, u" -_/.,:?&=#|()", base::KEEP_WHITESPACE,
                             base::SPLIT_WANT_NONEMPTY);
  return !query.empty() && std::ranges::all_of(query, [&](const auto& word) {
    return std::ranges::any_of(
        words, [&](std::u16string_view w) { return w.starts_with(word); });
  });
}

Row NewRow(Kind kind, std::string id, std::string title) {
  Row row{.shown = mojom::UrlbarResult::New()};
  row->kind = kind;
  row->id = std::move(id);
  row->title = std::move(title);
  return row;
}

std::string Favicon(const GURL& url) {
  return "chrome://favicon2/?size=16&forceEmptyDefaultFavicon=1&pageUrl=" +
         base::EscapeQueryParamValue(url.spec(), false);
}

std::string DisplayUrl(const GURL& url) {
  return base::UTF16ToUTF8(url_formatter::FormatUrl(
      url,
      url_formatter::kFormatUrlOmitDefaults |
          url_formatter::kFormatUrlOmitHTTPS |
          url_formatter::kFormatUrlOmitTrivialSubdomains,
      base::UnescapeRule::SPACES, nullptr, nullptr, nullptr));
}

std::string_view SiteHost(const GURL& url) {
  auto host = url.host();
  if (host.starts_with("www."))
    host.remove_prefix(4);
  return host;
}

bool OnHost(const GURL& url, std::string_view host) {
  auto actual = url.host();
  if (!actual.ends_with(host))
    return false;
  actual.remove_suffix(host.size());
  return actual.empty() || actual.ends_with('.');
}

// Two addresses with the same key show the same page.
std::string PageKey(const GURL& url) {
  if (!url.SchemeIsHTTPOrHTTPS())
    return url.spec();
  std::string key(SiteHost(url));
  if (url.has_port())
    base::StrAppend(&key, {":", url.port()});
  auto path = url.path();
  if (path.ends_with('/'))
    path.remove_suffix(1);
  base::StrAppend(&key, {path});
  if (url.has_query())
    base::StrAppend(&key, {"?", url.query()});
  if (url.has_ref())
    base::StrAppend(&key, {"#", url.ref()});
  return key;
}

// These apps give one document many addresses, so the title decides.
constexpr std::string_view kTitleHosts[] = {
    "figma.com",    "maps.google.com",         "notion.so",  "app.notion.com",
    "zoom.us",      "opentable.com",           "zillow.com", "github.com",
    "app.mode.com", "console.cloud.google.com"};

// Keeps the first row for each page.
void RemoveRepeats(std::vector<Row>& rows) {
  std::set<std::string> ids, pages;
  std::erase_if(rows, [&](const Row& row) {
    if (!ids.insert(row->id).second)
      return true;
    if (!row->url || row->kind == Kind::kSearch)
      return false;
    const GURL url(*row->url);
    if (!pages.insert(PageKey(url)).second)
      return true;
    return std::ranges::contains(kTitleHosts, SiteHost(url)) &&
           !pages.insert(base::StrCat({SiteHost(url), " ", row->title})).second;
  });
}

std::string SpaceColor(const Space& space) {
  const auto theme =
      base::JSONReader::ReadDict(space.theme_json, base::JSON_PARSE_RFC);
  const auto* colors = theme ? theme->FindList("gradientColors") : nullptr;
  if (!colors)
    return {};
  for (const auto& color : *colors) {
    const auto* dict = color.GetIfDict();
    const auto* c = dict ? dict->FindList("c") : nullptr;
    if (!c || c->size() != 3 || !dict->FindBool("isPrimary").value_or(false) ||
        !std::ranges::all_of(
            *c, [](const auto& v) { return v.is_int() || v.is_double(); }))
      continue;
    auto channel = [&](size_t i) {
      return std::clamp(static_cast<int>((*c)[i].GetDouble()), 0, 255);
    };
    return base::StringPrintf("#%02x%02x%02x", channel(0), channel(1),
                              channel(2));
  }
  return {};
}

// Popular sites whose search works without a visit first. The user's own
// search engines and extension keywords come from TemplateURLService.
struct KnownSite {
  std::u16string_view name;
  std::string_view host;
  std::u16string_view alias;
  std::string_view search;
};
constexpr KnownSite kSites[] = {
    {u"YouTube", "youtube.com", u"yt",
     "https://www.youtube.com/results?search_query=%s"},
    {u"GitHub", "github.com", u"gh", "https://github.com/search?q=%s"},
    {u"Wikipedia", "wikipedia.org", u"wiki",
     "https://en.wikipedia.org/w/index.php?search=%s"},
    {u"Reddit", "reddit.com", u"", "https://www.reddit.com/search/?q=%s"},
    {u"Amazon", "amazon.com", u"amz", "https://www.amazon.com/s?k=%s"},
    {u"X", "x.com", u"twitter", "https://x.com/search?q=%s"},
    {u"Stack Overflow", "stackoverflow.com", u"",
     "https://stackoverflow.com/search?q=%s"},
    {u"MDN", "developer.mozilla.org", u"mdn",
     "https://developer.mozilla.org/en-US/search?q=%s"},
    {u"npm", "npmjs.com", u"npm", "https://www.npmjs.com/search?q=%s"},
    {u"Google Maps", "maps.google.com", u"maps",
     "https://www.google.com/maps/search/%s"},
    {u"Google Drive", "drive.google.com", u"drive",
     "https://drive.google.com/drive/search?q=%s"},
    {u"Gmail", "mail.google.com", u"gmail",
     "https://mail.google.com/mail/u/0/#search/%s"},
    {u"Hacker News", "news.ycombinator.com", u"hn",
     "https://hn.algolia.com/?q=%s"},
    {u"LinkedIn", "linkedin.com", u"",
     "https://www.linkedin.com/search/results/all/?keywords=%s"},
    {u"Spotify", "open.spotify.com", u"spotify",
     "https://open.spotify.com/search/%s"},
    {u"Twitch", "twitch.tv", u"twitch", "https://www.twitch.tv/search?term=%s"},
    {u"IMDb", "imdb.com", u"imdb", "https://www.imdb.com/find/?q=%s"},
    {u"eBay", "ebay.com", u"ebay", "https://www.ebay.com/sch/i.html?_nkw=%s"},
    {u"Etsy", "etsy.com", u"etsy", "https://www.etsy.com/search?q=%s"},
    {u"Pinterest", "pinterest.com", u"",
     "https://www.pinterest.com/search/pins/?q=%s"},
};

struct SearchWord {
  Mode mode;
  std::u16string_view word;
  std::string_view title;
};
constexpr SearchWord kSearchWords[] = {
    {Mode::kTabs, u"@tabs", "Search Open Tabs"},
    {Mode::kHistory, u"@history", "Search History"},
    {Mode::kBookmarks, u"@bookmarks", "Search Bookmarks"},
};

// Chromium's engine that limits a query to history or to bookmarks.
const TemplateURL* SourceEngine(Profile* profile, Mode mode) {
  using Id = template_url_starter_pack_data::StarterPackId;
  return TemplateURLServiceFactory::GetForProfile(profile)
      ->FindStarterPackTemplateURL(mode == Mode::kHistory ? Id::kHistory
                                                          : Id::kBookmarks);
}

bool SuggestsTabs(Window* window) {
  auto* profile = window->GetProfile();
  return !profile->IsOffTheRecord() &&
         profile->GetPrefs()->GetBoolean("open.urlbar.suggest_openpage");
}

bool CanSearch(Window* window, Mode mode) {
  if (mode == Mode::kTabs)
    return SuggestsTabs(window);
  auto* profile = window->GetProfile();
  return (mode == Mode::kBookmarks || !profile->IsOffTheRecord()) &&
         SourceEngine(profile, mode);
}

std::vector<Row> SpaceRows(Window* window, const Words& query) {
  std::vector<Row> rows;
  if (window->GetProfile()->IsOffTheRecord())
    return rows;
  auto& spaces = WindowSpaces::From(window);
  for (const auto& space : spaces.all()) {
    if (space.id == spaces.active() ||
        (!query.empty() && !StartsWords(query, base::UTF8ToUTF16(space.name))))
      continue;
    auto row = NewRow(Kind::kSpace, space.id, space.name);
    row->detail = "Space";
    row->hint = "Switch to Space";
    row->accent = SpaceColor(space);
    rows.push_back(std::move(row));
  }
  return rows;
}

ToolbarActionViewModel* EnabledExtension(Window* window,
                                         const std::string& id) {
  auto* container = ExtensionsContainer::From(*window);
  auto* tab = window->GetTabStripModel()->GetActiveTab();
  if (!container || !tab || OpenTabData::From(tab).lock_tab())
    return nullptr;
  auto* action = container->GetActionForId(id);
  return action && action->IsEnabled(tab->GetContents()) ? action : nullptr;
}

bool CanPinToFolder(Window* window) {
  auto* tab = window->GetTabStripModel()->GetActiveTab();
  if (!tab)
    return false;
  auto* profile = window->GetProfile();
  auto& spaces = WindowSpaces::From(window);
  const auto& data = OpenTabData::From(tab);
  return !profile->IsOffTheRecord() && !spaces.little() && !tab->IsSplit() &&
         !data.parent() && !data.lock_tab() && !spaces.Locked(spaces.active()) &&
         data.kind() != TabKind::kEssential && SidebarRefusal(window).empty();
}

std::string PinToFolderLabel(const WindowSpaces& spaces, const Folder& folder) {
  std::vector<std::string> path;
  for (const Folder* cur = &folder; cur;
       cur = cur->parent ? spaces.FindFolder(*cur->parent) : nullptr) {
    path.push_back(cur->name);
  }
  std::ranges::reverse(path);
  return base::JoinString(path, " / ");
}

bool PinToFolderAvailable(Window* window, std::string_view id) {
  if (!CanPinToFolder(window))
    return false;
  if (id == "pin-to-folder:new")
    return true;
  if (!id.starts_with("pin-to-folder:"))
    return false;
  auto& spaces = WindowSpaces::From(window);
  const auto* folder = spaces.FindFolder(std::string(id.substr(14)));
  auto* tab = window->GetTabStripModel()->GetActiveTab();
  return folder && !folder->is_live_folder && folder->space == spaces.active() &&
         OpenTabData::From(tab).folder() != folder->id;
}

// Commands mode finds letters anywhere. Mixed results need whole word starts,
// because two letters occur in most titles.
std::vector<Row> ActionRows(Window* window,
                            const std::u16string& text,
                            bool commands) {
  const auto query = base::i18n::ToLower(text);
  const auto words = SplitWords(text);
  auto* profile = window->GetProfile();
  if (!commands &&
      (!profile->GetPrefs()->GetBoolean("open.urlbar.quick_actions") ||
       query.size() < 2 || query.size() >= 2048 || query.contains(u"://")))
    return {};
  auto rate = [&](std::string_view title, std::string_view phrases) {
    const auto label = base::UTF8ToUTF16(title);
    int score = commands || StartsWords(words, label)
                    ? Score(query, base::i18n::ToLower(label))
                    : 0;
    for (auto phrase : base::SplitStringPiece(
             phrases, "|", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
      const auto other = base::UTF8ToUTF16(phrase);
      if (StartsWords(words, other))
        score = std::max(score, Score(query, other) / 2);
    }
    return score;
  };
  const auto& learned = profile->GetPrefs()->GetDict("open.action_scores");
  struct Candidate {
    int score;
    int priority;
    Row row;
  };
  std::vector<Candidate> choices;
  auto add = [&](int score, Row row) {
    if (score > (commands ? 30 : 0)) {
      const int priority = learned.FindInt(row->id).value_or(0);
      choices.push_back({score, priority, std::move(row)});
    }
  };
  const auto bindings = EffectiveShortcuts(profile);
  for (const auto& action : kActions) {
    const int score = rate(action.title, action.phrases);
    if (!score || !Available(window, action))
      continue;
    auto row = NewRow(Kind::kAction, std::string(action.id),
                      std::string(action.title));
    ui::Accelerator key;
    auto id = action.id;
    if (id == "pin-tab" || id == "unpin-tab")
      id = "toggle-pin-tab";
    else if (id == "library")
      id = "library-toggle";
    else if (id == "blank-window")
      id = "new-unsynced-window";
    else if (id == "little-window")
      id = "new-little-window";
    if (auto binding = std::ranges::find(bindings, id, &Binding::action);
        binding != bindings.end())
      key = binding->Key();
    else if (action.command)
      GetAcceleratorForCommandId(action.command, &key);
    if (key.key_code() != ui::VKEY_UNKNOWN)
      row->shortcut = base::UTF16ToUTF8(key.GetShortcutText());
    add(score, std::move(row));
  }
  if (CanPinToFolder(window)) {
    auto& spaces = WindowSpaces::From(window);
    auto* active_tab = window->GetTabStripModel()->GetActiveTab();
    const auto current_folder = OpenTabData::From(active_tab).folder();
    for (const auto& folder : spaces.folders()) {
      if (folder.space != spaces.active() || folder.is_live_folder ||
          (current_folder && *current_folder == folder.id)) {
        continue;
      }
      const std::string title =
          "Pin to Folder: " + PinToFolderLabel(spaces, folder);
      const int score = rate(title, "pin to folder|move to folder");
      if (!score)
        continue;
      add(score, NewRow(Kind::kAction, "pin-to-folder:" + folder.id, title));
    }
    const std::string create_title = "Pin to Folder: New Folder\xE2\x80\xA6";
    if (const int score =
            rate(create_title, "pin to folder|move to folder|new folder")) {
      add(score, NewRow(Kind::kAction, "pin-to-folder:new", create_title));
    }
  }
  for (const auto& id : ToolbarActionsModel::Get(profile)->action_ids()) {
    if (auto* extension = EnabledExtension(window, id)) {
      auto row = NewRow(Kind::kExtension, id,
                        base::UTF16ToUTF8(extension->GetActionName()));
      row->detail = "Extension";
      add(rate(row->title, {}), std::move(row));
    }
  }
  if (commands) {
    for (auto& space : SpaceRows(window, {}))
      add(rate(space->title, {}), std::move(space));
  }
  std::ranges::stable_sort(choices, std::greater<>(), &Candidate::score);
  const bool pin_folder_list =
      !choices.empty() &&
      std::ranges::all_of(choices, [](const Candidate& c) {
        return c.row->id.starts_with("pin-to-folder:");
      });
  const size_t cap = pin_folder_list ? kMaxRows : 3;
  if (!commands && choices.size() > cap)
    choices.resize(cap);
  std::ranges::stable_sort(choices, std::greater<>(), &Candidate::priority);
  std::vector<Row> rows;
  for (auto& c : choices)
    rows.push_back(std::move(c.row));
  return rows;
}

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
      FolderPath(spaces, *folder) != row.detail)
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

// One row per tab, most recently used first. The panes of a split view share a
// row that names them all.
std::vector<Row> TabRows(
    Window* window,
    base::FunctionRef<bool(tabs::TabInterface*, std::u16string_view)> matches) {
  auto tabs = SidebarTabs(window);
  std::ranges::stable_sort(tabs, std::greater<>(), [](auto* tab) {
    return OpenTabData::From(tab).last_selected();
  });
  std::vector<Row> rows;
  std::set<split_tabs::SplitTabId> splits;
  for (auto* tab : tabs) {
    const auto title = OpenTabData::From(tab).Title(tab);
    if (!CanSwitch(window, tab) || !matches(tab, title))
      continue;
    const auto& url = tab->GetURL();
    const auto id = OpenTabData::Id(tab);
    if (!tab->IsSplit()) {
      auto row = NewRow(Kind::kSwitchTab, "tab:" + id + ":" + url.spec(),
                        base::UTF16ToUTF8(title));
      row->detail = DisplayUrl(url);
      row->hint = "Switch to Tab";
      row->tab_id = id;
      row->url = url.spec();
      if (url.SchemeIsHTTPOrHTTPS())
        row->favicons.push_back(Favicon(url));
      rows.push_back(std::move(row));
      continue;
    }
    const auto panes = SplitPanes(tab);
    if (!splits.insert(*tab->GetSplit()).second ||
        std::ranges::any_of(
            panes, [&](auto* pane) { return IsActiveInWindow(window, pane); }))
      continue;
    std::vector<std::u16string> titles;
    std::vector<std::string> favicons;
    for (auto* pane : panes) {
      titles.push_back(OpenTabData::From(pane).Title(pane));
      favicons.push_back(Favicon(pane->GetURL()));
    }
    auto row = NewRow(Kind::kSwitchSplit, "split:" + id + ":" + url.spec(),
                      base::UTF16ToUTF8(base::JoinString(titles, u", ")));
    row->detail = "Split View";
    row->hint = "Switch to Split View";
    row->tab_id = id;
    row->url = url.spec();
    row->favicons = std::move(favicons);
    rows.push_back(std::move(row));
  }
  return rows;
}

// A custom label replaces the document title. Every word must occur in that
// one label, or start a word of the address.
std::vector<Row> MatchingTabs(Window* window, const std::u16string& text) {
  const auto words = SplitWords(text);
  return TabRows(window, [&](tabs::TabInterface* tab,
                             std::u16string_view title) {
    const auto label = base::i18n::ToLower(title);
    return std::ranges::all_of(
               words, [&](const auto& w) { return label.contains(w); }) ||
           (text.size() > 1 &&
            StartsWords(words, base::UTF8ToUTF16(DisplayUrl(tab->GetURL()))));
  });
}

// Adds tabs, Spaces and folders to the suggestions for a query. The first
// suggestion keeps its place.
void AddSidebarRows(Window* window,
                    const std::u16string& text,
                    std::vector<Row>& rows) {
  const auto words = SplitWords(text);
  if (words.empty())
    return;
  size_t next = std::min<size_t>(1, rows.size());
  if (SuggestsTabs(window)) {
    // An open tab replaces the same address as the first suggestion.
    if (!rows.empty() && rows.front()->url &&
        rows.front()->kind != Kind::kSearch &&
        rows.front()->kind != Kind::kPage) {
      const auto key = PageKey(GURL(*rows.front()->url));
      auto open =
          TabRows(window, [&](tabs::TabInterface* tab, std::u16string_view) {
            return !tab->IsSplit() && PageKey(tab->GetURL()) == key;
          });
      if (!open.empty())
        rows.front() = std::move(open.front());
    }
    auto tabs = MatchingTabs(window, text);
    for (size_t i = 0; i < std::min<size_t>(3, tabs.size()); ++i)
      rows.insert(rows.begin() + next++, std::move(tabs[i]));
  }
  auto found = SpaceRows(window, words);
  for (size_t i = 0; i < std::min<size_t>(2, found.size()); ++i)
    rows.insert(rows.begin() + next++, std::move(found[i]));
  if (!SuggestsTabs(window))
    return;

  auto& spaces = WindowSpaces::From(window);
  struct Match {
    double score;
    raw_ptr<const Folder> folder;
  };
  size_t length = 0;
  for (const auto& word : words)
    length += word.size();
  std::vector<Match> folders;
  for (const auto& folder : spaces.folders()) {
    if (spaces.Locked(folder.space) || !spaces.Find(folder.space))
      continue;
    const auto label = base::i18n::ToLower(base::UTF8ToUTF16(folder.name));
    if (std::ranges::all_of(words,
                            [&](const auto& w) { return label.contains(w); }))
      folders.push_back({static_cast<double>(length) / label.size(), &folder});
  }
  std::ranges::stable_sort(folders, std::greater<>(), &Match::score);
  next = 0;
  for (const auto& match : folders) {
    // Full matches follow the first suggestion. Weaker matches occupy
    // progressively later slots. Resolve ties in sidebar order.
    size_t slot =
        1 + std::lround((1 - std::min(1.0, match.score)) * (kMaxRows - 2));
    next = std::min(rows.size(), std::max(next, slot));
    if (next >= kMaxFirstRows)
      break;
    auto row = NewRow(Kind::kFolder, match.folder->id, match.folder->name);
    row->detail = FolderPath(spaces, *match.folder);
    row->hint = "Show in Sidebar";
    rows.insert(rows.begin() + next++, std::move(row));
  }
}

// Whether the row still leads where it says. A tab can navigate, a Space can
// lock and a command can turn off while the bar is open.
bool Valid(Window* window, const mojom::UrlbarResult& row) {
  auto& spaces = WindowSpaces::From(window);
  switch (row.kind) {
    case Kind::kSwitchTab:
    case Kind::kSwitchSplit: {
      auto* tab = OpenTabData::Find(window->GetProfile(), *row.tab_id);
      return SuggestsTabs(window) && tab &&
             std::ranges::contains(SidebarTabs(window), tab) &&
             CanSwitch(window, tab) && tab->GetURL().spec() == *row.url &&
             tab->IsSplit() == (row.kind == Kind::kSwitchSplit);
    }
    case Kind::kSpace:
      return spaces.Find(row.id) && row.id != spaces.active();
    case Kind::kFolder:
      return SuggestsTabs(window) && CurrentFolder(spaces, row);
    case Kind::kAction: {
      if (row.id.starts_with("pin-to-folder:"))
        return PinToFolderAvailable(window, row.id);
      auto action = std::ranges::find(kActions, row.id, &Action::id);
      return action != std::end(kActions) && Available(window, *action);
    }
    case Kind::kExtension:
      return EnabledExtension(window, row.id) != nullptr;
    default:
      return true;
  }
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
    case Kind::kSearch:
      return "search";
    case Kind::kSwitchTab:
      return "tab";
    case Kind::kSwitchSplit:
      return "split";
    case Kind::kFolder:
      return "folder";
    case Kind::kPage:
      return "page";
    case Kind::kSearchWord:
      return "search_word";
    default:
      return "url";
  }
}

const char* Name(Mode mode) {
  switch (mode) {
    case Mode::kCommands:
      return "commands";
    case Mode::kSite:
      return "site";
    case Mode::kTabs:
      return "tabs";
    case Mode::kHistory:
      return "history";
    case Mode::kBookmarks:
      return "bookmarks";
    case Mode::kNone:
      return "";
  }
}
}  // namespace

bool Urlbar::Implements(std::string_view id) {
  auto it = std::ranges::find(kActions, id, &Action::id);
  return id == "copy-url-markdown" || id.starts_with("pin-to-folder:") ||
         it != std::end(kActions);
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
    if (LacksPageFor(window, IDC_COPY_URL))
      return false;
    CopyUrl(window, id == "copy-url-markdown");
    ShowToast(owner, "copy-url", "Copied current URL!");
    return true;
  }
  if (id.starts_with("pin-to-folder:")) {
    if (!PinToFolderAvailable(window, id))
      return false;
    if (id == "pin-to-folder:new")
      return BeginTabEdit(owner, tab, /*new_folder=*/true);
    const auto* folder =
        WindowSpaces::From(window).FindFolder(std::string(id.substr(14)));
    return folder && MoveTabToFolder(tab, folder);
  }
  auto it = std::ranges::find(kActions, id, &Action::id);
  if (it == std::end(kActions) || !Available(window, *it))
    return false;
  if (it->command)
    return chrome::ExecuteCommand(window, it->command);
  auto& spaces = WindowSpaces::From(window);
  if (id == "new-folder")
    return CreateFolder(window, {}, "New Folder", nullptr).has_value();
  if (id == "new-space") {
    auto* sidebar = VisibleSidebar(owner);
    auto* ui =
        sidebar ? SidebarUI::ForContents(sidebar->web_contents()) : nullptr;
    if (!ui || !SidebarRefusal(window).empty())
      return false;
    ui->NewSpace();
  } else if (id == "change-space-color") {
    return OpenSpaceColorPicker(owner);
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
  else if (id == "split-view-swap-next" || id == "split-view-swap-previous")
    return SwapAdjacentPane(tab, id == "split-view-swap-next");
  else if (id == "blank-window")
    return OpenUnsyncedWindow(window->GetProfile()) != nullptr;
  else if (id == "space-routing")
    return GetPanels(window)->ToggleLibrary("space-routing");
  else if (id == "new-boost") {
    return site_control::SiteControlController::From(window)->OpenBoostEditor(
        {});
  } else if (id == "translate-page") {
    translate::ShowBarForContents(tab->GetContents(), /*focus=*/true);
  } else if (id == "tabs-right") {
    auto* prefs = window->GetProfile()->GetPrefs();
    prefs->SetBoolean("open.sidebar.on_right",
                      !prefs->GetBoolean("open.sidebar.on_right"));
  } else if (id.starts_with("appearance-"))
    ThemeServiceFactory::GetForProfile(window->GetProfile())
        ->SetBrowserColorScheme(Appearance(id));
  else
    return false;
  return true;
}

Urlbar::Urlbar(BrowserView* owner, bool newtab) : UrlbarBase(owner) {
  model_->newtab = newtab;
  auto* client = owner->GetLocationBarView()->GetOmniboxController()->client();
  autocomplete_ = std::make_unique<AutocompleteController>(
      client->CreateAutocompleteProviderClient(),
      AutocompleteControllerConfig{
          .provider_types = AutocompleteClassifier::DefaultOmniboxProviders()});
  autocomplete_observation_.Observe(autocomplete_.get());
}
Urlbar::~Urlbar() = default;
OmniboxView* Urlbar::field() const {
  return owner()->GetLocationBarView()->GetOmniboxView();
}

void Urlbar::Open(const std::u16string& value) {
  Load(GURL("chrome://open-sidebar/overlays/urlbar/urlbar.html"));
  field()->SetFocus(false);
  // The native editor still owns keyboard, IME and accessibility focus.
  // Only the floating mirror paints its live selection and insertion point.
  owner()->GetLocationBarView()->omnibox_view()->SetCursorEnabled(false);
  SetText(value);
  field()->SelectAll(false);
  untouched_ = true;
  Search(false);
  spaces_changed_ = WindowSpaces::From(window()).Observe(
      base::BindRepeating(&Urlbar::SpacesChanged, base::Unretained(this)));
}

void Urlbar::SetText(const std::u16string& text) {
  field()->SetUserText(text, false);
  typed_ = text;
}

void Urlbar::Edit() {
  const std::u16string text = field()->GetText();
  // Only a single character typed at the end may complete the address. A
  // deletion, a paste and an input method keep exactly what the user entered.
  const auto before = base::UTF8ToUTF16(model_->value);
  const auto caret = field()->GetSelectionBounds();
  const bool one_typed =
      text.size() == before.size() - (model_->end - model_->start) + 1 &&
      caret.is_empty() && caret.end() == text.size() &&
      !owner()->GetLocationBarView()->omnibox_view()->IsIMEComposing();
  typed_ = text;
  untouched_ = false;
  if (model_->mode == Mode::kNone) {
    for (const auto& word : kSearchWords) {
      const auto prefix = base::StrCat({word.word, u" "});
      if (!text.starts_with(prefix) || !CanSearch(window(), word.mode))
        continue;
      EnterMode(word.mode);
      SetText(text.substr(prefix.size()));
      break;
    }
  }
  Search(one_typed);
}

// The caller restarts the search.
void Urlbar::EnterMode(Mode mode) {
  before_mode_.clear();
  model_->mode = mode;
}

void Urlbar::Search(bool complete) {
  complete_ = complete;
  new_query_ = true;
  select_first_ = true;
  selected_.clear();
  auto* profile = window()->GetProfile();
  std::u16string text = typed_;
  bool keyword = false;
  switch (model_->mode) {
    case Mode::kNone:
      break;
    case Mode::kSite:
      // Extensions answer only when the text starts with their keyword.
      if (site_->extension) {
        keyword = true;
        text = base::StrCat({site_->keyword, u" ", text});
      }
      break;
    case Mode::kHistory:
    case Mode::kBookmarks:
      if (!text.empty()) {
        keyword = true;
        text = base::StrCat(
            {SourceEngine(profile, model_->mode)->keyword(), u" ", text});
      }
      break;
    case Mode::kTabs:
    case Mode::kCommands:
      text.clear();
      break;
  }
  // Both calls below publish results through OnResultChanged at once, and
  // those can still belong to the previous query. Build the rows after them.
  base::AutoReset<bool> starting(&starting_, true);
  if (text.empty()) {
    autocomplete_->Stop(AutocompleteStopReason::kClobbered);
  } else {
    auto* client =
        owner()->GetLocationBarView()->GetOmniboxController()->client();
    AutocompleteInput input(text, client->GetPageClassification(false),
                            client->GetSchemeClassifier());
    input.set_prevent_inline_autocomplete(!complete ||
                                          model_->mode != Mode::kNone);
    input.set_current_url(client->GetURL());
    input.set_in_keyword_mode(keyword);
    input.set_allow_exact_keyword_match(keyword);
    autocomplete_->Start(input);
  }
  Refresh();
}

void Urlbar::OnResultChanged(AutocompleteController*, bool) {
  if (!starting_)
    Refresh();
}

void Urlbar::SpacesChanged() {
  if (WindowSpaces::From(window()).closing())
    return;
  // Lock Now in a peer can hide results without changing this window's tab
  // or causing another autocomplete notification.
  if (!CanOpen(window(), newtab())) {
    CloseUrlbar(owner(), UrlbarClose::kDiscard);
    return;
  }
  Refresh();
}

std::vector<Row> Urlbar::Suggestions() {
  std::vector<Row> rows;
  // A mode without a query stopped its search and keeps old results.
  if (typed_.empty() && !(site_ && site_->extension))
    return rows;
  const auto mode = model_->mode;
  for (const auto& match : autocomplete_->result()) {
    const auto& url = match.destination_url;
    // Rows for open tabs and search words come from our own data. Matches of
    // the previous query would move or change while the user reads them.
    if (!url.is_valid() || url.SchemeIs("javascript") || match.from_previous ||
        match.type == omnibox::AutocompleteMatchType::kOpenTab ||
        match.type == omnibox::AutocompleteMatchType::kNullResultMessage ||
        AutocompleteMatch::IsStarterPackType(match.type) || match.IsToolbelt())
      continue;
    const bool search = AutocompleteMatch::IsSearchType(match.type);
    if (mode == Mode::kSite) {
      if (site_->extension ? match.keyword != site_->keyword
                           : search || !OnHost(url, site_->host))
        continue;
    } else if (search && mode != Mode::kNone) {
      continue;
    }
    const auto contents = base::UTF16ToUTF8(match.contents);
    const auto description = base::UTF16ToUTF8(match.description);
    Row row;
    if (search) {
      row = NewRow(Kind::kSearch, "search:" + contents, contents);
      row->detail = description;
    } else {
      row = NewRow(match.type == omnibox::AutocompleteMatchType::kBookmarkTitle
                       ? Kind::kBookmark
                       : Kind::kHistory,
                   "url:" + PageKey(url), description);
      const auto address = DisplayUrl(url);
      if (row->title.empty())
        row->title = address;
      else
        row->detail = address;
      if (url.SchemeIsHTTPOrHTTPS())
        row->favicons.push_back(Favicon(url));
    }
    row->url = url.spec();
    row.match = std::make_unique<AutocompleteMatch>(match);
    rows.push_back(std::move(row));
  }
  return rows;
}

std::vector<Row> Urlbar::BuildRows() {
  switch (model_->mode) {
    case Mode::kCommands:
      return ActionRows(window(), typed_, /*commands=*/true);
    case Mode::kTabs:
      return MatchingTabs(window(), typed_);
    case Mode::kHistory:
    case Mode::kBookmarks:
      return Suggestions();
    case Mode::kSite: {
      auto rows = Suggestions();
      if (site_->extension)
        return rows;
      const auto name = base::UTF16ToUTF8(site_->name);
      const GURL home(base::StrCat({"https://", site_->host}));
      Row row;
      if (typed_.empty()) {
        row = NewRow(Kind::kHistory, "site", name);
        row->detail = site_->host;
        row->url = home.spec();
        row->favicons.push_back(Favicon(home));
      } else {
        row = NewRow(Kind::kSearch, "site", base::UTF16ToUTF8(typed_));
        row->detail = "Search " + name;
        row->url = SiteSearchUrl().spec();
      }
      rows.insert(rows.begin(), std::move(row));
      return rows;
    }
    case Mode::kNone:
      break;
  }
  if (typed_.empty())
    return SuggestsTabs(window())
               ? TabRows(window(), [](tabs::TabInterface*,
                                      std::u16string_view) { return true; })
               : std::vector<Row>();

  auto rows = Suggestions();
  if (untouched_ && !newtab()) {
    auto* tab = window()->GetTabStripModel()->GetActiveTab();
    const GURL& url = tab->GetURL();
    auto row = NewRow(Kind::kPage, "url:" + PageKey(url),
                      base::UTF16ToUTF8(OpenTabData::From(tab).Title(tab)));
    row->detail = DisplayUrl(url);
    row->hint = "Current Page";
    row->url = url.spec();
    if (url.SchemeIsHTTPOrHTTPS())
      row->favicons.push_back(Favicon(url));
    rows.insert(rows.begin(), std::move(row));
    return rows;
  }
  if (typed_.starts_with(u'@')) {
    size_t next = 0;
    for (const auto& word : kSearchWords) {
      if (!word.word.starts_with(base::i18n::ToLower(typed_)) ||
          !CanSearch(window(), word.mode))
        continue;
      auto row = NewRow(Kind::kSearchWord, base::UTF16ToUTF8(word.word),
                        std::string(word.title));
      row->detail = row->id;
      rows.insert(rows.begin() + next++, std::move(row));
    }
    if (next)
      return rows;
  }
  const auto& learned =
      window()->GetProfile()->GetPrefs()->GetDict("open.action_scores");
  size_t next = 0;
  for (auto& row : ActionRows(window(), typed_, /*commands=*/false)) {
    const int priority = learned.FindInt(row->id).value_or(0);
    const size_t slot = priority > 0 ? 0 : std::max(1, -priority);
    next = std::min(rows.size(), std::max(next, slot));
    rows.insert(rows.begin() + next++, std::move(row));
  }
  AddSidebarRows(window(), typed_, rows);
  return rows;
}

void Urlbar::Refresh() {
  auto rows = BuildRows();
  if (!new_query_) {
    // Rows down to the selection stay as they are while the user reads them.
    // Below it, known rows keep their order and new rows go to the end.
    auto& old = rows_;
    auto selected = std::ranges::find(old, selected_, &mojom::UrlbarResult::id);
    const size_t keep = selected == old.end() ? 0 : selected - old.begin() + 1;
    std::vector<Row> merged;
    for (size_t i = 0; i < old.size(); ++i) {
      if (i < keep) {
        // A row that no longer leads anywhere goes away. If it was selected,
        // nothing is, so that Enter cannot open a different destination.
        if (Valid(window(), *old[i]))
          merged.push_back(std::move(old[i]));
        else if (i + 1 == keep)
          selected_.clear();
      } else if (auto it = std::ranges::find(rows, old[i]->id,
                                             &mojom::UrlbarResult::id);
                 it != rows.end()) {
        merged.push_back(std::move(*it));
        rows.erase(it);
      }
    }
    std::ranges::move(rows, std::back_inserter(merged));
    rows = std::move(merged);
  }
  new_query_ = false;
  RemoveRepeats(rows);
  const bool list =
      model_->mode == Mode::kCommands || model_->mode == Mode::kTabs;
  const size_t limit =
      typed_.empty() || autocomplete_->done() ? kMaxRows : kMaxFirstRows;
  if (!list && rows.size() > limit)
    rows.resize(limit);
  rows_ = std::move(rows);
  if (select_first_ && !rows_.empty()) {
    selected_ = rows_.front()->id;
    select_first_ = false;
  }
  Complete();
  ExplainOnce();
  Update();
}

void Urlbar::Complete() {
  if (!std::exchange(complete_, false) || model_->mode != Mode::kNone ||
      rows_.empty())
    return;
  const auto* match = autocomplete_->result().default_match();
  const auto& first = *rows_.front();
  if (match && !match->inline_autocompletion.empty() && first.url &&
      PageKey(GURL(*first.url)) == PageKey(match->destination_url))
    field()->OnInlineAutocompleteTextMaybeChanged(typed_,
                                                  match->inline_autocompletion);
}

std::optional<Urlbar::Site> Urlbar::FindSite() const {
  auto* profile = window()->GetProfile();
  if (!profile->GetPrefs()->GetBoolean("open.urlbar.site_search"))
    return std::nullopt;
  const auto text = base::i18n::ToLower(typed_);
  if (model_->mode != Mode::kNone || text.empty() || text.front() == u'@')
    return std::nullopt;
  auto* engines = TemplateURLServiceFactory::GetForProfile(profile);
  auto from_engine = [&](const TemplateURL* engine) -> std::optional<Site> {
    if (!engine || !engine->CanBeUsedForKeywordMatching() ||
        engine->starter_pack_id() !=
            template_url_starter_pack_data::StarterPackId::kNone)
      return std::nullopt;
    const bool extension = engine->type() == TemplateURL::OMNIBOX_API_EXTENSION;
    const auto& terms = engines->search_terms_data();
    if (extension ? profile->IsOffTheRecord()
                  : !engine->SupportsReplacement(terms))
      return std::nullopt;
    Site site{.name = engine->short_name(),
              .keyword = engine->keyword(),
              .extension = extension};
    if (!extension) {
      const GURL url(engine->url_ref().ReplaceSearchTerms(
          TemplateURLRef::SearchTermsArgs(u"x"), terms));
      site.host = std::string(SiteHost(url));
    }
    return site;
  };
  auto from_known = [](const KnownSite& site) {
    return Site{.name = std::u16string(site.name),
                .host = std::string(site.host),
                .search = std::string(site.search)};
  };

  if (auto site = from_engine(engines->GetTemplateURLForKeyword(text)))
    return site;
  // The address in the field counts with its completion.
  const auto address = base::UTF16ToUTF8(field()->GetText());
  const GURL url(address.contains("://") ? address : "https://" + address);
  if (url.is_valid() && url.host().contains('.')) {
    for (const auto& site : kSites)
      if (OnHost(url, site.host))
        return from_known(site);
    if (auto site = from_engine(engines->GetTemplateURLForKeyword(
            base::UTF8ToUTF16(SiteHost(url)))))
      return site;
  }
  auto named = [&](std::u16string_view name) {
    return text.size() > 2 && base::i18n::ToLower(name).starts_with(text);
  };
  for (const auto& site : kSites)
    if (text == site.alias || named(site.name))
      return from_known(site);
  for (const TemplateURL* engine : engines->GetTemplateURLs()) {
    if (!named(engine->short_name()))
      continue;
    if (auto site = from_engine(engine))
      return site;
  }
  return std::nullopt;
}

GURL Urlbar::SiteSearchUrl() const {
  if (site_->keyword.empty()) {
    std::string url = site_->search;
    base::ReplaceFirstSubstringAfterOffset(
        &url, 0, "%s",
        base::EscapeQueryParamValue(base::UTF16ToUTF8(typed_), false));
    return GURL(url);
  }
  auto* engines =
      TemplateURLServiceFactory::GetForProfile(window()->GetProfile());
  const auto* engine = engines->GetTemplateURLForKeyword(site_->keyword);
  return engine ? GURL(engine->url_ref().ReplaceSearchTerms(
                      TemplateURLRef::SearchTermsArgs(typed_),
                      engines->search_terms_data()))
                : GURL();
}

void Urlbar::SearchSite() {
  auto site = FindSite();
  if (!site)
    return;
  field()->SetFocus(false);
  const auto query = typed_;
  EnterMode(Mode::kSite);
  before_mode_ = query;
  site_ = std::move(site);
  SetText({});
  Search(false);
}

void Urlbar::DropCompletion() {
  if (field()->GetText() != typed_)
    field()->OnInlineAutocompleteTextMaybeChanged(typed_, {});
}

void Urlbar::Update() {
  const auto text = field()->GetText();
  const auto range = field()->GetSelectionBounds();
  // Moving the caret accepts an inline completion.
  if (text.size() > typed_.size() && text.starts_with(typed_) &&
      (range.GetMin() != typed_.size() || range.GetMax() != text.size()))
    typed_ = text;
  model_->value = base::UTF16ToUTF8(text);
  model_->start = range.GetMin();
  model_->end = range.GetMax();
  auto& spaces = WindowSpaces::From(window());
  const auto* space = spaces.Find(spaces.active());
  model_->accent = space && !window()->GetProfile()->IsOffTheRecord()
                       ? SpaceColor(*space)
                       : std::string();
  model_->site = site_ ? base::UTF16ToUTF8(site_->name) : std::string();
  model_->site_favicon =
      site_ && !site_->extension
          ? Favicon(GURL(base::StrCat({"https://", site_->host})))
          : std::string();
  // The hint belongs to the first result. After another choice, Tab moves on.
  model_->tab_site.clear();
  if (!rows_.empty() && rows_.front()->id == selected_) {
    if (auto site = FindSite())
      model_->tab_site = base::UTF16ToUTF8(site->name);
  }
  for (auto& row : rows_)
    row->selected = row->id == selected_;
  if (!page_)
    return;
  auto model = model_.Clone();
  for (const auto& row : rows_)
    model->results.push_back(row.shown.Clone());
  page_->Update(std::move(model));
}
void Urlbar::FocusField(uint32_t start, uint32_t end) {
  if (start > end || end > field()->GetText().size())
    return;
  field()->SetFocus(false);
  field()->SetSelectionBounds(gfx::Range(start, end));
  Update();
}
void Urlbar::ShowEditMenu(int32_t x, int32_t y) {
  // The visible input is a read-only copy. Only the native field can paste.
  // An NSMenu runs its own loop, so leave the page's message first.
  gfx::Point screen(x, y);
  views::View::ConvertPointToScreen(this, &screen);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&Urlbar::RunEditMenu, weak_.GetWeakPtr(), screen));
}
void Urlbar::RunEditMenu(const gfx::Point& screen) {
  field()->SetFocus(false);
  owner()->GetLocationBarView()->omnibox_view()->ShowContextMenu(
      screen, ui::mojom::MenuSourceType::kMouse);
}
void Urlbar::SelectResult(const std::string& id) {
  if (!std::ranges::contains(rows_, id, &mojom::UrlbarResult::id))
    return;
  selected_ = id;
  select_first_ = false;
  // The completion names the first result. Another choice drops it.
  if (id != rows_.front()->id)
    DropCompletion();
  Update();
}
void Urlbar::ClearSearchMode() {
  field()->SetFocus(false);
  model_->mode = Mode::kNone;
  site_.reset();
  if (typed_.empty())
    SetText(before_mode_);
  Search(false);
}

bool Urlbar::DeleteSelected() {
  auto row = std::ranges::find(rows_, selected_, &mojom::UrlbarResult::id);
  if (row == rows_.end() || !row->match || !row->match->SupportsDeletion())
    return false;
  const auto deleted = std::move(row->match);
  row = rows_.erase(row);
  if (row == rows_.end() && !rows_.empty())
    --row;
  selected_ = rows_.empty() ? std::string() : (*row)->id;
  // It can name the deleted address.
  DropCompletion();
  autocomplete_->DeleteMatch(*deleted);
  Refresh();
  return true;
}

void Urlbar::ExplainOnce() {
  auto* profile = window()->GetProfile();
  // A Private window cannot remember that it showed this.
  if (rows_.empty() || profile->IsOffTheRecord() ||
      profile->GetPrefs()->GetBoolean(kExplained))
    return;
  profile->GetPrefs()->SetBoolean(kExplained, true);
  std::vector<Button> buttons;
  buttons.push_back({"Search Settings", base::BindOnce(
                                            [](BrowserView* owner) {
                                              CloseUrlbar(
                                                  owner, UrlbarClose::kDismiss);
                                              GetPanels(owner->browser())
                                                  ->Show("settings")
                                                  ->SelectSection("search");
                                            },
                                            owner())});
  buttons.push_back({"Got it", base::DoNothing()});
  ShowNotification("About these results",
                   "From open tabs, history, bookmarks and your search engine.",
                   std::move(buttons));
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
  CloseUrlbar(owner(), UrlbarClose::kDismiss);
}

bool Urlbar::Key(int code, int mods) {
  if (field()->IsImeShowingPopup())
    return false;
  if (!mods && code == ui::VKEY_ESCAPE) {
    Dismiss();
    return true;
  }
  if (!mods && code == ui::VKEY_TAB) {
    if (!model_->tab_site.empty()) {
      SearchSite();
      return true;
    }
    auto row = std::ranges::find(rows_, selected_, &mojom::UrlbarResult::id);
    if (row != rows_.end() && (*row)->kind == Kind::kSearchWord) {
      Accept(selected_, 0);
      return true;
    }
    if (typed_.empty() &&
        (model_->mode == Mode::kNone || model_->mode == Mode::kCommands)) {
      EnterMode(model_->mode == Mode::kNone ? Mode::kCommands : Mode::kNone);
      Search(false);
      return true;
    }
  }
  if (!mods && code == ui::VKEY_BACK && model_->mode != Mode::kNone &&
      typed_.empty()) {
    ClearSearchMode();
    return true;
  }
  if (mods == Event::kShiftKey && code == ui::VKEY_DELETE && DeleteSelected())
    return true;
  bool next = (!mods && code == ui::VKEY_DOWN) ||
              (mods == Event::kControlKey && code == ui::VKEY_N);
  bool prev = (!mods && code == ui::VKEY_UP) ||
              (mods == Event::kControlKey && code == ui::VKEY_P);
  if (next || prev ||
      (code == ui::VKEY_TAB && (!mods || mods == Event::kShiftKey))) {
    auto& rows = rows_;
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
    return true;
  }
  return false;
}

void Urlbar::PickResult(const std::string& id, bool background) {
  Accept(id, background ? kBackgroundKey : 0);
}

void Urlbar::Accept(const std::string& id, int mods) {
  auto it = std::ranges::find(rows_, id, &mojom::UrlbarResult::id);
  if (it == rows_.end())
    return;
  // The bar can end before the action runs, so copy the row.
  auto copy = [](const Row& row) {
    return Row{row.shown.Clone(),
               row.match ? std::make_unique<AutocompleteMatch>(*row.match)
                         : nullptr};
  };
  auto picked = copy(*it);
  auto* browser = window();
  auto* view = owner();
  const bool newtab = model_->newtab;
  if (!CanOpen(browser, newtab))
    return;
  auto* prefs = browser->GetProfile()->GetPrefs();
  // Check before a modifier can turn a stale row into a navigation. Run()
  // checks commands again after the popup closes.
  if (!Valid(browser, *picked)) {
    if (picked->tab_id)
      CloseUrlbar(view, UrlbarClose::kDiscard);
    return;
  }
  if (picked->kind == Kind::kSearchWord) {
    field()->SetFocus(false);
    EnterMode(std::ranges::find(kSearchWords, base::UTF8ToUTF16(picked->id),
                                &SearchWord::word)
                  ->mode);
    SetText({});
    Search(false);
    return;
  }
  const bool new_tab_key = mods & Event::kAltKey;
  const bool background = !new_tab_key && (mods & kBackgroundKey);
  // Asking for another tab opens a second copy of an open tab's page.
  if (picked->kind == Kind::kSwitchTab && (new_tab_key || background))
    picked->kind = Kind::kHistory;
  if (mods && prefs->GetBoolean("open.urlbar.enable_overrides")) {
    if (picked->kind == Kind::kSwitchTab) {
      picked->kind = Kind::kHistory;
    } else if (IsAction(picked->kind)) {
      auto destination = std::ranges::find_if(
          rows_, [](const Row& r) { return r->url && !r->tab_id; });
      if (destination == rows_.end())
        return;
      picked = copy(*destination);
    }
  }
  const bool page =
      picked->kind == Kind::kHistory || picked->kind == Kind::kBookmark ||
      picked->kind == Kind::kSearch || picked->kind == Kind::kPage;
  if (model_->mode == Mode::kNone || typed_.size() > 1) {
    ScopedDictPrefUpdate learned(prefs, "open.action_scores");
    for (const auto& row : rows_) {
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
  auto transition = ui::PAGE_TRANSITION_TYPED;
  auto* active = browser->GetTabStripModel()->GetActiveTab();
  if (!active)
    return;
  const GURL url(picked->url.value_or(std::string()));
  const bool other_host =
      active->IsPinned() && active->GetURL().host() != url.host() &&
      prefs->GetBoolean("open.urlbar.open_pinned_in_new_tab");
  const bool empty = active->GetURL() == chrome::kChromeUINewTabURL ||
                     active->GetURL() == chrome::kChromeUINewTabPageURL;
  const bool create_tab =
      background || ((newtab || new_tab_key) && !empty) || other_host;
  const auto disposition =
      background   ? ui::mojom::WindowOpenDisposition::kNewBackgroundTab
      : create_tab ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
                   : ui::mojom::WindowOpenDisposition::kCurrentTab;
  if (page && !CanOpen(browser, create_tab))
    return;
  const auto text = typed_;
  if (page && background) {
    // Keep the bar for the next pick. The whole query is selected, so typing
    // starts a new one.
    field()->SelectAll(false);
    Update();
  } else {
    CloseUrlbar(view, UrlbarClose::kDiscard);
  }
  // Only browser-owned state and the copies are used from here on. The match
  // points to a provider that lives until the view goes, in a later task.
  auto& spaces = WindowSpaces::From(browser);
  if (page && picked.match) {
    transition = picked.match->transition;
    auto* client = view->GetLocationBarView()->GetOmniboxController()->client();
    const auto* engine =
        picked.match->GetTemplateURL(client->GetTemplateURLService());
    if (engine && engine->type() == TemplateURL::OMNIBOX_API_EXTENSION) {
      client->ProcessExtensionMatch(text, engine, *picked.match, disposition);
      return;
    }
  }
  if (page) {
    NavigateParams params(browser, url, transition);
    params.disposition = disposition;
    Navigate(&params);
  } else if (picked->kind == Kind::kAction) {
    RunAction(browser, picked->id);
  } else if (picked->kind == Kind::kSpace) {
    if (auto* space = spaces.Find(picked->id)) {
      RecordMove(browser->GetProfile(), kMoveSpace);
      ActivateSpace(browser, *space);
    }
  } else if (picked->kind == Kind::kExtension) {
    if (auto* action = EnabledExtension(browser, picked->id))
      action->ExecuteUserAction(
          ToolbarActionViewModel::InvocationSource::kCommand);
  } else if (picked->kind == Kind::kFolder) {
    RevealFolder(browser, *picked);
  } else if (Valid(browser, *picked)) {
    ActivateInWindow(browser, OpenTabData::Find(browser->GetProfile(),
                                                *picked->tab_id));
  }
}

void Urlbar::Retire() {
  // A new bar takes this ID while the exit still plays.
  SetID(0);
  field()->ApplyCaretVisibility();
  weak_.InvalidateWeakPtrs();
  spaces_changed_ = {};
  autocomplete_observation_.Reset();
  autocomplete_->Stop(AutocompleteStopReason::kClobbered);
  owner()->GetLocationBarView()->omnibox_view()->CloseContextMenu();
  OverlayPipe<mojom::UrlbarHandler>::Detach(web_contents());
  rows_.clear();
  buttons_.clear();
  // A bar that was never drawn has nothing to fade. Hide it, because its first
  // frame can still arrive and would show it.
  const bool drawn = !concealed();
  if (drawn)
    UpdateRects({});
  else
    SetVisible(false);
  if (page_)
    page_->Close();
  page_.reset();
  exit_.Start(FROM_HERE, drawn ? kExit : base::TimeDelta(),
              base::BindOnce(&Urlbar::Remove, base::Unretained(this)));
}

base::DictValue Urlbar::State() const {
  base::ListValue results;
  for (const auto& row : rows_) {
    results.Append(
        base::DictValue()
            .Set("title", row->title)
            .Set("type", Type(row->kind))
            .Set("selected", row->selected)
            .Set("url", row->url ? base::Value(*row->url) : base::Value())
            .Set("tab", row->tab_id ? base::Value(*row->tab_id) : base::Value())
            .Set("folder", row->kind == Kind::kFolder ? base::Value(row->id)
                                                      : base::Value())
            .Set("path", row->kind == Kind::kFolder ? base::Value(row->detail)
                                                    : base::Value())
            .Set("detail", row->detail)
            .Set("hint", row->hint)
            .Set("action", row->kind == Kind::kAction ? base::Value(row->id)
                                                      : base::Value())
            .Set("space", row->kind == Kind::kSpace ? base::Value(row->id)
                                                    : base::Value()));
  }
  return base::DictValue()
      .Set("open", true)
      .Set("newtab", newtab())
      .Set("floating", true)
      .Set("native_cursor", owner()->GetLocationBarView()->omnibox_view()
                                 ->GetCursorEnabled())
      .Set("query", typed_)
      .Set("text", model_->value)
      .Set("complete", autocomplete_->done())
      .Set("selection_start", static_cast<int>(model_->start))
      .Set("selection_end", static_cast<int>(model_->end))
      .Set("search_mode", model_->mode == Mode::kNone
                              ? base::Value()
                              : base::Value(Name(model_->mode)))
      .Set("search_site", model_->site)
      .Set("tab_site", model_->tab_site)
      .Set("results", std::move(results));
}
BEGIN_METADATA(Urlbar)
END_METADATA
}  // namespace open_desktop
