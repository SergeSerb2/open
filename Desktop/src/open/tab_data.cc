#include "open/tab_data.h"

#include <algorithm>
#include <map>
#include <utility>

#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace open_desktop {
namespace {

constexpr char kFoldersPref[] = "open.folders";

using OpenTabIndex = std::map<OpenTabId, tabs::TabHandle>;
OpenTabIndex& Index() {
  static base::NoDestructor<OpenTabIndex> index;
  return *index;
}

// Session restore constructs WebContents before it constructs the TabModel.
struct RestoredTab : base::SupportsUserData::Data {
  explicit RestoredTab(const std::string& value) : data(value) {}
  std::string data;
};

}  // namespace

DEFINE_USER_DATA(WindowSpaces);
DEFINE_USER_DATA(OpenTabData);

WindowSpaces::WindowSpaces(ui::UnownedUserDataHost& host)
    : spaces_({{base::Uuid::GenerateRandomV4().AsLowercaseString(), "Default",
                std::nullopt, ""}}),
      active_(spaces_.front().id),
      registration_(host, *this) {}

WindowSpaces::~WindowSpaces() = default;

WindowSpaces& WindowSpaces::From(BrowserWindowInterface* window) {
  return *Get(window->GetUnownedUserDataHost());
}

void WindowSpaces::RestoreFolders(BrowserWindowInterface* window) {
  const auto& records = window->GetProfile()->GetPrefs()->GetDict(kFoldersPref);
  folders_.clear();
  for (const auto& space : spaces_) {
    const auto* items = records.FindList(space.id);
    if (!items) {
      continue;
    }
    for (const auto& value : *items) {
      const auto& item = value.GetDict();
      const auto* parent = item.FindString("parent");
      folders_.push_back({*item.FindString("id"),
                          space.id,
                          *item.FindString("name"),
                          parent ? std::make_optional(*parent) : std::nullopt,
                          *item.FindBool("collapsed"),
                          {}});
    }
  }
}

const Folder* WindowSpaces::FindFolder(const std::string& id) const {
  auto it = std::ranges::find(folders_, id, &Folder::id);
  return it == folders_.end() ? nullptr : &*it;
}

Folder* WindowSpaces::FindMutableFolder(const std::string& id) {
  auto it = std::ranges::find(folders_, id, &Folder::id);
  return it == folders_.end() ? nullptr : &*it;
}

bool WindowSpaces::Contains(const Folder& folder,
                            const tabs::TabInterface* tab) const {
  auto id = OpenTabData::From(tab).folder();
  while (id) {
    const auto* ancestor = FindFolder(*id);
    if (ancestor == &folder) {
      return true;
    }
    id = ancestor->parent;
  }
  return false;
}

size_t WindowSpaces::FolderLevel(const Folder& folder) const {
  size_t level = 0;
  for (auto id = folder.parent; id; id = FindFolder(*id)->parent) {
    ++level;
  }
  return level;
}

void WindowSpaces::SaveFolders(BrowserWindowInterface* window,
                               const std::string& space) {
  base::ListValue items;
  for (const auto& folder : folders_) {
    if (folder.space != space) {
      continue;
    }
    auto item = base::DictValue()
                    .Set("id", folder.id)
                    .Set("name", folder.name)
                    .Set("collapsed", folder.collapsed);
    if (folder.parent) {
      item.Set("parent", *folder.parent);
    }
    items.Append(std::move(item));
  }
  auto* prefs = window->GetProfile()->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, kFoldersPref);
    update->Set(space, std::move(items));
  }
  prefs->CommitPendingWrite();
  Save(window);
}

std::string WindowSpaces::CreateFolder(BrowserWindowInterface* window,
                                       const std::string& space,
                                       std::string name,
                                       const Folder* parent) {
  Folder folder{base::Uuid::GenerateRandomV4().AsLowercaseString(),
                space,
                std::move(name),
                parent ? std::make_optional(parent->id) : std::nullopt,
                false,
                {}};
  for (auto id = folder.parent; id;) {
    auto* ancestor = FindMutableFolder(*id);
    ancestor->collapsed = false;
    ancestor->revealed.clear();
    id = ancestor->parent;
  }
  folders_.push_back(std::move(folder));
  SaveFolders(window, folders_.back().space);
  return folders_.back().id;
}

