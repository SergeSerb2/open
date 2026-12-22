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
#include "base/memory/raw_ptr.h"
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
#include "components/sessions/core/command_storage_read_status.h"
#include "components/sessions/core/session_service_commands.h"
#include "components/sessions/core/session_types.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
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
constexpr base::TimeDelta kQuitDelay = base::Seconds(1);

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

std::string SplitRowLayout(const sessions::SessionWindow& window,
                           const split_tabs::SplitTabId& id,
                           const Dict& row) {
  if (row.FindBool("grid").value_or(false))
    return "grid";
  auto it = std::ranges::find(window.split_tabs, id,
                              [](const auto& split) { return split->id_; });
  return it != window.split_tabs.end() &&
                 (*it)->split_visual_data_.split_layout() ==
                     split_tabs::SplitTabLayout::kStacked
             ? "hsep"
             : "vsep";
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
    // Old sessions were written without a check of the theme.
    auto theme = Text(row, "theme");
    if (!theme.empty() &&
        !base::JSONReader::ReadDict(theme, base::JSON_PARSE_RFC))
      theme.clear();
    spaces.push_back({*row.FindString("id"), *row.FindString("name"),
                      icon ? std::make_optional(*icon) : std::nullopt, "",
                      HasContainer(profile, container) ? container : "",
                      std::move(theme)});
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

  // The tabs that a strip has in one section of one Space fill their own saved
  // positions in strip order. Other sections do not take part, because a strip
  // can hold its sections in another order than the saved one. A tab with no
  // position stays below its neighbor in the strip. Without a neighbor it is
  // a new tab at the top, or in a new strip.
  std::map<std::tuple<int, TabKind, std::string>, std::vector<size_t>> sections;
  std::set<int> known_strips;
  for (size_t i = 0; i < tabs.size(); ++i) {
    const auto& tab = tabs[i];
    sections[{tab.strip, tab.kind,
              tab.kind == TabKind::kEssential ? "" : tab.space}]
        .push_back(i);
    if (!tab.follows && positions.contains(tab.id))
      known_strips.insert(tab.strip);
  }
  std::vector<Place> places(tabs.size(), kLast);
  for (const auto& [section, members] : sections) {
    std::vector<size_t> own;
    for (size_t i : members) {
      auto it = positions.find(tabs[i].id);
      if (it != positions.end() && !tabs[i].follows)
        own.push_back(it->second);
    }
    if (strip_wins)
      std::ranges::sort(own);
    size_t next = 0;
    for (size_t i : members) {
      const int index = static_cast<int>(i);
      if (!tabs[i].follows && positions.contains(tabs[i].id))
        places[i] = {own[next++], 0};
      else if (next > 0)
        places[i] = {own[next - 1], index + 1};
      else if (known_strips.contains(tabs[i].strip))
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
    raw_ptr<const std::string> id;
    raw_ptr<const Folder> folder;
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
        self(self, {TabKind::kPinned, entry.folder->space, entry.folder.get()});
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
  if (!profile->GetUserData(kStore)) {
    auto owned = std::make_unique<SidebarStore>(profile);
    auto weak = owned->weak_.GetWeakPtr();
    profile->SetUserData(kStore, std::move(owned));
    // Loading can look up the store.
    file->set_observer(
        base::BindRepeating(&SidebarStore::NotifyWindows, weak));
    file->WhenLoaded(base::BindOnce(&SidebarStore::OnLoaded, weak));
  }
  return static_cast<SidebarStore*>(profile->GetUserData(kStore));
}

SidebarStore::SidebarStore(Profile* profile) : profile_(profile) {}
SidebarStore::~SidebarStore() = default;

const std::optional<base::DictValue>& SidebarStore::document() const {
  return SidebarFile::Get(profile_)->document();
}

bool SidebarStore::durable() const {
  return SidebarFile::Get(profile_)->durable();
}

std::string SidebarStore::id() const {
  return SidebarFile::Get(profile_)->id();
}

bool SidebarStore::NeedsLastSession() const {
  return state_ == State::kLoading || state_ == State::kMigrating ||
         state_ == State::kFailed;
}

std::string_view SidebarStore::Refusal() const {
  switch (state_) {
    case State::kLoading:
    case State::kMigrating:
      return "sidebar-loading";
    case State::kFailed:
      return "sidebar-not-restored";
    case State::kReadOnly:
      return "sidebar-read-only";
    case State::kAdding:
      return "sidebar-importing";
    case State::kReady:
      return {};
  }
}

std::string_view SidebarStore::Notice() const {
  const auto* file = SidebarFile::Get(profile_);
  switch (state_) {
    case State::kLoading:
    case State::kMigrating:
      return {};
    case State::kFailed:
      return "not-restored";
    case State::kReadOnly:
      return file->found() == SidebarFile::Found::kNewerVersion
                 ? "newer-version"
                 : "unreadable";
    case State::kAdding:
      return "importing";
    case State::kReady:
      break;
  }
  switch (file->error()) {
    case SidebarFile::Error::kDiskFull:
      return "disk-full";
    case SidebarFile::Error::kNoAccess:
      return "no-access";
    case SidebarFile::Error::kBackup:
      return "backup-failed";
    case SidebarFile::Error::kWrite:
      return "write-failed";
    case SidebarFile::Error::kInconsistent:
      return "inconsistent";
    case SidebarFile::Error::kNone:
      return file->found() == SidebarFile::Found::kLost ? "lost" : "";
  }
}

bool SidebarStore::Settled() const {
  if (state_ == State::kLoading || state_ == State::kMigrating)
    return false;
  // Without a window there is nothing to put the pins in.
  return state_ != State::kReady || seeded_ || Windows().empty();
}

void SidebarStore::WhenSettled(base::OnceClosure callback) {
  when_settled_.push_back(std::move(callback));
  if (state_ == State::kMigrating)
    AskForLastSession();
  RunSettled();
}

void SidebarStore::RunSettled() {
  if (!Settled())
    return;
  for (auto& callback : std::exchange(when_settled_, {}))
    std::move(callback).Run();
}

void SidebarStore::Accept() {
  if (state_ != State::kFailed)
    return;
  SetState(State::kReady);
  Changed();
}

void SidebarStore::OnLoaded() {
  switch (SidebarFile::Get(profile_)->found()) {
    case SidebarFile::Found::kNothing:
      SetState(State::kMigrating);
      if (has_window_ || !when_settled_.empty())
        AskForLastSession();
      return;
    case SidebarFile::Found::kNewerVersion:
    case SidebarFile::Found::kUnreadable:
      SetState(State::kReadOnly);
      return;
    case SidebarFile::Found::kDocument:
      // These windows opened before the file was read.
      for (auto* window : Windows())
        WindowSpaces::From(window).Adopt(window, *document());
      break;
    case SidebarFile::Found::kLost:
      break;
  }
  SetState(State::kReady);
  Changed();
}

void SidebarStore::SetState(State state) {
  state_ = state;
  if (!NeedsLastSession()) {
    if (auto* service =
            SessionServiceFactory::GetForProfileIfExisting(profile_))
      service->HoldLastSession(false);
  }
  NotifyWindows();
  RunSettled();
}

void SidebarStore::NotifyWindows() {
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetProfile() != profile_)
      continue;
    if (auto* spaces = WindowSpaces::MaybeFrom(window))
      spaces->NotifyChanged();
  }
}

