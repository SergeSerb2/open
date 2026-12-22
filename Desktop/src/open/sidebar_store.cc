#include "open/sidebar_store.h"

#include <algorithm>
#include <climits>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/strings/utf_string_conversions.h"
#include "base/token.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/webui_url_constants.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/core/session_types.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tabs/public/tab_interface.h"
#include "open/sidebar_file.h"
#include "open/sidebar_import.h"
#include "open/tab_actions.h"

namespace open_desktop {
namespace {

using Window = BrowserWindowInterface;
using Dict = base::DictValue;
using List = base::ListValue;

constexpr char kStore[] = "open.sidebar_store";
// Written by builds that had no store. Read once, by Migrate().
constexpr char kLegacyFolders[] = "open.folders";
constexpr base::TimeDelta kWriteDelay = base::Milliseconds(250);

std::string Text(const Dict& row, std::string_view key) {
  const auto* text = row.FindString(key);
  return text ? *text : std::string();
}

std::optional<Dict> WindowState(const sessions::SessionWindow& window) {
  auto it = window.extra_data.find(kWindowKey);
  return it == window.extra_data.end()
             ? std::nullopt
             : base::JSONReader::ReadDict(it->second, base::JSON_PARSE_RFC);
}

// Sessions from before window sync hold only synced windows.
bool Synced(const std::optional<Dict>& state) {
  return !state || state->FindBool("synced").value_or(true);
}

std::optional<Dict> TabRow(const sessions::SessionTab& tab) {
  auto it = tab.extra_data.find(kTabKey);
  if (it == tab.extra_data.end() || it->second == kPreview)
    return std::nullopt;
  // The first builds stored only the UUID.
  if (!it->second.starts_with('{'))
    return Dict().Set("id", it->second).Set("space", "");
  return base::JSONReader::ReadDict(it->second, base::JSON_PARSE_RFC);
}

TabKind RowKind(const Dict& row) {
  return !row.contains("pin")         ? TabKind::kNormal
         : Text(row, "space").empty() ? TabKind::kEssential
                                      : TabKind::kPinned;
}

// Keeps the selection on the same tab while tabs are removed or reordered.
template <typename Change>
void ChangeTabs(sessions::SessionWindow& window, Change change) {
  const auto index = static_cast<size_t>(window.selected_tab_index);
  const auto* selected =
      index < window.tabs.size() ? window.tabs[index].get() : nullptr;
  change(window.tabs);
  auto it = std::ranges::find(window.tabs, selected,
                              [](const auto& tab) { return tab.get(); });
  window.selected_tab_index =
      it == window.tabs.end() ? 0 : static_cast<int>(it - window.tabs.begin());
}

}  // namespace

base::ListValue WriteSpaces(const std::vector<Space>& spaces) {
  List rows;
  for (const auto& space : spaces) {
    auto row = Dict().Set("id", space.id).Set("name", space.name);
    if (space.icon)
      row.Set("icon", *space.icon);
    if (!space.theme_json.empty())
      row.Set("theme", space.theme_json);
    if (!space.container.empty())
      row.Set("container", space.container);
    rows.Append(std::move(row));
  }
  return rows;
}

std::vector<Space> ReadSpaces(Profile* profile, const base::ListValue& rows) {
  std::vector<Space> spaces;
  for (const auto& value : rows) {
    const auto& row = value.GetDict();
    const auto* icon = row.FindString("icon");
    const auto container = Text(row, "container");
    spaces.push_back({*row.FindString("id"), *row.FindString("name"),
                      icon ? std::make_optional(*icon) : std::nullopt, "",
                      HasContainer(profile, container) ? container : "",
                      Text(row, "theme")});
  }
  return spaces;
}

base::ListValue WriteFolders(const std::vector<Folder>& folders) {
  List rows;
  for (const auto& folder : folders) {
    auto row = Dict()
                   .Set("id", folder.id)
                   .Set("space", folder.space)
                   .Set("name", folder.name)
                   .Set("collapsed", folder.collapsed);
    if (folder.is_live_folder)
      row.Set("live", true);
    if (folder.parent)
      row.Set("parent", *folder.parent);
    rows.Append(std::move(row));
  }
  return rows;
}

std::vector<Folder> ReadFolders(const base::ListValue& rows) {
  // Validate ancestry before publishing any links. Limit traversal even
  // when the saved graph is cyclic.
  std::vector<Folder> pending;
  std::map<std::string, size_t> by_id;
  for (const auto& value : rows) {
    const auto& row = value.GetDict();
    const auto* id = row.FindString("id");
    const auto* name = row.FindString("name");
    const auto* parent = row.FindString("parent");
    if (!id || !base::Uuid::ParseLowercase(*id).is_valid() || !name ||
        !row.FindBool("collapsed") || (row.contains("parent") && !parent) ||
        !by_id.emplace(*id, pending.size()).second) {
      LOG(ERROR) << "Ignoring invalid or duplicate folder record";
      continue;
    }
    pending.push_back({*id,
                       Text(row, "space"),
                       *name,
                       parent ? std::make_optional(*parent) : std::nullopt,
                       *row.FindBool("collapsed"),
                       row.FindBool("live").value_or(false),
                       {}});
  }
  std::vector<Folder> folders;
  for (const auto& folder : pending) {
    auto parent = folder.parent;
    for (size_t depth = 1; parent && depth < kMaxFolderDepth; ++depth) {
      auto it = by_id.find(*parent);
      if (it == by_id.end() || pending[it->second].space != folder.space)
        break;
      parent = pending[it->second].parent;
    }
    if (parent) {
      LOG(ERROR) << "Ignoring folder with invalid ancestry";
      continue;
    }
    folders.push_back(folder);
  }
  return folders;
}

std::vector<std::string> ArrangeIds(const std::vector<Space>& spaces,
                                    const std::vector<Folder>& folders,
                                    const std::vector<OrderedTab>& tabs,
                                    const std::vector<std::string>& saved,
                                    bool strip_wins) {
  // A place is a saved position. Tabs without one share the position of a
  // neighbor and are told apart by their strip order.
  using Place = std::pair<size_t, int>;
  constexpr Place kLast{SIZE_MAX, INT_MAX};
  std::map<std::string, size_t> positions;
  for (const auto& id : saved)
    positions.try_emplace(id, positions.size());

  // Each strip fills its own saved positions in strip order. A tab with no
  // position stays below its neighbor in the strip. Without a neighbor it is
  // a new tab at the top, or in a new strip.
  std::vector<Place> places(tabs.size(), kLast);
  for (size_t begin = 0, end; begin < tabs.size(); begin = end) {
    end = begin;
    std::vector<size_t> own;
    while (end < tabs.size() && tabs[end].strip == tabs[begin].strip) {
      auto it = positions.find(tabs[end].id);
      if (it != positions.end() && !tabs[end].follows)
        own.push_back(it->second);
      ++end;
    }
    if (strip_wins)
      std::ranges::sort(own);
    size_t next = 0;
    for (size_t i = begin; i < end; ++i) {
      const int index = static_cast<int>(i);
      if (!tabs[i].follows && positions.contains(tabs[i].id))
        places[i] = {own[next++], 0};
      else if (next > 0)
        places[i] = {own[next - 1], index + 1};
      else if (!own.empty())
        places[i] = {0, index - static_cast<int>(tabs.size())};
      else
        places[i] = {SIZE_MAX, index};
    }
  }

  std::map<std::string, const Folder*> folders_by_id;
  std::map<const Folder*, Place> folder_places;
  for (const auto& folder : folders) {
    folders_by_id.emplace(folder.id, &folder);
    auto it = positions.find(folder.id);
    folder_places.emplace(
        &folder, it == positions.end() ? kLast : Place{it->second, 0});
  }
  auto folder_of = [&](const std::optional<std::string>& id) -> const Folder* {
    auto it = id ? folders_by_id.find(*id) : folders_by_id.end();
    return it == folders_by_id.end() ? nullptr : it->second;
  };
  // A folder that has tabs is where its first tab is.
  std::map<const Folder*, Place> first_tabs;
  for (size_t i = 0; i < tabs.size(); ++i) {
    if (tabs[i].kind != TabKind::kPinned)
      continue;
    for (const auto* folder = folder_of(tabs[i].folder); folder;
         folder = folder_of(folder->parent)) {
      auto [it, added] = first_tabs.try_emplace(folder, places[i]);
      if (!added)
        it->second = std::min(it->second, places[i]);
    }
  }
  for (const auto& [folder, place] : first_tabs) {
    if (strip_wins || !positions.contains(folder->id))
      folder_places[folder] = place;
  }

  struct Entry {
    Place place;
    const std::string* id;
    const Folder* folder;
  };
  using Parent = std::tuple<TabKind, std::string, const Folder*>;
  std::map<Parent, std::vector<Entry>> siblings;
  for (const auto& folder : folders) {
    siblings[{TabKind::kPinned, folder.space, folder_of(folder.parent)}]
        .push_back({folder_places[&folder], &folder.id, &folder});
  }
  for (size_t i = 0; i < tabs.size(); ++i) {
    const auto& tab = tabs[i];
    const bool essential = tab.kind == TabKind::kEssential;
    siblings[{tab.kind, essential ? "" : tab.space,
              tab.kind == TabKind::kPinned ? folder_of(tab.folder) : nullptr}]
        .push_back({places[i], &tab.id, nullptr});
  }
  for (auto& [parent, entries] : siblings)
    std::ranges::stable_sort(entries, {}, &Entry::place);

  std::vector<std::string> ids;
  auto emit = [&](auto&& self, const Parent& parent) -> void {
    for (const auto& entry : siblings[parent]) {
      ids.push_back(*entry.id);
      if (entry.folder)
        self(self, {TabKind::kPinned, entry.folder->space, entry.folder});
    }
  };
  emit(emit, {TabKind::kEssential, "", nullptr});
  for (const auto& space : spaces)
    emit(emit, {TabKind::kPinned, space.id, nullptr});
  for (const auto& space : spaces)
    emit(emit, {TabKind::kNormal, space.id, nullptr});
  return ids;
}

// static
SidebarStore* SidebarStore::For(Profile* profile) {
  auto* file = SidebarFile::Get(profile);
  if (!file)
    return nullptr;
  if (!profile->GetUserData(kStore))
    profile->SetUserData(kStore, std::make_unique<SidebarStore>(profile));
  return static_cast<SidebarStore*>(profile->GetUserData(kStore));
}

SidebarStore::SidebarStore(Profile* profile) : profile_(profile) {}
SidebarStore::~SidebarStore() = default;

const std::optional<base::DictValue>& SidebarStore::document() const {
  return SidebarFile::Get(profile_)->document();
}

void SidebarStore::Open(BrowserWindowInterface* window) {
  // A window that opens without a restore cannot see the old session. A
  // restore that starts first converts it in Reconcile().
  if (!SidebarFile::Get(profile_)->found() && !document() &&
      !std::exchange(asked_, true)) {
    waiting_for_session_ = true;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&SidebarStore::ReadLastSession,
                                  weak_.GetWeakPtr()));
  }
  auto& spaces = WindowSpaces::From(window);
  if (!spaces.synced())
    return;
  if (document() && spaces.Peers(window).empty())
    spaces.Adopt(window, *document());
  window->GetTabStripModel()->AddObserver(this);
  Changed();
}