void WindowSpaces::RenameFolder(BrowserWindowInterface* window,
                                const std::string& id,
                                std::string name) {
  auto* folder = FindMutableFolder(id);
  folder->name = std::move(name);
  SaveFolders(window, folder->space);
}

void WindowSpaces::SetFolderCollapsed(BrowserWindowInterface* window,
                                      const std::string& id,
                                      bool collapsed) {
  auto* folder = FindMutableFolder(id);
  if (folder->collapsed == collapsed) {
    return;
  }
  folder->collapsed = collapsed;
  folder->revealed.clear();
  if (collapsed) {
    for (const auto* tab : *window->GetTabStripModel()) {
      if (tab->IsSelected() && Contains(*folder, tab)) {
        folder->revealed.insert(OpenTabData::Id(tab));
      }
    }
  }
  SaveFolders(window, folder->space);
}

void WindowSpaces::ForgetRevealedTab(const tabs::TabInterface* tab) {
  const auto id = OpenTabData::Id(tab);
  auto folder = OpenTabData::From(tab).folder();
  while (folder) {
    auto* ancestor = FindMutableFolder(*folder);
    ancestor->revealed.erase(id);
    folder = ancestor->parent;
  }
}

void WindowSpaces::RevealSelectedTab(tabs::TabInterface* tab,
                                     bool expand_if_all_revealed) {
  const auto id = OpenTabData::Id(tab);
  auto* window = tab->GetBrowserWindowInterface();
  for (auto folder = OpenTabData::From(tab).folder(); folder;) {
    auto* ancestor = FindMutableFolder(*folder);
    folder = ancestor->parent;
    if (!ancestor->collapsed || !ancestor->revealed.insert(id).second) {
      continue;
    }
    if (!expand_if_all_revealed) {
      continue;
    }
    bool has_hidden_tab = false;
    for (auto* other : *window->GetTabStripModel()) {
      if (Contains(*ancestor, other) &&
          !ancestor->revealed.contains(OpenTabData::Id(other))) {
        auto member = OpenTabData::From(other).folder();
        while (*member != ancestor->id && !FindFolder(*member)->collapsed) {
          member = FindFolder(*member)->parent;
        }
        has_hidden_tab |= *member == ancestor->id;
      }
    }
    if (!has_hidden_tab) {
      SetFolderCollapsed(window, ancestor->id, false);
    }
  }
}

Space* WindowSpaces::Find(const std::string& id) {
  auto it = std::ranges::find(spaces_, id, &Space::id);
  return it == spaces_.end() ? nullptr : &*it;
}

std::string WindowSpaces::Create(BrowserWindowInterface* window,
                                 std::string name,
                                 std::optional<std::string> icon) {
  spaces_.push_back({base::Uuid::GenerateRandomV4().AsLowercaseString(),
                     std::move(name), std::move(icon), ""});
  Save(window);
  return spaces_.back().id;
}

void WindowSpaces::Rename(BrowserWindowInterface* window,
                          Space& space,
                          std::string name) {
  space.name = std::move(name);
  Save(window);
}

int WindowSpaces::ConstrainIndex(TabStripModel& strip,
                                 tabs::TabInterface* tab,
                                 int index,
                                 int moving) const {
  if (spaces_.size() == 1 && moving == -1 &&
      OpenTabData::From(tab).kind() == TabKind::kNormal) {
    return index;
  }
  auto rank = [this](tabs::TabInterface* item) {
    auto& data = OpenTabData::From(item);
    return std::pair(
        data.kind() == TabKind::kNormal,
        data.kind() == TabKind::kEssential
            ? -1
            : static_cast<int>(
                  std::ranges::find(spaces_, data.space(), &Space::id) -
                  spaces_.begin()));
  };
  auto target = rank(tab);
  int start = 0, end = 0;
  for (int i = 0; i < strip.count(); ++i) {
    if (i != moving) {
      auto other = rank(strip.GetTabAtIndex(i));
      start += other < target;
      end += other <= target;
    }
  }
  return std::clamp(index, start, end);
}

void WindowSpaces::Selected(tabs::TabInterface* tab) {
  auto& data = OpenTabData::From(tab);
  if (restoring_ || data.kind() == TabKind::kEssential) {
    return;
  }
  active_ = data.space();
  Find(active_)->last_tab = OpenTabData::Id(tab);
  RevealSelectedTab(tab, true);
  Save(tab->GetBrowserWindowInterface());
}