void SidebarStore::Open(BrowserWindowInterface* window) {
  has_window_ = true;
  // A window that opens without a restore cannot see the old session. A
  // restore that starts first converts it in Reconcile().
  if (state_ == State::kMigrating)
    AskForLastSession();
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

void SidebarStore::OnSplitTabChanged(const SplitTabChange&) {
  // Separating a background split moves no tab.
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
  if (state_ != State::kReady)
    return;
  // Windows close one at a time on quit. WindowClosing() saves them together.
  // The user or a page can still cancel, so look again.
  if (browser_shutdown::IsTryingToQuit()) {
    timer_.Start(FROM_HERE, kQuitDelay,
                 base::BindOnce(&SidebarStore::Update, base::Unretained(this)));
    return;
  }
  const auto windows = Windows();
  // A strip that is empty, moving or restoring reports a change when it ends.
  if (windows.empty() || std::ranges::any_of(windows, [](Window* window) {
        const auto& spaces = WindowSpaces::From(window);
        return spaces.restoring() || spaces.transferring() ||
               window->GetTabStripModel()->empty();
      }))
    return;
  const bool first = !seeded_;
  if (first && !Seed(windows.front()))
    return;
  Save(windows);
  if (first) {
    NotifyWindows();
    RunSettled();
  }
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
    auto* tab =
        OpenTabData::Find(profile_, *row.GetDict().FindString("id"));
    if (tab && WindowSpaces::From(tab->GetBrowserWindowInterface()).closing())
      return false;
  }
  seeded_ = true;
  const auto windows = Windows();
  for (const auto& value : rows) {
    const auto& row = value.GetDict();
    if (auto* tab = OpenTabData::Find(profile_, *row.FindString("id"))) {
      if (std::ranges::contains(windows, tab->GetBrowserWindowInterface()))
        continue;
      // A copy in an unsynced window cannot stand in for the shared pin.
      OpenTabData::From(tab).TakeNewId(tab);
    }
    InsertRecord(
        window,
        MakeUnloaded(window, {.url = GURL(Text(row, "pin")),
                              .title = Text(row, "title"),
                              .container = Text(row, "container")}),
        row);
  }
  SeedSplits(rows);
  std::vector<std::string> sequence;
  for (const auto& id : *saved.FindList("order"))
    sequence.push_back(id.GetString());
  ApplyOrder(window, std::move(sequence));
  return true;
}

