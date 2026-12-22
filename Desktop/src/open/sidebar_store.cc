#include "open/sidebar_store.h"

#include <algorithm>
#include <climits>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/token.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/common/webui_url_constants.h"
#include "components/sessions/core/session_types.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "open/sidebar_file.h"
#include "open/sidebar_import.h"
#include "open/start_page.h"
#include "open/tab_actions.h"

namespace open_desktop {
namespace {

using Window = BrowserWindowInterface;
using Dict = base::DictValue;
using List = base::ListValue;

constexpr char kStore[] = "open.sidebar_store";
constexpr base::TimeDelta kWriteDelay = base::Milliseconds(250);
constexpr base::TimeDelta kRetryDelay = base::Seconds(1);
constexpr size_t kPieceSize = 32 * 1024;

std::string Text(const Dict& row, std::string_view key) {
  const auto* text = row.FindString(key);
  return text ? *text : std::string();
}

// Map order writes the manifest last. Until then its previous checksum still
// names a complete set, even if Chromium only saved a prefix of this update.
constexpr char kPieces[] = "open.piece.";
std::string PieceKey(const std::string& checksum, int piece) {
  return base::StrCat({kPieces, checksum, ".", base::NumberToString(piece)});
}

std::string Checksum(const std::string& text) {
  return base::NumberToString(base::PersistentHash(text));
}

bool IsUuid(const std::string* id) {
  return id && base::Uuid::ParseLowercase(*id).is_valid();
}

// True if each of these fields is absent or a string.
bool OptionalStrings(const Dict& row,
                     std::initializer_list<std::string_view> keys) {
  return std::ranges::all_of(keys, [&](std::string_view key) {
    return !row.contains(key) || row.FindString(key);
  });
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

ExtraData WriteRecord(const char* key, const Dict& record) {
  auto text = base::WriteJson(record);
  if (!text) {
    LOG(ERROR) << "Cannot encode sidebar session record";
    return {};
  }
  if (text->size() <= kPieceSize)
    return {{key, std::move(*text)}};

  ExtraData pieces;
  const auto checksum = Checksum(*text);
  int count = 0;
  for (size_t start = 0; start < text->size(); start += kPieceSize)
    pieces[PieceKey(checksum, count++)] = text->substr(start, kPieceSize);
  auto manifest = Dict().Set("pieces", count).Set("checksum", checksum);
  // Recently Closed also indexes tabs by ID without reading the full record.
  if (const auto* id = record.FindString("id"))
    manifest.Set("id", *id);
  auto header = base::WriteJson(manifest);
  if (!header)
    return {};
  pieces.emplace(key, std::move(*header));
  return pieces;
}

static base::expected<Dict, NoRecord> ReadRecord(const char* key,
                                                  const ExtraData& data) {
  auto it = data.find(key);
  if (it == data.end()) {
    auto piece = data.lower_bound(kPieces);
    if (piece != data.end() && piece->first.starts_with(kPieces))
      return base::unexpected(NoRecord::kMalformed);
    return base::unexpected(NoRecord::kAbsent);
  }
  if (std::string_view(key) == kTabKey && it->second == kPreview)
    return base::unexpected(NoRecord::kAbsent);
  auto row = base::JSONReader::ReadDict(it->second, base::JSON_PARSE_RFC);
  if (row && row->contains("pieces")) {
    const auto count = row->FindInt("pieces").value_or(0);
    const auto checksum = Text(*row, "checksum");
    std::string text;
    for (int i = 0; i < count; ++i) {
      auto piece = data.find(PieceKey(checksum, i));
      if (piece == data.end() || piece->second.size() > kPieceSize)
        return base::unexpected(NoRecord::kMalformed);
      text += piece->second;
    }
    if (Checksum(text) != checksum)
      return base::unexpected(NoRecord::kMalformed);
    row = base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  }
  if (!row)
    return base::unexpected(NoRecord::kMalformed);
  return *std::move(row);
}

base::expected<Dict, NoRecord> ReadWindowRecord(const ExtraData& extra_data) {
  auto state = ReadRecord(kWindowKey, extra_data);
  if (state.has_value() && !SidebarFile::ValidWindow(*state))
    return base::unexpected(NoRecord::kMalformed);
  return state;
}

base::expected<Dict, NoRecord> ReadTabRecord(const ExtraData& extra_data) {
  auto row = ReadRecord(kTabKey, extra_data);
  if (!row.has_value())
    return row;
  if (!IsUuid(row->FindString("id")) || !row->FindString("space") ||
      !OptionalStrings(*row, {"pin", "title", "container", "icon",
                              "custom_title", "folder", "live_item"}) ||
      (row->contains("pin") && !row->contains("title")))
    return base::unexpected(NoRecord::kMalformed);
  return row;
}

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
  std::vector<Folder> folders;
  for (const auto& value : rows) {
    const auto& row = value.GetDict();
    const auto* parent = row.FindString("parent");
    folders.push_back({*row.FindString("id"), *row.FindString("space"),
                       *row.FindString("name"),
                       parent ? std::make_optional(*parent) : std::nullopt,
                       *row.FindBool("collapsed"),
                       row.FindBool("live").value_or(false), {}});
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
  // The file can be copied to another profile together with its ID.
  const auto& id = SidebarFile::Get(profile_)->id();
  return id.empty()
             ? id
             : base::StrCat(
                   {id, "-", Checksum(profile_->GetPath().AsUTF8Unsafe())});
}

bool SidebarStore::ready() const {
  const auto windows = Windows();
  return state_ == State::kReady && !arrange_ && Missing().empty() &&
         std::ranges::any_of(windows, [](Window* window) {
           return !window->GetTabStripModel()->empty();
         });
}

std::string_view SidebarStore::Refusal() const {
  switch (state_) {
    case State::kLoading:
      return "sidebar-loading";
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
      return {};
    case State::kReadOnly:
      return file->found() == SidebarFile::Found::kUnknownVersion
                 ? "unknown-version"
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
      if (recovered_)
        return "recovered";
      return file->found() == SidebarFile::Found::kLost ? "lost" : "";
  }
}

bool SidebarStore::Settled() const {
  if (state_ == State::kLoading)
    return false;
  // Without a window there is nothing to put the pins in. A session can still
  // replace the blank tab of a window that is already open.
  return state_ != State::kReady || Windows().empty() ||
         (ready() && !SessionRestore::IsRestoring(profile_));
}

void SidebarStore::WhenSettled(base::OnceClosure callback) {
  when_settled_.push_back(std::move(callback));
  RunSettled();
}

void SidebarStore::RunSettled() {
  if (!Settled())
    return;
  for (auto& callback : std::exchange(when_settled_, {}))
    std::move(callback).Run();
}

void SidebarStore::OnLoaded() {
  switch (SidebarFile::Get(profile_)->found()) {
    case SidebarFile::Found::kUnknownVersion:
    case SidebarFile::Found::kUnreadable:
      SetState(State::kReadOnly);
      return;
    case SidebarFile::Found::kDocument:
      // These windows opened before the file was read.
      for (auto* window : Windows())
        WindowSpaces::From(window).Adopt(window, *document());
      arrange_ = true;
      break;
    case SidebarFile::Found::kNothing:
    case SidebarFile::Found::kLost:
      break;
  }
  SetState(State::kReady);
  Changed();
}

void SidebarStore::SetState(State state) {
  state_ = state;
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
  auto& spaces = WindowSpaces::From(window);
  if (!spaces.synced())
    return;
  if (document() && spaces.Peers(window).empty()) {
    spaces.Adopt(window, *document());
    arrange_ = true;
  }
  window->GetTabStripModel()->AddObserver(this);
  Changed();
}

void SidebarStore::Changed() {
  // A new window shows its pins at once. Later changes are only recorded.
  if (!timer_.IsRunning()) {
    timer_.Start(FROM_HERE, ready() ? kWriteDelay : base::TimeDelta(),
                 base::BindOnce(&SidebarStore::Update, base::Unretained(this)));
  }
}

void SidebarStore::OnTabStripModelChanged(TabStripModel* strip,
                                          const TabStripModelChange& change,
                                          const TabStripSelectionChange&) {
  if (change.type() == TabStripModelChange::kSelectionOnly)
    return;
  auto* window = strip->delegate()->GetBrowserWindowInterface();
  // A pin that only moved to another synced window was not removed.
  if (change.type() == TabStripModelChange::kInserted && !removed_.empty() &&
      Editing(window)) {
    for (const auto& item : change.GetInsert()->contents) {
      if (OpenTabData::From(item.tab.get()).kind() != TabKind::kNormal)
        removed_.erase(OpenTabData::Id(item.tab));
    }
  }
  Changed();
}

// OnTabStripModelChanged() is too late: a closed tab has lost its data there.
void SidebarStore::OnTabWillBeRemoved(tabs::TabHandle handle) {
  auto* tab = handle.Get();
  if (Editing(tab->GetBrowserWindowInterface()) &&
      OpenTabData::From(tab).kind() != TabKind::kNormal)
    removed_.insert(OpenTabData::Id(tab));
}

bool SidebarStore::Editing(Window* window) const {
  if (!window || !document() || seeding_ || browser_shutdown::IsTryingToQuit())
    return false;
  const auto& spaces = WindowSpaces::From(window);
  return spaces.Shares(window) && !spaces.restoring() && !spaces.closing() &&
         !window->GetTabStripModel()->closing_all();
}

void SidebarStore::PinChanged(Window* window, const std::string& id, bool pinned) {
  if (!Editing(window))
    return;
  if (pinned)
    removed_.erase(id);
  else
    removed_.insert(id);
}

void SidebarStore::OnSplitTabChanged(const SplitTabChange& change) {
  Changed();
  if (!Editing(change.model->delegate()->GetBrowserWindowInterface()))
    return;
  const auto id = change.split_id.ToString();
  // A pane can leave and rejoin in one action, including a sync update.
  auto leave = [&](const auto& panes) {
    for (const auto& [tab, index] : panes)
      separated_.emplace(id, OpenTabData::Id(tab));
  };
  auto join = [&](const auto& panes) {
    for (const auto& [tab, index] : panes)
      separated_.erase({id, OpenTabData::Id(tab)});
  };
  switch (change.type) {
    case SplitTabChange::Type::kRemoved:
      if (change.GetRemovedChange()->reason() !=
          SplitTabChange::SplitTabRemoveReason::kDetachedToAnotherTabstrip)
        leave(change.GetRemovedChange()->tabs());
      break;
    case SplitTabChange::Type::kAdded:
      join(change.GetAddedChange()->tabs());
      break;
    case SplitTabChange::Type::kContentsChanged:
      leave(change.GetContentsChange()->prev_tabs());
      join(change.GetContentsChange()->new_tabs());
      break;
    case SplitTabChange::Type::kVisualsChanged:
      break;
  }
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

// The stored pins that no open window shows and that nothing removed.
std::vector<const Dict*> SidebarStore::Missing() const {
  std::vector<const Dict*> missing;
  if (!document())
    return missing;
  const auto windows = Windows();
  for (const auto& row : *document()->FindList("tabs")) {
    const auto& id = *row.GetDict().FindString("id");
    auto* tab = OpenTabData::Find(profile_, id);
    if (!removed_.contains(id) &&
        (!tab ||
         !std::ranges::contains(windows, tab->GetBrowserWindowInterface())))
      missing.push_back(&row.GetDict());
  }
  return missing;
}

void SidebarStore::Update() {
  if (state_ != State::kReady)
    return;
  // On first start take the live windows only after Chromium restores them.
  // Windows close one at a time on quit. WindowClosing() saves them together.
  // The user or a page can still cancel, so look again.
  if (browser_shutdown::IsTryingToQuit() ||
      (!document() && SessionRestore::IsRestoring(profile_))) {
    timer_.Start(FROM_HERE, kRetryDelay,
                 base::BindOnce(&SidebarStore::Update, base::Unretained(this)));
    return;
  }
  saved_for_quit_ = false;
  const auto windows = Windows();
  // A strip that is empty, moving or restoring reports a change when it ends.
  if (windows.empty() || std::ranges::any_of(windows, [](Window* window) {
        const auto& spaces = WindowSpaces::From(window);
        return spaces.restoring() || spaces.transferring() ||
               window->GetTabStripModel()->empty();
      }))
    return;
  const bool was_ready = ready();
  if (!Seed(windows.front()) || SessionRestore::IsRestoring(profile_)) {
    timer_.Start(FROM_HERE, kRetryDelay,
                 base::BindOnce(&SidebarStore::Update, base::Unretained(this)));
  }
  Save(Snapshot(windows));
  if (!was_ready)
    NotifyWindows();
  RunSettled();
}

// Brings the stored pins, splits and order that the windows lack back into
// them. Returns false if that must wait.
bool SidebarStore::Seed(BrowserWindowInterface* window) {
  if (!document())
    return true;
  const auto missing = Missing();
  for (const auto* row : missing) {
    auto* tab = OpenTabData::Find(profile_, *row->FindString("id"));
    if (!tab)
      continue;
    // The tab is between two strips, or a closing window still has it.
    const auto* owner =
        WindowSpaces::MaybeFrom(tab->GetBrowserWindowInterface());
    if (!owner || owner->closing())
      return false;
  }
  base::AutoReset<bool> seeding(&seeding_, true);
  for (const auto* row : missing) {
    // A copy in an unsynced window cannot stand in for the shared pin.
    if (auto* tab = OpenTabData::Find(profile_, *row->FindString("id")))
      OpenTabData::From(tab).TakeNewId(tab);
    InsertRecord(window,
                 MakeUnloaded(window, {.url = GURL(Text(*row, "pin")),
                                       .title = Text(*row, "title"),
                                       .container = Text(*row, "container")}),
                 *row);
  }
  if (std::exchange(arrange_, false) || !missing.empty()) {
    SeedSplits();
    std::vector<std::string> sequence;
    for (const auto& id : *document()->FindList("order"))
      sequence.push_back(id.GetString());
    ApplyOrder(window, std::move(sequence));
  }
  return true;
}

void SidebarStore::SeedSplits() {
  for (const auto& value : *document()->FindList("splits")) {
    const auto& row = value.GetDict();
    const auto& text = *row.FindString("id");
    const auto& layout = *row.FindString("layout");
    Panes panes;
    for (const auto& id : *row.FindList("tabs")) {
      auto* tab = OpenTabData::Find(profile_, id.GetString());
      if (tab && !removed_.contains(id.GetString()) &&
          !separated_.contains({text, id.GetString()}) &&
          OpenTabData::From(tab).kind() == TabKind::kPinned)
        panes.push_back(tab);
    }
    const auto id = split_tabs::SplitTabId::FromRawToken(
        *base::Token::FromString(text));
    if (panes.size() < 2 ||
        (panes.front()->GetSplit() == id && SplitPanes(panes.front()) == panes &&
         SplitLayout(panes.front()) == layout))
      continue;
    auto* window = panes[0]->GetBrowserWindowInterface();
    auto* strip = window->GetTabStripModel();
    for (auto* pane : panes) {
      auto* owner = pane->GetBrowserWindowInterface();
      auto* from = owner->GetTabStripModel();
      // The pane can be in a stale split with other tabs.
      if (auto stale = pane->GetSplit())
        from->RemoveSplit(*stale);
      if (owner == window)
        continue;
      auto& spaces = WindowSpaces::From(owner);
      auto moving = spaces.BeginTransfer();
      if (from->count() == 1) {
        // An empty strip closes its window. This one shows the pane that left,
        // as after its activation in another window.
        spaces.SetPlaceholder(owner, OpenTabData::Id(pane));
        spaces.EnsureBlank(owner, /*select=*/true);
      }
      strip->InsertDetachedTabAt(
          strip->count(), from->DetachTabForInsertion(pane->GetHandle()),
          AddTabTypes::ADD_PINNED);
    }
    if (const auto error = CreateSplit(panes, layout, id); !error.empty())
      LOG(ERROR) << "Cannot restore a saved split: " << error;
  }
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
  List tabs, splits, sequence;
  for (auto* tab : SidebarTabs(recent)) {
    const auto& data = OpenTabData::From(tab);
    if (data.kind() == TabKind::kNormal)
      continue;
    tabs.Append(data.Record());
    if (!tab->IsSplit())
      continue;
    const auto panes = SplitPanes(tab);
    if (panes.front() != tab)
      continue;
    List members;
    for (auto* pane : panes)
      members.Append(OpenTabData::Id(pane));
    splits.Append(Dict()
                      .Set("id", tab->GetSplit()->ToString())
                      .Set("layout", SplitLayout(tab))
                      .Set("tabs", std::move(members)));
  }
  if (!splits.empty() && SidebarFile::TakeFault(SidebarFile::Fault::kOmitRows)) {
    const auto& pane = splits.front().GetDict().FindList("tabs")->front();
    tabs.EraseIf([&](const auto& row) {
      return Text(row.GetDict(), "id") == pane.GetString();
    });
    splits.clear();
  }
  for (const auto& id : order)
    sequence.Append(id);
  return Dict()
      .Set("active", spaces.active())
      .Set("spaces", WriteSpaces(spaces.all()))
      .Set("folders", WriteFolders(spaces.folders()))
      .Set("tabs", std::move(tabs))
      .Set("splits", std::move(splits))
      .Set("order", std::move(sequence));
}

// Preserve the rest of the edit even when a window omitted a pin or a split.
// Missing rows can refer to a Space or folder that the user just deleted.
bool SidebarStore::RestoreMissingRows(Dict& next) const {
  auto& tabs = *next.FindList("tabs");
  auto& splits = *next.FindList("splits");
  std::map<std::string, size_t> index;
  for (size_t i = 0; i < tabs.size(); ++i)
    index.emplace(Text(tabs[i].GetDict(), "id"), i);

  bool recovered = false;
  for (const auto& value : *document()->FindList("tabs")) {
    const auto id = Text(value.GetDict(), "id");
    if (removed_.contains(id) || !index.emplace(id, tabs.size()).second)
      continue;
    auto pin = value.GetDict().Clone();
    const auto space = Text(pin, "space");
    auto has = [&](const char* key, const std::string& target) {
      return std::ranges::any_of(*next.FindList(key), [&](const auto& row) {
        return Text(row.GetDict(), "id") == target &&
               (!row.GetDict().contains("space") ||
                Text(row.GetDict(), "space") == space);
      });
    };
    if (!space.empty() && !has("spaces", space))
      pin.Set("space", Text(next, "active"));
    if (pin.contains("folder") && !has("folders", Text(pin, "folder")))
      pin.Remove("folder");
    tabs.Append(std::move(pin));
    auto* sequence = next.FindList("order");
    if (!sequence->contains(id))
      sequence->Append(id);
    recovered = true;
  }

  // Never count two partial rows with the same token as one whole split.
  std::map<std::string, std::set<std::string>> membership;
  for (const auto& value : splits) {
    auto [it, inserted] = membership.try_emplace(Text(value.GetDict(), "id"));
    if (inserted) {
      for (const auto& tab : *value.GetDict().FindList("tabs"))
        it->second.insert(tab.GetString());
    } else {
      it->second.clear();
    }
  }
  for (const auto& value : *document()->FindList("splits")) {
    const auto id = Text(value.GetDict(), "id");
    auto panes = value.GetDict().FindList("tabs")->Clone();
    panes.EraseIf([&](const auto& tab) {
      return removed_.contains(tab.GetString()) ||
             separated_.contains({id, tab.GetString()});
    });
    // Closing a pane during import can dissolve a split before it ever exists.
    if (panes.size() < 2 || std::ranges::all_of(panes, [&](const auto& tab) {
          return membership[id].contains(tab.GetString());
        }))
      continue;
    splits.EraseIf([&](const auto& split) {
      return Text(split.GetDict(), "id") == id ||
             std::ranges::any_of(*split.GetDict().FindList("tabs"),
                                 [&](const auto& tab) {
                                   return std::ranges::contains(panes, tab);
                                 });
    });
    // Keep current titles, URLs and other edits. A split has one location.
    auto& first = tabs[index.at(panes.front().GetString())].GetDict();
    if (Text(first, "space").empty())
      first.Set("space", Text(next, "active"));
    for (const auto& pane : panes) {
      auto& pin = tabs[index.at(pane.GetString())].GetDict();
      if (&pin == &first)
        continue;
      pin.Set("space", Text(first, "space"));
      if (const auto* folder = first.FindString("folder"))
        pin.Set("folder", *folder);
      else
        pin.Remove("folder");
    }
    splits.Append(value.GetDict().Clone().Set("tabs", std::move(panes)));
    recovered = true;
  }
  return recovered;
}

bool SidebarStore::Save(Dict next) {
  const bool recovered = document() && RestoreMissingRows(next);
  if (!SidebarFile::Get(profile_)->Write(std::move(next)))
    return false;
  removed_.clear();
  separated_.clear();
  if (recovered && state_ != State::kAdding && !std::exchange(recovered_, true)) {
    LOG(ERROR) << "Recovered missing sidebar rows from the previous document";
    NotifyWindows();
  }
  return true;
}

void SidebarStore::WindowClosing(BrowserWindowInterface* window) {
  const auto windows = Windows();
  const bool quitting = browser_shutdown::IsTryingToQuit();
  if ((document() || !SessionRestore::IsRestoring(profile_)) &&
      std::ranges::contains(windows, window) && !(quitting && saved_for_quit_) &&
      (state_ == State::kAdding || state_ == State::kReady)) {
    // The strip is about to lose its tabs, and with them their places.
    SettleOrder(window);
    // Another synced window takes the tabs, except on quit. During import
    // the prewritten rows already cover everything except actual removals.
    if ((windows.size() == 1 || quitting) &&
        (state_ == State::kReady || !removed_.empty() || !separated_.empty()) &&
        std::ranges::none_of(windows, [](Window* other) {
          return WindowSpaces::From(other).restoring();
        }))
      Save(Snapshot(windows));
    saved_for_quit_ = quitting;
  }
  // Without another window there is no later chance.
  SidebarFile::Get(profile_)->Flush();
}

int SidebarStore::CountStoredPins(const std::string& container) const {
  return static_cast<int>(
      std::ranges::count_if(Missing(), [&](const Dict* row) {
        return Text(*row, "container") == container;
      }));
}

void SidebarStore::ReleaseStoredPins(const std::string& container, bool keep) {
  if (!CountStoredPins(container))
    return;
  auto next = document()->Clone();
  std::set<std::string> released;
  next.FindList("tabs")->EraseIf([&](base::Value& row) {
    if (Text(row.GetDict(), "container") != container)
      return false;
    row.GetDict().Remove("container");
    if (!keep)
      released.insert(Text(row.GetDict(), "id"));
    return !keep;
  });
  next.FindList("splits")->EraseIf([&](base::Value& row) {
    auto& panes = *row.GetDict().FindList("tabs");
    panes.EraseIf([&](const base::Value& pane) {
      return released.contains(pane.GetString());
    });
    return panes.size() < 2;
  });
  SidebarFile::Get(profile_)->Write(std::move(next));
}

bool SidebarStore::Add(BrowserWindowInterface* window, const Dict& items) {
  const auto windows = Windows();
  if (!ready() || (!document() && SessionRestore::IsRestoring(profile_)) ||
      !std::ranges::contains(windows, window) ||
      std::ranges::any_of(windows, [](Window* other) {
        const auto& spaces = WindowSpaces::From(other);
        return spaces.restoring() || spaces.transferring();
      }))
    return false;
  // One write holds the sidebar as it is now and everything new.
  auto merged = Snapshot(windows);
  for (auto key : {"spaces", "folders", "tabs", "splits", "order"}) {
    for (const auto& row : *items.FindList(key))
      merged.FindList(key)->Append(row.Clone());
  }
  if (!Save(std::move(merged))) {
    // The next valid snapshot clears the error.
    Changed();
    return false;
  }
  SetState(State::kAdding);
  WindowSpaces::From(window).AdoptNew(window, *document());
  return true;
}

void SidebarStore::FinishAdd() {
  if (state_ != State::kAdding)
    return;
  // Restore incomplete imports, including splits without a native group.
  arrange_ = true;
  SetState(State::kReady);
  Changed();
}

void SidebarStore::Reconcile(SessionWindows* windows) {
  // A lost store has no pins. Without that rule the session would bring back
  // the page of each pin as a new pin.
  const bool lost =
      SidebarFile::Get(profile_)->found() == SidebarFile::Found::kLost;
  if ((state_ != State::kReady && state_ != State::kAdding) ||
      (!document() && !lost))
    return;

  arrange_ = document().has_value();
  std::map<std::string, const Dict*> pins;
  std::map<std::string, std::string> splits;
  std::set<std::string> split_ids;
  std::map<std::string, size_t> positions;
  std::string active;
  if (document()) {
    active = Text(*document(), "active");
    for (const auto& row : *document()->FindList("tabs"))
      pins.emplace(Text(row.GetDict(), "id"), &row.GetDict());
    for (const auto& row : *document()->FindList("splits")) {
      const auto id = Text(row.GetDict(), "id");
      split_ids.insert(id);
      for (const auto& tab : *row.GetDict().FindList("tabs"))
        splits.emplace(tab.GetString(), id);
    }
    for (const auto& id : *document()->FindList("order"))
      positions.try_emplace(id.GetString(), positions.size());
  }
  // The strip gives all panes of a split the state of the first one, so a tab
  // keeps a stored split only if the store has it there. SeedSplits() makes the
  // stored splits that the session lacks.
  auto settle_split = [&](auto& tab, const std::string& id) {
    if (!tab->split_id)
      return;
    const auto stored = splits.find(id);
    const auto split = tab->split_id->ToString();
    if (stored == splits.end() ? split_ids.contains(split) || pins.contains(id)
                               : stored->second != split)
      tab->split_id.reset();
  };

  const auto open_windows = Windows();
  bool synced_window = !open_windows.empty();
  std::set<std::string> used;
  std::erase_if(*windows, [&](auto& window) {
    if (window->type != sessions::SessionWindow::TYPE_NORMAL ||
        window->tabs.empty())
      return false;
    const bool synced = WindowSpaces::Synced(window->extra_data);
    ChangeTabs(*window, [&](auto& tabs) {
      std::erase_if(tabs, [&](auto& tab) {
        auto row = ReadTabRecord(tab->extra_data);
        if (!row.has_value()) {
          // The store decides what a pin is, and it does not know this one.
          if (synced) {
            tab->pinned = false;
            settle_split(tab, std::string());
          }
          return false;
        }
        const auto id = Text(*row, "id");
        auto replace_record = [&](const Dict& record) {
          // Keep unrelated Chromium metadata and replace only Open's keys.
          for (auto& [key, piece] : WriteRecord(kTabKey, record))
            tab->extra_data.insert_or_assign(key, std::move(piece));
        };
        auto pin = pins.find(id);
        if (!synced && pin != pins.end()) {
          // Only the shared sidebar can have the pin. This is a copy.
          row->Set("id", base::Uuid::GenerateRandomV4().AsLowercaseString());
          replace_record(*row);
          return false;
        }
        // Update() can have put the pin into a new window before the user
        // accepts the restore. The session still has its page history.
        if (pin != pins.end() && !tab->navigations.empty() &&
            !used.contains(id))
          DropUnusedSeed(open_windows, id);
        // This page is already open, or an earlier window has the pin.
        if (OpenTabData::Find(profile_, id) ||
            (!used.insert(id).second && pin != pins.end()))
          return true;
        if (!synced)
          return false;
        if (pin != pins.end()) {
          tab->pinned = true;
          replace_record(*pin->second);
          settle_split(tab, id);
          return false;
        }
        // The store does not know this pin. Keep the page as a normal tab.
        tab->pinned = false;
        settle_split(tab, id);
        for (auto key : {"pin", "title", "folder", "live_item"})
          row->Remove(key);
        if (Text(*row, "space").empty())
          row->Set("space", active);
        replace_record(*row);
        return false;
      });
      auto place = [&](const auto& tab) {
        size_t position = 0;
        if (tab->pinned) {
          auto row = ReadTabRecord(tab->extra_data);
          auto it = row.has_value() ? positions.find(Text(*row, "id"))
                                    : positions.end();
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

  // Chromium puts the first window into the one that is open. That one shares
  // the sidebar, so a window that does too must come first.
  if (!open_windows.empty()) {
    auto first = std::ranges::find_if(*windows, [](const auto& window) {
      return window->type == sessions::SessionWindow::TYPE_NORMAL &&
             WindowSpaces::Synced(window->extra_data);
    });
    if (first != windows->end())
      std::rotate(windows->begin(), first, std::next(first));
  }

  // A session can hold only blank windows. The sidebar still needs one. A tab
  // without a page restores as the start page.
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
  if (!OwnsNewTab(profile_)) {
    sessions::SerializedNavigationEntry entry;
    entry.set_index(0);
    entry.set_virtual_url(GURL(chrome::kChromeUINewTabURL));
    tab->navigations.push_back(std::move(entry));
  }
  window->tabs.push_back(std::move(tab));
  windows->push_back(std::move(window));
}

// Closes a pin that Seed() inserted and nobody used, unless its window would
// close with it.
void SidebarStore::DropUnusedSeed(
    const std::vector<BrowserWindowInterface*>& windows,
    const std::string& id) {
  auto* tab = OpenTabData::Find(profile_, id);
  auto* window = tab ? tab->GetBrowserWindowInterface() : nullptr;
  if (!std::ranges::contains(windows, window) || tab->IsActivated() ||
      !OpenTabData::From(tab).pending_restore() ||
      !tab->GetContents()->GetController().NeedsReload())
    return;
  base::AutoReset<bool> seeding(&seeding_, true);
  auto* strip = window->GetTabStripModel();
  strip->DetachAndDeleteWebContentsAt(strip->GetIndexOfTab(tab));
}

// static
void SidebarStore::DropPins(SessionWindows* windows) {
  std::erase_if(*windows, [](auto& window) {
    if (window->tabs.empty() || !WindowSpaces::Synced(window->extra_data))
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