std::string WindowSpaces::Serialize() const {
  base::ListValue list;
  for (const auto& space : spaces_) {
    auto item = base::DictValue()
                    .Set("id", space.id)
                    .Set("name", space.name)
                    .Set("last", space.last_tab);
    if (space.icon) {
      item.Set("icon", *space.icon);
    }
    list.Append(std::move(item));
  }
  return base::WriteJson(base::DictValue()
                             .Set("active", active_)
                             .Set("spaces", std::move(list)))
      .value();
}

void WindowSpaces::Restore(const std::string& data) {
  auto state = base::JSONReader::ReadDict(data, base::JSON_PARSE_RFC).value();
  active_ = *state.FindString("active");
  spaces_.clear();
  for (const auto& value : *state.FindList("spaces")) {
    const auto& item = value.GetDict();
    const auto* icon = item.FindString("icon");
    spaces_.push_back({*item.FindString("id"), *item.FindString("name"),
                       icon ? std::make_optional(*icon) : std::nullopt,
                       *item.FindString("last")});
  }
}

void WindowSpaces::BeginRestore(BrowserWindowInterface* window,
                                const std::string& data) {
  restoring_ = true;
  Restore(data);
  RestoreFolders(window);
}

void WindowSpaces::FinishRestore(BrowserWindowInterface* window) {
  restoring_ = false;
  if (auto* active = window->GetTabStripModel()->GetActiveTab()) {
    // A restored selection should be visible without changing the saved
    // collapse state.
    RevealSelectedTab(active, false);
  }
  Save(window);
}

base::CallbackListSubscription WindowSpaces::Observe(
    base::RepeatingClosure callback) {
  return changed_.Add(std::move(callback));
}

void WindowSpaces::Save(BrowserWindowInterface* window) {
  if (auto* service = SessionServiceFactory::GetForProfileIfExisting(
          window->GetProfile())) {
    service->AddWindowExtraData(window->GetSessionID(), kWindowKey,
                                Serialize());
  }
  changed_.Notify();
}

OpenTabData::OpenTabData(tabs::TabInterface& tab)
    : space_(WindowSpaces::From(tab.GetBrowserWindowInterface()).active()),
      registration_(tab.GetUnownedUserDataHost(), *this) {
  auto restored = tab.GetContents()->TakeUserData(kTabKey);
  if (!restored) {
    id_ = base::Uuid::GenerateRandomV4();
  } else {
    const auto& value = static_cast<RestoredTab*>(restored.get())->data;
    // P2 stored just the UUID. Preserve its identity when upgrading a session.
    if (value.starts_with('{')) {
      auto data =
          base::JSONReader::ReadDict(value, base::JSON_PARSE_RFC).value();
      id_ = base::Uuid::ParseLowercase(*data.FindString("id"));
      space_ = *data.FindString("space");
      if (const auto* url = data.FindString("pin")) {
        kind_ = space_.empty() ? TabKind::kEssential : TabKind::kPinned;
        pinned_entry_.emplace();
        pinned_entry_->set_index(0);
        pinned_entry_->set_virtual_url(GURL(*url));
        pinned_entry_->set_title(base::UTF8ToUTF16(*data.FindString("title")));
        if (const auto* folder = data.FindString("folder")) {
          folder_ = *folder;
        }
      }
    } else {
      id_ = base::Uuid::ParseLowercase(value);
    }
  }
  CHECK(Index().emplace(id_, tab.GetHandle()).second);
  activated_ = tab.RegisterDidActivate(
      base::BindRepeating([](tabs::TabInterface* active) {
        From(active).last_selected_ = base::TimeTicks::Now();
        WindowSpaces::From(active->GetBrowserWindowInterface())
            .Selected(active);
      }));
  pinned_ = tab.RegisterPinnedStateChanged(
      base::BindRepeating(&OpenTabData::OnPinned, base::Unretained(this)));
}

OpenTabData::~OpenTabData() {
  Index().erase(id_);
}

OpenTabData& OpenTabData::From(tabs::TabInterface* tab) {
  return *Get(tab->GetUnownedUserDataHost());
}

const OpenTabData& OpenTabData::From(const tabs::TabInterface* tab) {
  return *Get(tab->GetUnownedUserDataHost());
}

tabs::TabInterface* OpenTabData::Find(const std::string& id) {
  auto it = Index().find(base::Uuid::ParseLowercase(id));
  return it == Index().end() ? nullptr : it->second.Get();
}