void SidebarStore::Changed() {
  // A new window shows its pins at once. Later changes are only recorded.
  if (!timer_.IsRunning()) {
    timer_.Start(FROM_HERE, seeded_ ? kWriteDelay : base::TimeDelta(),
                 base::BindOnce(&SidebarStore::Update, base::Unretained(this)));
  }
}

void SidebarStore::OnTabStripModelChanged(TabStripModel* strip,
                                          const TabStripModelChange& change,
                                          const TabStripSelectionChange&) {
  if (change.type() != TabStripModelChange::kSelectionOnly)
    Changed();
}

std::vector<BrowserWindowInterface*> SidebarStore::Windows() const {
  std::vector<Window*> windows;
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetProfile() != profile_ ||
        window->GetType() != Window::TYPE_NORMAL)
      continue;
    auto* spaces = WindowSpaces::MaybeFrom(window);
    if (spaces && spaces->synced() && !spaces->closing())
      windows.push_back(window);
  }
  return windows;
}

void SidebarStore::Update() {
  // Windows close one at a time on quit. WindowClosing() saved them together.
  if (browser_shutdown::IsTryingToQuit() || waiting_for_session_ || adding_)
    return;
  const auto windows = Windows();
  // A strip that is empty, moving or restoring reports a change when it ends.
  if (windows.empty() || std::ranges::any_of(windows, [](Window* window) {
        const auto& spaces = WindowSpaces::From(window);
        return spaces.restoring() || spaces.transferring() ||
               window->GetTabStripModel()->empty();
      }))
    return;
  if (!seeded_ && !Seed(windows.front()))
    return;
  Save(windows);
}