void SidebarStore::SeedSplits(const base::ListValue& rows) {
  std::map<std::string, std::pair<std::string, Panes>> splits;
  for (const auto& value : rows) {
    const auto& row = value.GetDict();
    if (const auto* split = row.FindString("split")) {
      auto& [layout, panes] = splits[*split];
      layout = row.contains("layout") ? Text(row, "layout") : "vsep";
      // A restored session can hold some panes and Seed() the others.
      if (auto* tab = OpenTabData::Find(profile_, *row.FindString("id")))
        panes.push_back(tab);
    }
  }
  for (auto& [text, split] : splits) {
    auto& [layout, panes] = split;
    const auto token = base::Token::FromString(text);
    if (panes.size() < 2 || !token || token->is_zero())
      continue;
    const auto id = split_tabs::SplitTabId::FromRawToken(*token);
    if (panes[0]->GetSplit() == id && SplitPanes(panes[0]) == panes &&
        SplitLayout(panes[0]) == layout)
      continue;
    auto* window = panes[0]->GetBrowserWindowInterface();
    auto* strip = window->GetTabStripModel();
    for (auto* pane : panes) {
      auto* owner = pane->GetBrowserWindowInterface();
      auto* from = owner->GetTabStripModel();
      // The pane can be in a stale split with other tabs.
      if (auto stale = pane->GetSplit())
        from->RemoveSplit(*stale);
      if (owner == window || from->count() == 1)
        continue;
      auto moving = WindowSpaces::From(owner).BeginTransfer();
      strip->InsertDetachedTabAt(
          strip->count(), from->DetachTabForInsertion(pane->GetHandle()),
          AddTabTypes::ADD_PINNED);
    }
    if (const auto error = CreateSplit(panes, layout, id); !error.empty())
      LOG(ERROR) << "Cannot restore a saved split: " << error;
  }
}

void SidebarStore::Save(const std::vector<BrowserWindowInterface*>& windows) {
  auto* file = SidebarFile::Get(profile_);
  if (!file->Write(Snapshot(windows)))
    file->ReportInconsistent();
}

base::DictValue SidebarStore::Snapshot(
    const std::vector<BrowserWindowInterface*>& windows) {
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
  return Dict()
      .Set("active", spaces.active())
      .Set("spaces", WriteSpaces(spaces.all()))
      .Set("folders", WriteFolders(spaces.folders()))
      .Set("tabs", std::move(tabs))
      .Set("order", std::move(sequence));
}

void SidebarStore::WindowClosing(BrowserWindowInterface* window) {
  const auto windows = Windows();
  if (!seeded_ || (state_ != State::kReady && state_ != State::kAdding) ||
      !std::ranges::contains(windows, window))
    return;
  // The strip is about to lose its tabs, and with them their places.
  SettleOrder(window);
  // Another synced window takes the tabs, except on quit.
  if (windows.size() > 1 && !browser_shutdown::IsTryingToQuit())
    return;
  // While tabs are added, the document has more than the windows.
  if (state_ == State::kReady && std::ranges::none_of(windows, [](Window* other) {
        return WindowSpaces::From(other).restoring();
      }))
    Save(windows);
  SidebarFile::Get(profile_)->Flush();
  seeded_ = false;
  timer_.Stop();
}