void OpenTabData::StageRestore(content::WebContents* contents,
                               const std::string& data) {
  contents->SetUserData(kTabKey, std::make_unique<RestoredTab>(data));
}

std::string OpenTabData::Id(const tabs::TabInterface* tab) {
  return From(tab).id_.AsLowercaseString();
}

std::string OpenTabData::Id(content::WebContents* contents) {
  return Id(tabs::TabInterface::GetFromContents(contents));
}

std::string OpenTabData::Serialize(content::WebContents* contents) {
  const auto& data = From(tabs::TabInterface::GetFromContents(contents));
  auto row = base::DictValue()
                 .Set("id", data.id_.AsLowercaseString())
                 .Set("space", data.space_);
  if (data.pinned_entry_) {
    row.Set("pin", data.pinned_entry_->virtual_url().spec());
    row.Set("title", data.pinned_entry_->title());
  }
  if (data.folder_) {
    row.Set("folder", *data.folder_);
  }
  return base::WriteJson(row).value();
}

void OpenTabData::PrepareForInsertion(WindowSpaces& spaces) {
  // A tab detached into a different window can leave its Space behind.
  if (kind_ != TabKind::kEssential && !spaces.Find(space_)) {
    space_ = spaces.active();
  }
  if (folder_ && !spaces.FindFolder(*folder_)) {
    folder_.reset();
  }
}

bool OpenTabData::Visible(const std::string& active) const {
  return kind_ == TabKind::kEssential || space_ == active;
}

bool OpenTabData::Changed(const GURL& url) const {
  return kind_ == TabKind::kPinned && !url.is_empty() && !url.IsAboutBlank() &&
         !pinned_entry_->virtual_url().EqualsIgnoringRef(url);
}

void OpenTabData::Save(tabs::TabInterface* tab) {
  auto* window = tab->GetBrowserWindowInterface();
  if (auto* service = SessionServiceFactory::GetForProfileIfExisting(
          window->GetProfile())) {
    service->AddTabExtraData(
        window->GetSessionID(),
        sessions::SessionTabHelper::IdForTab(tab->GetContents()), kTabKey,
        Serialize(tab->GetContents()));
  }
  auto& spaces = WindowSpaces::From(window);
  if (tab->IsActivated() && kind_ != TabKind::kEssential) {
    spaces.Selected(tab);
  } else {
    spaces.Save(window);
  }
}

void OpenTabData::SetKind(tabs::TabInterface* tab, TabKind kind) {
  if (kind == kind_) {
    return;
  }
  if (kind_ == TabKind::kNormal) {
    pinned_entry_.emplace();
    pinned_entry_->set_index(0);
    pinned_entry_->set_virtual_url(tab->GetContents()->GetVisibleURL());
    pinned_entry_->set_title(tab->GetTitle());
  }
  if (kind == TabKind::kNormal) {
    pinned_entry_.reset();
  }
  if (kind != TabKind::kPinned && folder_) {
    WindowSpaces::From(tab->GetBrowserWindowInterface()).ForgetRevealedTab(tab);
    folder_.reset();
  }
  if (kind == TabKind::kEssential) {
    space_.clear();
  } else if (kind_ == TabKind::kEssential) {
    space_ = WindowSpaces::From(tab->GetBrowserWindowInterface()).active();
  }
  kind_ = kind;
  Save(tab);
}

void OpenTabData::OnPinned(tabs::TabInterface* tab, bool pinned) {
  // A detached tab temporarily has no pinned collection. It keeps its kind.
  if (tab->GetParentCollection() && pinned != (kind_ != TabKind::kNormal)) {
    SetKind(tab, pinned ? TabKind::kPinned : TabKind::kNormal);
  }
}

void OpenTabData::Move(tabs::TabInterface* tab, const std::string& space) {
  if (folder_) {
    WindowSpaces::From(tab->GetBrowserWindowInterface()).ForgetRevealedTab(tab);
    folder_.reset();
  }
  space_ = space;
  Save(tab);
}

void OpenTabData::SetFolder(tabs::TabInterface* tab, const Folder* folder) {
  WindowSpaces::From(tab->GetBrowserWindowInterface()).ForgetRevealedTab(tab);
  folder_ = folder ? std::make_optional(folder->id) : std::nullopt;
  Save(tab);
}

}  // namespace open_desktop