bool SidebarStore::Seed(BrowserWindowInterface* window) {
  if (!document()) {
    seeded_ = true;
    return true;
  }
  const auto saved = document()->Clone();
  const auto& rows = *saved.FindList("tabs");
  // A closing window still owns these tabs. Its strip reports their removal.
  for (const auto& row : rows) {
    auto* tab = OpenTabData::Find(*row.GetDict().FindString("id"));
    if (tab && WindowSpaces::From(tab->GetBrowserWindowInterface()).closing())
      return false;
  }
  seeded_ = true;
  std::map<std::string, std::pair<std::string, Panes>> splits;
  for (const auto& value : rows) {
    const auto& row = value.GetDict();
    if (OpenTabData::Find(*row.FindString("id")))
      continue;
    auto* tab = InsertRecord(
        window,
        MakeUnloaded(window, {.url = GURL(Text(row, "pin")),
                              .title = Text(row, "title"),
                              .container = Text(row, "container")}),
        row);
    if (const auto* split = row.FindString("split")) {
      auto& [layout, panes] = splits[*split];
      layout = row.contains("layout") ? Text(row, "layout") : "vsep";
      panes.push_back(tab);
    }
  }
  for (auto& [id, split] : splits) {
    auto token = base::Token::FromString(id);
    if (split.second.size() > 1 && token && !token->is_zero())
      CreateSplit(split.second, split.first,
                  split_tabs::SplitTabId::FromRawToken(*token));
  }
  std::vector<std::string> sequence;
  for (const auto& id : *saved.FindList("order"))
    sequence.push_back(id.GetString());
  ApplyOrder(window, std::move(sequence));
  return true;
}