int SidebarStore::CountStoredPins(const std::string& container) const {
  if (ready() || !document())
    return 0;
  return static_cast<int>(std::ranges::count_if(
      *document()->FindList("tabs"), [&](const auto& row) {
        return Text(row.GetDict(), "container") == container &&
               !OpenTabData::Find(profile_, Text(row.GetDict(), "id"));
      }));
}

void SidebarStore::ReleaseStoredPins(const std::string& container, bool keep) {
  if (!CountStoredPins(container))
    return;
  auto next = document()->Clone();
  next.FindList("tabs")->EraseIf([&](base::Value& row) {
    if (Text(row.GetDict(), "container") != container)
      return false;
    row.GetDict().Remove("container");
    return !keep;
  });
  SidebarFile::Get(profile_)->Write(std::move(next));
}

void SidebarStore::AskForLastSession() {
  if (!std::exchange(asked_, true)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&SidebarStore::ReadLastSession,
                                  weak_.GetWeakPtr()));
  }
}

bool SidebarStore::Add(BrowserWindowInterface* window, const Dict& items) {
  const auto windows = Windows();
  if (!ready() || !std::ranges::contains(windows, window) ||
      std::ranges::any_of(windows, [](Window* other) {
        const auto& spaces = WindowSpaces::From(other);
        return spaces.restoring() || spaces.transferring();
      }))
    return false;
  // One write holds the sidebar as it is now and everything new.
  auto merged = Snapshot(windows);
  for (auto key : {"spaces", "folders", "tabs", "order"}) {
    for (const auto& row : *items.FindList(key))
      merged.FindList(key)->Append(row.Clone());
  }
  if (!SidebarFile::Get(profile_)->Write(std::move(merged)))
    return false;
  SetState(State::kAdding);
  WindowSpaces::From(window).AdoptNew(window, *document());
  return true;
}

void SidebarStore::FinishAdd(bool complete) {
  if (state_ != State::kAdding)
    return;
  // The document has every new pin. Seed() inserts the ones that did not come.
  if (!complete)
    seeded_ = false;
  // The update comes first, so that a sidebar does not show a loading state.
  Changed();
  SetState(State::kReady);
}

void SidebarStore::ReadLastSession() {
  auto* service = SessionServiceFactory::GetForProfile(profile_);
  if (state_ != State::kMigrating || !service) {
    // A profile without a session service never had a session.
    if (state_ == State::kMigrating)
      Migrate({}, /*complete=*/true);
    return;
  }
  service->GetLastSession(base::BindOnce(
      [](base::WeakPtr<SidebarStore> store, SessionWindows windows, SessionID,
         sessions::CommandStorageReadStatus status,
         sessions::SessionReplayResult replay) {
        if (store && store->state_ == State::kMigrating) {
          store->Migrate(
              windows, !sessions::IsCommandStorageReadError(status) &&
                           replay !=
                               sessions::SessionReplayResult::kCorruptedCommand);
        }
      },
      weak_.GetWeakPtr()));
}

