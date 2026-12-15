#include "open/urlbar.h"

#include <algorithm>
#include <map>
#include <utility>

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
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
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
    {"new-split-view", "New Split View", IDC_NEW_SPLIT_TAB},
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
  bool editable = !profile->IsOffTheRecord() && !tab->IsSplit() &&
                  !data.parent() && !data.lock_tab() &&
                  !spaces.Locked(spaces.active());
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
  if (id == "new-space" || id == "new-folder")
    return !profile->IsOffTheRecord();
  if (id == "collapse-folders" || id == "expand-folders")
    return std::ranges::any_of(spaces.folders(), [&](const Folder& f) {
      return f.space == spaces.active() &&
             f.collapsed == (id == "expand-folders");
    });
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
  if (global && (query.size() < 3 || query.size() >= 2048 ||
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
  if (global && choices.size() > 5)
    choices.resize(5);
  std::ranges::stable_sort(choices, std::greater<>(), &Candidate::priority);
  std::vector<Row> rows;
  for (auto& c : choices) {
    rows.push_back(std::move(c.row));
  }
  return rows;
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

Urlbar::Urlbar(BrowserView* owner, bool newtab) : UrlbarBase(owner) {
  model_->newtab = newtab;
  auto* client = owner->GetLocationBarView()->GetOmniboxController()->client();
  autocomplete_ = std::make_unique<AutocompleteController>(
      client->CreateAutocompleteProviderClient(),
      AutocompleteControllerConfig{
          .provider_types = AutocompleteClassifier::DefaultOmniboxProviders()});
  autocomplete_->AddObserver(this);
}
Urlbar::~Urlbar() {
  autocomplete_->RemoveObserver(this);
}
OmniboxView* Urlbar::field() const {
  return owner()->GetLocationBarView()->GetOmniboxView();
}

void Urlbar::Open(const std::u16string& value) {
  Load(GURL("chrome://open-sidebar/overlays/urlbar/urlbar.html"));
  field()->SetFocus(false);
  field()->SetUserText(value, false);
  field()->SelectAll(false);
  Edit();
}
void Urlbar::Edit() {
  std::u16string value = field()->GetText();
  if (model_->mode == Mode::kNone && value.starts_with(u"` ")) {
    model_->mode = Mode::kSpaces;
    value.erase(0, 2);
    field()->SetUserText(value, false);
  }
  model_->value = base::UTF16ToUTF8(value);
  selected_.clear();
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

void Urlbar::Refresh() {
  auto rows = Actions(window(), model_->mode, base::UTF8ToUTF16(model_->value));
  if (model_->mode == Mode::kNone) {
    std::vector<Row> suggestions;
    std::map<std::string, int> occurrences;
    for (const auto& match : autocomplete_->result()) {
      const auto& url = match.destination_url;
      if (!url.is_valid() || url.SchemeIs("javascript"))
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
      if (match.has_tab_match.value_or(false)) {
        for (auto* tab : SidebarTabs(window())) {
          auto& data = OpenTabData::From(tab);
          if (!tab->IsActivated() && tab->GetURL() == url && !data.parent() &&
              data.Visible(WindowSpaces::From(window()))) {
            row->kind = Kind::kSwitchTab;
            row->id = "tab:" + OpenTabData::Id(tab) + ":" + row->id;
            row->tab_id = OpenTabData::Id(tab);
            break;
          }
        }
      }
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
    rows = std::move(suggestions);
  }
  model_->results = std::move(rows);
  // A missing selection stays unselected until the next edit or explicit
  // selection. Never submit a different destination at the old index.
  if (selected_.empty() && !model_->results.empty() &&
      ((model_->mode == Mode::kCommands && field()->GetText().size() > 1) ||
       (model_->mode == Mode::kNone && !model_->value.empty())))
    selected_ = model_->results.front()->id;
  Update();
}

void Urlbar::Update() {
  if (!page_)
    return;
  auto range = field()->GetSelectionBounds();
  model_->start = range.GetMin();
  model_->end = range.GetMax();
  for (auto& row : model_->results)
    row->selected = row->id == selected_;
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
  Update();
}
void Urlbar::ClearSearchMode() {
  field()->SetFocus(false);
  model_->mode = Mode::kNone;
  Edit();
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
  if (!mods && code == ui::VKEY_RETURN) {
    if (!selected_.empty())
      PickResult(selected_);
    return true;
  }
  return false;
}

void Urlbar::PickResult(const std::string& id) {
  auto it = std::ranges::find_if(model_->results,
                                 [&](const Row& row) { return row->id == id; });
  if (it == model_->results.end())
    return;
  auto picked = (*it).Clone();
  auto* browser = window();
  auto* view = owner();
  if (!browser->GetTabStripModel()->GetActiveTab())
    return;
  bool newtab = model_->newtab;
  auto* prefs = browser->GetProfile()->GetPrefs();
  if (model_->mode == Mode::kNone || field()->GetText().size() > 1) {
    ScopedDictPrefUpdate learned(prefs, "open.action_scores");
    for (const auto& row : model_->results) {
      if (!IsAction(row->kind))
        continue;
      int value = std::clamp(
          learned->FindInt(row->id).value_or(0) + (row->id == id ? 1 : -1), -5,
          5);
      if (value)
        learned->Set(row->id, value);
      else
        learned->Remove(row->id);
    }
  }
  CloseUrlbar(view, false);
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
  } else if (picked->kind == Kind::kSwitchTab) {
    auto* tab = OpenTabData::Find(*picked->tab_id);
    if (tab && std::ranges::contains(SidebarTabs(browser), tab) &&
        OpenTabData::From(tab).Visible(spaces))
      ActivateInWindow(browser, tab);
  } else {
    GURL url(*picked->url);
    auto* active = browser->GetTabStripModel()->GetActiveTab();
    if (!active)
      return;
    bool other_host = active->IsPinned() &&
                      active->GetURL().host() != url.host() &&
                      prefs->GetBoolean("open.urlbar.open_pinned_in_new_tab");
    NavigateParams params(browser, url, ui::PAGE_TRANSITION_TYPED);
    params.disposition =
        newtab || other_host
            ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
            : ui::mojom::WindowOpenDisposition::kCurrentTab;
    Navigate(&params);
  }
}

base::DictValue Urlbar::State() const {
  base::ListValue results;
  for (const auto& row : model_->results) {
    results.Append(
        base::DictValue()
            .Set("title", row->title)
            .Set("type", Type(row->kind))
            .Set("action", row->kind == Kind::kAction ? base::Value(row->id)
                                                      : base::Value())
            .Set("space", row->kind == Kind::kSpace ? base::Value(row->id)
                                                    : base::Value()));
  }
  return base::DictValue()
      .Set("open", true)
      .Set("newtab", newtab())
      .Set("floating", true)
      .Set("query", model_->value)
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