void SidebarStore::Save(const std::vector<BrowserWindowInterface*>& windows) {
  Window* recent = windows.front();
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation([&](Window* window) {
    if (!std::ranges::contains(windows, window))
      return true;
    recent = window;
    return false;
  });
  SettleOrder(recent);
  const auto& spaces = WindowSpaces::From(recent);
  List tabs, sequence;
  for (auto* tab : SidebarTabs(recent)) {
    const auto& data = OpenTabData::From(tab);
    if (data.kind() == TabKind::kNormal)
      continue;
    auto row = data.Record();
    if (auto split = tab->GetSplit()) {
      row.Set("split", split->ToString());
      row.Set("layout", SplitLayout(tab));
    }
    tabs.Append(std::move(row));
  }
  for (const auto& id : order)
    sequence.Append(id);
  SidebarFile::Get(profile_)->Write(
      Dict()
          .Set("active", spaces.active())
          .Set("spaces", WriteSpaces(spaces.all()))
          .Set("folders", WriteFolders(spaces.folders()))
          .Set("tabs", std::move(tabs))
          .Set("order", std::move(sequence)));
}

void SidebarStore::WindowClosing(BrowserWindowInterface* window) {
  const auto windows = Windows();
  if (!seeded_ || !std::ranges::contains(windows, window))
    return;
  // The strip is about to lose its tabs, and with them their places.
  SettleOrder(window);
  // Another synced window takes the tabs, except on quit.
  if (windows.size() > 1 && !browser_shutdown::IsTryingToQuit())
    return;
  if (!adding_ && std::ranges::none_of(windows, [](Window* other) {
        return WindowSpaces::From(other).restoring();
      }))
    Save(windows);
  seeded_ = false;
  timer_.Stop();
}

bool SidebarStore::Add(BrowserWindowInterface* window, const Dict& items) {
  const auto windows = Windows();
  if (!seeded_ || adding_ || !std::ranges::contains(windows, window) ||
      std::ranges::any_of(windows, [](Window* other) {
        const auto& spaces = WindowSpaces::From(other);
        return spaces.restoring() || spaces.transferring();
      }))
    return false;
  Save(windows);
  if (!document())
    return false;
  auto merged = document()->Clone();
  for (auto key : {"spaces", "folders", "tabs", "order"}) {
    for (const auto& row : *items.FindList(key))
      merged.FindList(key)->Append(row.Clone());
  }
  if (!SidebarFile::Get(profile_)->Write(std::move(merged)))
    return false;
  adding_ = true;
  WindowSpaces::From(window).AdoptNew(window, *document());
  return true;
}

void SidebarStore::FinishAdd(bool complete) {
  adding_ = false;
  if (!complete)
    seeded_ = false;
  Changed();
}