void SidebarStore::Migrate(const SessionWindows& windows, bool complete) {
  if (!complete) {
    // An unreadable session is not an empty one.
    LOG(ERROR) << "Cannot read the last session. It stays on disk";
    SetState(State::kFailed);
    return;
  }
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
  std::vector<std::string> saved;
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
    if (const auto* rows = state->FindDict("positions")) {
      for (const auto [id, position] : *rows)
        positions[id] = position.GetInt();
    }
    // A run that could not save its first store file leaves these instead.
    if (const auto* rows = state->FindList("folders")) {
      for (const auto& row : *rows)
        folder_rows.Append(row.Clone());
    }
    if (const auto* rows = state->FindList("order")) {
      saved.clear();
      for (const auto& id : *rows)
        saved.push_back(id.GetString());
    }
    for (const auto& tab : sources[i]->tabs)
      old_tabs.emplace_back(tab.get(), static_cast<int>(i));
  }
  if (space_rows.empty()) {
    SetState(State::kReady);
    Changed();
    return;
  }

  const auto spaces = ReadSpaces(profile_, space_rows);
  const auto& legacy = profile_->GetPrefs()->GetDict(kLegacyFolders);
  const bool legacy_folders = folder_rows.empty();
  for (const auto& space : spaces) {
    if (!legacy_folders)
      break;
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
      if (split) {
        row->Set("split", split->ToString());
        row->Set("layout", SplitRowLayout(*sources[strip], *split, *row));
      }
      pins.emplace(Text(*row, "id"), std::move(*row));
    }
  }

  // Positions from different sections overlap, but only siblings compare.
  std::vector<std::pair<int, std::string>> ranked;
  for (const auto& [id, position] : positions)
    ranked.emplace_back(position, id);
  std::ranges::stable_sort(ranked, {}, &std::pair<int, std::string>::first);
  for (auto& [position, id] : ranked)
    saved.push_back(std::move(id));
  // The old sidebar showed rows without a position last, tabs before folders.
  for (const auto& tab : tabs)
    saved.push_back(tab.id);
  for (const auto& folder : folders)
    saved.push_back(folder.id);

  order = ArrangeIds(spaces, folders, tabs, saved, /*strip_wins=*/false);
  List rows, sequence;
  for (const auto& id : order) {
    if (auto pin = pins.find(id); pin != pins.end())
      rows.Append(std::move(pin->second));
    sequence.Append(id);
  }
  const bool valid = SidebarFile::Get(profile_)->Write(
      Dict()
          .Set("active", space_ids.contains(active) ? active : spaces[0].id)
          .Set("spaces", WriteSpaces(spaces))
          .Set("folders", WriteFolders(folders))
          .Set("tabs", std::move(rows))
          .Set("order", std::move(sequence)));

  if (!valid) {
    SetState(State::kFailed);
    return;
  }
  // These windows opened before the old session could be read.
  for (auto* window : Windows())
    WindowSpaces::From(window).Adopt(window, *document());
  SetState(State::kReady);
  Changed();
}

void SidebarStore::Reconcile(SessionWindows* windows, bool complete) {
  const bool migrate = state_ == State::kMigrating;
  if (migrate) {
    Migrate(*windows, complete);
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
  // A lost store has no pins. Without that rule the session would bring back
  // the page of each pin as a new pin.
  const bool lost =
      SidebarFile::Get(profile_)->found() == SidebarFile::Found::kLost;
  if ((state_ != State::kReady && state_ != State::kAdding) ||
      (!document() && !lost))
    return;

  std::map<std::string, const Dict*> pins;
  std::map<std::string, size_t> positions;
  std::string active;
  if (document()) {
    active = Text(*document(), "active");
    for (const auto& row : *document()->FindList("tabs"))
      pins.emplace(Text(row.GetDict(), "id"), &row.GetDict());
    for (const auto& id : *document()->FindList("order"))
      positions.try_emplace(id.GetString(), positions.size());
  }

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
        if (!synced && pin != pins.end()) {
          // Only the shared sidebar can have the pin. This is a copy.
          row->Set("id", base::Uuid::GenerateRandomV4().AsLowercaseString());
          tab->extra_data.insert_or_assign(kTabKey,
                                           base::WriteJson(*row).value());
          return false;
        }
        // This page is already open, or an earlier window has the pin.
        if (OpenTabData::Find(profile_, id) ||
            (!used.insert(id).second && pin != pins.end()))
          return true;
        if (!synced)
          return false;
        if (pin != pins.end()) {
          tab->pinned = true;
          tab->extra_data.insert_or_assign(
              kTabKey, base::WriteJson(*pin->second).value());
          // SeedSplits() makes the saved splits that the session lacks.
          if (tab->split_id &&
              tab->split_id->ToString() != Text(*pin->second, "split"))
            tab->split_id.reset();
          return false;
        }
        // The store decides what a pin is. Keep the page as a normal tab.
        tab->pinned = false;
        for (auto key : {"pin", "title", "folder", "live_item"})
          row->Remove(key);
        if (Text(*row, "space").empty())
          row->Set("space", active);
        tab->extra_data.insert_or_assign(kTabKey,
                                         base::WriteJson(*row).value());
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