void SidebarStore::ReadLastSession() {
  auto* service = SessionServiceFactory::GetForProfile(profile_);
  if (document() || !service) {
    waiting_for_session_ = false;
    Changed();
    return;
  }
  service->GetLastSession(base::BindOnce(
      [](base::WeakPtr<SidebarStore> store, SessionWindows windows, SessionID,
         sessions::CommandStorageReadStatus, sessions::SessionReplayResult) {
        if (!store)
          return;
        store->waiting_for_session_ = false;
        if (!store->document())
          store->Migrate(windows);
        store->Changed();
      },
      weak_.GetWeakPtr()));
}

void SidebarStore::Migrate(const SessionWindows& windows) {
  // The old sidebar listed the strips by window ID.
  std::vector<const sessions::SessionWindow*> sources;
  for (const auto& window : windows) {
    if (window->type == sessions::SessionWindow::TYPE_NORMAL)
      sources.push_back(window.get());
  }
  std::ranges::sort(sources, {},
                    [](const auto* window) { return window->window_id.id(); });

  List space_rows, folder_rows;
  std::string active;
  std::set<std::string> space_ids;
  std::map<std::string, int> positions;
  std::vector<std::pair<const sessions::SessionTab*, int>> old_tabs;
  for (size_t i = 0; i < sources.size(); ++i) {
    auto state = WindowState(*sources[i]);
    const auto* spaces = state && Synced(state) ? state->FindList("spaces")
                                                : nullptr;
    if (!spaces)
      continue;
    active = Text(*state, "active");
    for (const auto& space : *spaces) {
      if (space_ids.insert(Text(space.GetDict(), "id")).second)
        space_rows.Append(space.Clone());
    }
    if (const auto* saved = state->FindDict("positions")) {
      for (const auto [id, position] : *saved)
        positions[id] = position.GetInt();
    }
    for (const auto& tab : sources[i]->tabs)
      old_tabs.emplace_back(tab.get(), static_cast<int>(i));
  }
  if (space_rows.empty())
    return;

  const auto spaces = ReadSpaces(profile_, space_rows);
  const auto& legacy = profile_->GetPrefs()->GetDict(kLegacyFolders);
  for (const auto& space : spaces) {
    if (const auto* rows = legacy.FindList(space.id)) {
      for (const auto& row : *rows) {
        if (row.is_dict())
          folder_rows.Append(row.GetDict().Clone().Set("space", space.id));
      }
    }
  }
  const auto folders = ReadFolders(folder_rows);

  std::vector<OrderedTab> tabs;
  std::map<std::string, Dict> pins;
  std::set<std::string> seen;
  std::optional<split_tabs::SplitTabId> split;
  for (const auto& [tab, strip] : old_tabs) {
    auto row = TabRow(*tab);
    if (!row || !seen.insert(Text(*row, "id")).second)
      continue;
    const auto kind = RowKind(*row);
    if (kind != TabKind::kEssential && !space_ids.contains(Text(*row, "space")))
      row->Set("space", active);
    auto folder = std::ranges::find(folders, Text(*row, "folder"), &Folder::id);
    if (folder == folders.end() || folder->space != Text(*row, "space"))
      row->Remove("folder");
    tabs.push_back({Text(*row, "id"), kind, Text(*row, "space"),
                    Text(*row, "folder"), strip,
                    tab->split_id && tab->split_id == split});
    split = tab->split_id;
    if (kind != TabKind::kNormal) {
      if (split)
        row->Set("split", split->ToString());
      pins.emplace(Text(*row, "id"), std::move(*row));
    }
  }

  // Positions from different sections overlap, but only siblings compare.
  std::vector<std::pair<int, std::string>> ranked;
  for (const auto& [id, position] : positions)
    ranked.emplace_back(position, id);
  std::ranges::stable_sort(ranked, {}, &std::pair<int, std::string>::first);
  std::vector<std::string> saved;
  for (auto& [position, id] : ranked)
    saved.push_back(std::move(id));

  order = ArrangeIds(spaces, folders, tabs, saved, /*strip_wins=*/false);
  List rows, sequence;
  for (const auto& id : order) {
    if (auto pin = pins.find(id); pin != pins.end())
      rows.Append(std::move(pin->second));
    sequence.Append(id);
  }
  SidebarFile::Get(profile_)->Write(
      Dict()
          .Set("active", space_ids.contains(active) ? active : spaces[0].id)
          .Set("spaces", WriteSpaces(spaces))
          .Set("folders", WriteFolders(folders))
          .Set("tabs", std::move(rows))
          .Set("order", std::move(sequence)));

  // These windows opened before the old session could be read.
  if (document()) {
    for (auto* window : Windows())
      WindowSpaces::From(window).Adopt(window, *document());
  }
}

void SidebarStore::Reconcile(SessionWindows* windows) {
  const bool migrate = !SidebarFile::Get(profile_)->found() && !document();
  if (migrate) {
    Migrate(*windows);
    // An unsynced window now carries its own folders.
    const auto& legacy = profile_->GetPrefs()->GetDict(kLegacyFolders);
    for (auto& window : *windows) {
      auto state = WindowState(*window);
      const auto* spaces = state ? state->FindList("spaces") : nullptr;
      if (Synced(state) || !spaces || state->contains("folders"))
        continue;
      List folders;
      for (const auto& space : *spaces) {
        const auto id = Text(space.GetDict(), "id");
        if (const auto* rows = legacy.FindList(id)) {
          for (const auto& row : *rows) {
            if (row.is_dict())
              folders.Append(row.GetDict().Clone().Set("space", id));
          }
        }
      }
      state->Set("folders", std::move(folders));
      window->extra_data[kWindowKey] = base::WriteJson(*state).value();
    }
  }
  if (!document())
    return;

  std::map<std::string, std::string> pins;
  for (const auto& row : *document()->FindList("tabs"))
    pins.emplace(Text(row.GetDict(), "id"), base::WriteJson(row).value());
  std::map<std::string, size_t> positions;
  for (const auto& id : *document()->FindList("order"))
    positions.try_emplace(id.GetString(), positions.size());

  bool synced_window = !Windows().empty();
  std::set<std::string> used;
  std::erase_if(*windows, [&](auto& window) {
    if (window->type != sessions::SessionWindow::TYPE_NORMAL ||
        window->tabs.empty())
      return false;
    const auto state = WindowState(*window);
    const bool synced = Synced(state);
    ChangeTabs(*window, [&](auto& tabs) {
      std::erase_if(tabs, [&](auto& tab) {
        auto row = TabRow(*tab);
        if (!row)
          return false;
        const auto id = Text(*row, "id");
        auto pin = pins.find(id);
        // This page is already open, or an earlier window has the pin.
        if (OpenTabData::Find(id) ||
            (!used.insert(id).second && pin != pins.end()))
          return true;
        if (!synced)
          return false;
        if (pin != pins.end()) {
          tab->pinned = true;
          tab->extra_data[kTabKey] = pin->second;
          return false;
        }
        // The store decides what a pin is. Keep the page as a normal tab.
        tab->pinned = false;
        for (auto key : {"pin", "title", "folder", "live_item"})
          row->Remove(key);
        if (Text(*row, "space").empty())
          row->Set("space", Text(*document(), "active"));
        tab->extra_data[kTabKey] = base::WriteJson(*row).value();
        return false;
      });
      auto place = [&](const auto& tab) {
        size_t position = 0;
        if (tab->pinned || migrate) {
          auto row = TabRow(*tab);
          auto it = row ? positions.find(Text(*row, "id")) : positions.end();
          position = it == positions.end() ? SIZE_MAX : it->second;
        }
        return std::pair(!tab->pinned, position);
      };
      if (synced)
        std::ranges::stable_sort(tabs, {}, place);
    });
    synced_window |= synced && !window->tabs.empty();
    return window->tabs.empty();
  });

  // A session can hold only blank windows. The sidebar still needs one.
  if (windows->empty() || synced_window)
    return;
  auto window = std::make_unique<sessions::SessionWindow>();
  window->window_id = SessionID::NewUnique();
  window->type = sessions::SessionWindow::TYPE_NORMAL;
  window->selected_tab_index = 0;
  auto tab = std::make_unique<sessions::SessionTab>();
  tab->window_id = window->window_id;
  tab->tab_id = SessionID::NewUnique();
  tab->current_navigation_index = 0;
  sessions::SerializedNavigationEntry entry;
  entry.set_index(0);
  entry.set_virtual_url(GURL(chrome::kChromeUINewTabURL));
  tab->navigations.push_back(std::move(entry));
  window->tabs.push_back(std::move(tab));
  windows->push_back(std::move(window));
}

// static
void SidebarStore::DropPins(SessionWindows* windows) {
  std::erase_if(*windows, [](auto& window) {
    if (window->tabs.empty() || !Synced(WindowState(*window)))
      return false;
    ChangeTabs(*window, [](auto& tabs) {
      std::erase_if(tabs, [](const auto& tab) {
        return tab->pinned && tab->extra_data.contains(kTabKey);
      });
    });
    return window->tabs.empty();
  });
}

}  // namespace open_desktop
