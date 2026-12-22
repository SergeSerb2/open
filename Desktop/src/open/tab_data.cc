#include "open/tab_data.h"

#include "open/live_folders.h"

#include <algorithm>
#include <array>
#include <map>
#include <tuple>
#include <utility>

#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/focused_node_details.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/gfx/geometry/point_conversions.h"

namespace open_desktop {
namespace {

constexpr char kLockTab[] = "open.lock-tab";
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

bool HasContainer(Profile* profile, const std::string& id) {
  // Device sync registers built-ins here too. A GUID alone cannot tell us
  // whether the user has since deleted that Container.
  return !id.empty() &&
         profile->GetPrefs()->GetDict(kContainersPref).FindString(id);
}

std::string CreateContainer(Profile* profile, std::string name) {
  return CreateContainer(profile, std::move(name), "blue", "fingerprint");
}

std::string CreateContainer(Profile* profile,
                            std::string name,
                            std::string color,
                            std::string icon) {
  base::TrimWhitespaceASCII(name, base::TRIM_ALL, &name);
  if (name.empty()) {
    return {};
  }
  if (color.empty()) {
    color = "blue";
  }
  if (icon.empty()) {
    icon = "fingerprint";
  }
  std::string id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  auto* prefs = profile->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, kContainersPref);
    update->Set(id, name);
  }
  {
    ScopedDictPrefUpdate meta(prefs, kContainersMetaPref);
    auto* order = meta->EnsureList("order");
    order->Append(id);
    auto* styles = meta->EnsureDict("styles");
    styles->Set(id, base::DictValue().Set("color", color).Set("icon", icon));
  }
  prefs->CommitPendingWrite();
  return id;
}

bool UpdateContainer(Profile* profile,
                     const std::string& id,
                     std::string name,
                     std::string color,
                     std::string icon) {
  base::TrimWhitespaceASCII(name, base::TRIM_ALL, &name);
  if (!HasContainer(profile, id) || name.empty()) {
    return false;
  }
  auto* prefs = profile->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, kContainersPref);
    update->Set(id, name);
  }
  {
    ScopedDictPrefUpdate meta(prefs, kContainersMetaPref);
    auto* styles = meta->EnsureDict("styles");
    styles->Set(id, base::DictValue()
                        .Set("color", color.empty() ? "blue" : color)
                        .Set("icon", icon.empty() ? "fingerprint" : icon));
  }
  prefs->CommitPendingWrite();
  return true;
}

namespace {

template <typename Visit>
void ForEachContainerTab(Profile* profile, const std::string& id, Visit visit) {
  if (!profile || id.empty()) {
    return;
  }
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetProfile() != profile) {
      continue;
    }
    for (auto* tab : *window->GetTabStripModel()) {
      if (OpenTabData::From(tab).container() == id) {
        visit(tab);
      }
    }
  }
}

}  // namespace

int CountContainerTabs(Profile* profile, const std::string& id) {
  int count = 0;
  ForEachContainerTab(profile, id, [&](auto*) { ++count; });
  return count;
}

std::vector<std::string> ContainerTabIds(Profile* profile,
                                         const std::string& id) {
  std::vector<std::string> ids;
  ForEachContainerTab(profile, id, [&](auto* tab) {
    ids.push_back(OpenTabData::Id(tab));
  });
  std::ranges::sort(ids);
  return ids;
}

void CloseContainerTabs(Profile* profile, const std::string& id) {
  std::vector<tabs::TabHandle> victims;
  ForEachContainerTab(profile, id, [&](auto* tab) {
    victims.push_back(tab->GetHandle());
  });
  for (auto handle : victims) {
    auto* tab = handle.Get();
    if (!tab) {
      continue;
    }
    auto* owner = tab->GetBrowserWindowInterface();
    auto* strip = owner->GetTabStripModel();
    if (strip->count() == 1) {
      auto replacement =
          content::WebContents::Create(content::WebContents::CreateParams(profile));
      replacement->GetController().LoadURL(
          GURL("chrome://newtab/"), content::Referrer(),
          ui::PAGE_TRANSITION_TYPED, std::string());
      strip->AppendWebContents(std::move(replacement), /*foreground=*/true);
    }
    strip->CloseTab(handle, CLOSE_USER_GESTURE | CLOSE_CREATE_HISTORICAL_TAB);
  }
}

bool DeleteContainer(Profile* profile, const std::string& id) {
  if (!HasContainer(profile, id)) {
    return false;
  }
  CloseContainerTabs(profile, id);
  // A page can veto closing in beforeunload. Retain the container and all
  // Space/routing assignments if any tab in it survived.
  if (CountContainerTabs(profile, id) > 0) {
    return false;
  }
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetProfile() != profile) {
      continue;
    }
    if (auto* spaces = WindowSpaces::MaybeFrom(window)) {
      spaces->ClearContainer(window, id);
    }
  }
  auto* prefs = profile->GetPrefs();
  if (prefs->FindPreference("open.space_routing")) {
    ScopedDictPrefUpdate routing(prefs, "open.space_routing");
    if (auto* rules = routing->FindList("rules")) {
      for (auto& entry : *rules) {
        if (auto* item = entry.GetIfDict()) {
          if (const auto* c = item->FindString("container"); c && *c == id) {
            item->Remove("container");
          }
        }
      }
    }
  }
  {
    ScopedDictPrefUpdate update(prefs, kContainersPref);
    update->Remove(id);
  }
  {
    ScopedDictPrefUpdate meta(prefs, kContainersMetaPref);
    if (auto* order = meta->FindList("order")) {
      order->EraseValue(base::Value(id));
    }
    if (auto* styles = meta->FindDict("styles")) {
      styles->Remove(id);
    }
  }
  prefs->CommitPendingWrite();
  return true;
}

bool ReorderContainers(Profile* profile,
                       const std::vector<std::string>& ordered_ids) {
  if (!profile) {
    return false;
  }
  base::ListValue list;
  base::flat_set<std::string> seen;
  for (const auto& id : ordered_ids) {
    if (HasContainer(profile, id) && seen.insert(id).second) {
      list.Append(id);
    }
  }
  for (const auto [id, value] : profile->GetPrefs()->GetDict(kContainersPref)) {
    if (value.is_string() && seen.insert(id).second) {
      list.Append(id);
    }
  }
  auto* prefs = profile->GetPrefs();
  {
    ScopedDictPrefUpdate meta(prefs, kContainersMetaPref);
    meta->Set("order", std::move(list));
  }
  prefs->CommitPendingWrite();
  return true;
}

std::vector<ContainerInfo> ListContainers(Profile* profile) {
  std::vector<ContainerInfo> out;
  if (!profile) {
    return out;
  }
  const auto& dict = profile->GetPrefs()->GetDict(kContainersPref);
  const auto& meta = profile->GetPrefs()->GetDict(kContainersMetaPref);
  const auto* styles = meta.FindDict("styles");
  auto add = [&](const std::string& id) {
    const auto* name = dict.FindString(id);
    if (!name) {
      return;
    }
    std::string color = "blue";
    std::string icon = "fingerprint";
    if (styles) {
      if (const auto* s = styles->FindDict(id)) {
        if (const auto* c = s->FindString("color"); c && !c->empty()) {
          color = *c;
        }
        if (const auto* i = s->FindString("icon"); i && !i->empty()) {
          icon = *i;
        }
      }
    }
    out.push_back({id, *name, std::move(color), std::move(icon),
                   CountContainerTabs(profile, id)});
  };
  base::flat_set<std::string> seen;
  if (const auto* order = meta.FindList("order")) {
    for (const auto& item : *order) {
      if (item.is_string() && seen.insert(item.GetString()).second) {
        add(item.GetString());
      }
    }
  }
  for (const auto [id, value] : dict) {
    if (value.is_string() && seen.insert(id).second) {
      add(id);
    }
  }
  return out;
}

content::StoragePartitionConfig ContainerStoragePartitionConfig(
    content::BrowserContext* context,
    const std::string& container_id) {
  if (!HasContainer(Profile::FromBrowserContext(context), container_id)) {
    return content::StoragePartitionConfig::CreateDefault(context);
  }
  return content::StoragePartitionConfig::Create(
      context, kContainerPartitionDomain, container_id,
      context->IsOffTheRecord());
}

scoped_refptr<content::SiteInstance> CreateContainerSiteInstance(
    content::BrowserContext* context,
    const GURL& url,
    const std::string& container_id) {
  const auto partition = ContainerStoragePartitionConfig(context, container_id);
  if (partition.is_default()) {
    return nullptr;
  }
  return content::SiteInstance::CreateForFixedStoragePartition(
      context, url, partition);
}

WindowSpaces::WindowSpaces(ui::UnownedUserDataHost& host)
    : spaces_({{base::Uuid::GenerateRandomV4().AsLowercaseString(), "Space",
                std::nullopt, "", ""}}),
      active_(spaces_.front().id),
      registration_(host, *this) {}

WindowSpaces::~WindowSpaces() {
  CompleteSidebarWait(false);
}

void WindowSpaces::AwaitSidebar(std::string action,
                                base::OnceCallback<void(bool)> done) {
  if (sidebar_wait_) {
    std::move(done).Run(false);
    return;
  }
  sidebar_action_ = std::move(action);
  sidebar_wait_ = std::move(done);
  sidebar_timeout_.Start(FROM_HERE, base::Seconds(5),
                         base::BindOnce(&WindowSpaces::CompleteSidebarWait,
                                        base::Unretained(this), false));
  if (sidebar_action_.empty()) {
    ++revision_;
    changed_.Notify();
  }
}

void WindowSpaces::CompleteSidebarWait(bool completed) {
  if (sidebar_wait_) {
    sidebar_timeout_.Stop();
    std::move(sidebar_wait_).Run(completed);
  }
}

void WindowSpaces::SidebarRendered(uint32_t revision) {
  if (revision && revision == requested_revision()) {
    CompleteSidebarWait(true);
  }
}

void WindowSpaces::SidebarActed(const std::string& id) {
  if (id == sidebar_action_) {
    CompleteSidebarWait(true);
  }
}

WindowSpaces& WindowSpaces::From(BrowserWindowInterface* window) {
  return *Get(window->GetUnownedUserDataHost());
}

WindowSpaces* WindowSpaces::MaybeFrom(BrowserWindowInterface* window) {
  return window ? Get(window->GetUnownedUserDataHost()) : nullptr;
}

void WindowSpaces::Initialize(
    BrowserWindowInterface* window,
    bool synced,
    base::RepeatingCallback<void(BrowserWindowInterface*)> focus) {
  synced_ = synced && !window->GetProfile()->IsOffTheRecord();
  separate_essentials_ =
      window->GetProfile()->GetPrefs()->GetBoolean(kSeparateEssentialsPref);
  lock_ = SpaceLock::Attach(window);
  focus_ = window->RegisterDidBecomeActive(std::move(focus));
  const auto peers = Peers(window);
  if (!peers.empty()) {
    auto& original = From(peers.front());
    spaces_ = original.spaces_;
    synced_positions_ = original.synced_positions_;
    active_ = original.active_;
    RestoreFolders(window);
  }
}

bool WindowSpaces::HasLockedSpace() const {
  return lock_ && std::ranges::any_of(spaces_, [this](const Space& space) {
           return Locked(space.id);
         });
}

void WindowSpaces::SetSeparateEssentials(bool separate) {
  if (separate_essentials_ == separate) {
    return;
  }
  separate_essentials_ = separate;
  changed_.Notify();
}

std::vector<BrowserWindowInterface*> WindowSpaces::Peers(
    BrowserWindowInterface* window) const {
  std::vector<BrowserWindowInterface*> peers;
  if (!synced_ || !window ||
      window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      window->GetProfile()->IsOffTheRecord()) {
    return peers;
  }
  for (auto* candidate : GetAllBrowserWindowInterfaces()) {
    if (candidate == window ||
        candidate->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
        candidate->GetProfile() != window->GetProfile()) {
      continue;
    }
    auto* other = MaybeFrom(candidate);
    if (other && other->synced() && !other->closing() && !other->restoring_) {
      peers.push_back(candidate);
    }
  }
  return peers;
}

void WindowSpaces::NotifyPeers(BrowserWindowInterface* window) const {
  for (auto* peer : Peers(window)) {
    From(peer).changed_.Notify();
  }
}

void WindowSpaces::SetPlaceholder(BrowserWindowInterface* window,
                                  std::string tab_id) {
  placeholder_tab_ = std::move(tab_id);
  changed_.Notify();
  NotifyPeers(window);
}

void WindowSpaces::ClearPlaceholder(BrowserWindowInterface* window) {
  if (placeholder_tab_.empty()) {
    return;
  }
  placeholder_tab_.clear();
  changed_.Notify();
  NotifyPeers(window);
}

void WindowSpaces::RestoreFolders(BrowserWindowInterface* window) {
  const auto& records = window->GetProfile()->GetPrefs()->GetDict(kFoldersPref);
  folders_.clear();
  for (const auto& space : spaces_) {
    const auto* items = records.FindList(space.id);
    if (!items) {
      continue;
    }
    // Validate ancestry before publishing any links. Limit traversal even
    // when the saved graph is cyclic. Preserve the stored sibling order.
    std::vector<Folder> pending;
    std::map<std::string, size_t> records_by_id;
    for (const auto& value : *items) {
      const auto* item = value.GetIfDict();
      const auto* id = item ? item->FindString("id") : nullptr;
      const auto* name = item ? item->FindString("name") : nullptr;
      const auto* parent = item ? item->FindString("parent") : nullptr;
      if (!id || !base::Uuid::ParseLowercase(*id).is_valid() || !name ||
          !item->FindBool("collapsed").has_value() ||
          (item->contains("parent") && !parent) || FindFolder(*id) ||
          !records_by_id.emplace(*id, pending.size()).second) {
        LOG(ERROR) << "Ignoring invalid or duplicate folder record";
        continue;
      }
      pending.push_back({*id,
                         space.id,
                         *name,
                         parent ? std::make_optional(*parent) : std::nullopt,
                         *item->FindBool("collapsed"),
                         item->FindBool("live").value_or(false),
                         {}});
    }
    for (const auto& folder : pending) {
      auto parent = folder.parent;
      for (size_t depth = 1; parent && depth < kMaxFolderDepth; ++depth) {
        auto it = records_by_id.find(*parent);
        if (it == records_by_id.end()) {
          break;
        }
        parent = pending[it->second].parent;
      }
      if (parent) {
        LOG(ERROR) << "Ignoring folder with invalid ancestry";
        continue;
      }
      folders_.push_back(folder);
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
    // Synced strips can transfer a split before the next session restore.
    // Publish its entire ancestry before notifying either sidebar. Revealed
    // rows belong to the window and are not part of the shared record.
    for (auto* target : Peers(window)) {
      auto& peer = From(target);
      if (!peer.Find(space))
        continue;
      if (auto* copy = peer.FindMutableFolder(folder.id)) {
        copy->name = folder.name;
        copy->parent = folder.parent;
        if (copy->collapsed != folder.collapsed) {
          copy->collapsed = folder.collapsed;
          copy->revealed.clear();
        }
      } else {
        peer.folders_.push_back(folder);
        peer.folders_.back().revealed.clear();
      }
    }
    auto item = base::DictValue()
                    .Set("id", folder.id)
                    .Set("name", folder.name)
                    .Set("collapsed", folder.collapsed);
    if (folder.is_live_folder) {
      item.Set("live", true);
    }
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
                                       const Folder* parent,
                                       std::string folder_id,
                                       bool collapsed) {
  base::TrimWhitespaceASCII(name, base::TRIM_ALL, &name);
  if (name.empty())
    name = "Folder";
  Folder folder{std::move(folder_id),
                space,
                std::move(name),
                parent ? std::make_optional(parent->id) : std::nullopt,
                collapsed,
                false,
                {}};
  for (auto id = folder.parent; !collapsed && id;) {
    auto* ancestor = FindMutableFolder(*id);
    ancestor->collapsed = false;
    ancestor->revealed.clear();
    id = ancestor->parent;
  }
  folders_.push_back(std::move(folder));
  SaveFolders(window, folders_.back().space);
  return folders_.back().id;
}

bool WindowSpaces::DeleteEmptyFolder(BrowserWindowInterface* window,
                                     const std::string& folder_id) {
  const std::string id = folder_id;
  const auto* folder = FindFolder(id);
  if (!folder || std::ranges::contains(folders_, id, &Folder::parent))
    return false;
  auto peers = Peers(window);
  peers.push_back(window);
  for (auto* owner : peers) {
    for (auto* tab : *owner->GetTabStripModel()) {
      if (OpenTabData::From(tab).folder() == id)
        return false;
    }
  }
  const std::string space = folder->space;
  const bool live = folder->is_live_folder;
  for (auto* owner : peers)
    std::erase_if(From(owner).folders_,
                  [&](const Folder& f) { return f.id == id; });
  SaveFolders(window, space);
  if (live)
    live_folders::OnFolderDeleted(window->GetProfile(), id);
  return true;
}

std::string WindowSpaces::CreateLiveFolder(BrowserWindowInterface* window,
                                           const std::string& space,
                                           std::string name) {
  Folder folder{base::Uuid::GenerateRandomV4().AsLowercaseString(),
                space,
                std::move(name),
                std::nullopt,
                true,
                true,
                {}};
  folders_.push_back(std::move(folder));
  SaveFolders(window, folders_.back().space);
  return folders_.back().id;
}

void WindowSpaces::RenameFolder(BrowserWindowInterface* window,
                                const std::string& id,
                                std::string name) {
  auto* folder = FindMutableFolder(id);
  base::TrimWhitespaceASCII(name, base::TRIM_ALL, &name);
  folder->name = name.empty() ? "Folder" : std::move(name);
  SaveFolders(window, folder->space);
}

bool WindowSpaces::SetFolderCollapsed(BrowserWindowInterface* window,
                                      const std::string& id,
                                      bool collapsed) {
  auto* folder = FindMutableFolder(id);
  if (!folder || Locked(folder->space))
    return false;
  if (folder->collapsed == collapsed) {
    return true;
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
  return true;
}

void WindowSpaces::CollapseUnloadedFolder(BrowserWindowInterface* window,
                                          const Folder& root) {
  for (auto& folder : folders_) {
    const Folder* ancestor = &folder;
    while (ancestor && ancestor != &root) {
      ancestor = ancestor->parent ? FindFolder(*ancestor->parent) : nullptr;
    }
    if (ancestor == &root) {
      folder.collapsed = true;
      folder.revealed.clear();
    }
  }
  SaveFolders(window, root.space);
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
                                 std::optional<std::string> icon,
                                 std::string container,
                                 std::string id) {
  spaces_.push_back({std::move(id), std::move(name), std::move(icon), "",
                     std::move(container)});
  for (auto* peer : Peers(window)) {
    auto& other = From(peer);
    other.spaces_.push_back(spaces_.back());
    other.Save(peer);
  }
  Save(window);
  return spaces_.back().id;
}

void WindowSpaces::Rename(BrowserWindowInterface* window,
                          Space& space,
                          std::string name) {
  space.name = std::move(name);
  UpdateSpace(window, space);
}

void WindowSpaces::UngroupFolder(BrowserWindowInterface* window,
                                 const std::string& id) {
  const auto* folder = FindFolder(id);
  auto owners = Peers(window);
  owners.push_back(window);
  for (auto* owner : owners) {
    auto& state = From(owner);
    for (auto* tab : *owner->GetTabStripModel()) {
      auto& data = OpenTabData::From(tab);
      if (data.folder() == id)
        data.SetFolder(
            tab, folder->parent ? state.FindFolder(*folder->parent) : nullptr);
    }
    for (auto& child : state.folders_)
      if (child.parent == id)
        child.parent = folder->parent;
  }
  DeleteEmptyFolder(window, id);
}

void WindowSpaces::RemoveSpace(BrowserWindowInterface* window,
                               const std::string& id) {
  if (Locked(id))
    return;
  for (const auto& folder : folders_) {
    if (folder.space == id && folder.is_live_folder)
      live_folders::OnFolderDeleted(window->GetProfile(), folder.id);
  }
  auto owners = Peers(window);
  owners.push_back(window);
  for (auto* owner : owners) {
    auto& state = From(owner);
    std::erase_if(state.folders_,
                  [&](const Folder& f) { return f.space == id; });
    std::erase_if(state.spaces_, [&](const Space& s) { return s.id == id; });
    if (state.active_ == id)
      state.active_ = state.spaces_.front().id;
    state.Save(owner);
  }
  if (lock_)
    lock_->Forget(id);
  ScopedDictPrefUpdate(window->GetProfile()->GetPrefs(), kFoldersPref)
      ->Remove(id);
}

void WindowSpaces::ClearContainer(BrowserWindowInterface* window,
                                  const std::string& container_id) {
  bool changed = false;
  for (auto& space : spaces_) {
    if (space.container == container_id) {
      space.container.clear();
      changed = true;
    }
  }
  if (changed) {
    Save(window);
  }
}

size_t WindowSpaces::SyncedPosition(const std::string& id) const {
  auto it = synced_positions_.find(id);
  return it == synced_positions_.end() ? SIZE_MAX : it->second;
}

void WindowSpaces::ApplyOrder(BrowserWindowInterface* window,
                              const std::map<std::string, size_t>& order) {
  // Logical order spans multiple native strips. A transfer between windows
  // must not regroup an incoming split or move a live WebContents.
  auto owners = Peers(window);
  owners.push_back(window);
  for (auto* owner : owners) {
    auto& state = From(owner);
    for (const auto& [id, position] : order)
      state.synced_positions_[id] = position;
    // A sibling reorder need not include the Space list.
    if (std::ranges::any_of(state.spaces_, [&](const Space& space) {
          return order.contains(space.id);
        })) {
      std::ranges::stable_sort(state.spaces_, {}, [&](const Space& space) {
        return state.SyncedPosition(space.id);
      });
    }
  }
  // Save notifies peer observers, so update every window before publishing.
  for (auto* owner : owners)
    From(owner).Save(owner);
}

void WindowSpaces::ReorderSpaces(BrowserWindowInterface* window,
                                 const std::vector<std::string>& ordered_ids) {
  auto owners = Peers(window);
  owners.push_back(window);
  for (auto* owner : owners) {
    auto& state = From(owner);
    std::vector<Space> reordered;
    reordered.reserve(state.spaces_.size());
    base::flat_set<std::string> seen;
    for (const auto& id : ordered_ids) {
      if (!seen.insert(id).second)
        continue;
      auto it = std::ranges::find(state.spaces_, id, &Space::id);
      if (it != state.spaces_.end())
        reordered.push_back(*it);
    }
    for (const auto& space : state.spaces_) {
      if (seen.insert(space.id).second)
        reordered.push_back(space);
    }
    state.spaces_ = std::move(reordered);
    // Include omitted Spaces, which retain their relative order at the end.
    for (size_t i = 0; i < state.spaces_.size(); ++i)
      state.synced_positions_[state.spaces_[i].id] = i;
  }
  for (auto* owner : owners)
    From(owner).Save(owner);
}

void WindowSpaces::UpdateSpace(BrowserWindowInterface* window,
                               const Space& space) {
  for (auto* peer : Peers(window)) {
    auto& other = From(peer);
    if (auto* match = other.Find(space.id)) {
      match->name = space.name;
      match->icon = space.icon;
      match->container = space.container;
      match->theme_json = space.theme_json;
      other.Save(peer);
    }
  }
  Save(window);
}

std::string WindowSpaces::TakeInsertionSpace() {
  return insertion_space_.empty() ? active_
                                  : std::exchange(insertion_space_, {});
}

int WindowSpaces::ConstrainIndex(TabStripModel& strip,
                                 tabs::TabInterface* tab,
                                 int index,
                                 int moving,
                                 std::optional<bool> pinned,
                                 int moving_count) const {
  if (!pinned.value_or(false) && spaces_.size() == 1 && moving == -1 &&
      OpenTabData::From(tab).kind() == TabKind::kNormal) {
    return index;
  }
  auto rank = [this, tab, pinned](tabs::TabInterface* item) {
    const auto& data = OpenTabData::From(item);
    // OnPinned runs inside the native move. Rank the final kind now, while
    // the tab still belongs to its old collection.
    bool pin = data.kind() != TabKind::kNormal;
    if (item == tab && pinned) {
      pin = *pinned;
    }
    const bool essential = pin && data.kind() == TabKind::kEssential;
    const auto& space =
        !pin && data.kind() == TabKind::kEssential ? active_ : data.space();
    // PinnedItems emits direct children first, then folders in creation
    // order, recursively. Keep native indices in the same depth-first order.
    std::array<size_t, kMaxFolderDepth> path{};
    size_t depth = 0;
    for (auto id = data.folder(); pin && id;) {
      const Folder* folder = FindFolder(*id);
      path.at(depth++) = 1 + (folder - folders_.data());
      id = folder->parent;
    }
    std::reverse(path.begin(), path.begin() + depth);
    const int position =
        std::ranges::find(spaces_, space, &Space::id) - spaces_.begin();
    return std::tuple(!pin, essential ? -1 : position, path);
  };
  auto target = rank(tab);
  int start = 0, end = 0;
  for (int i = 0; i < strip.count(); ++i) {
    if (i < moving || i >= moving + moving_count) {
      auto other = rank(strip.GetTabAtIndex(i));
      start += other < target;
      end += other <= target;
    }
  }
  return std::clamp(index, start, end);
}

void WindowSpaces::ShowSplitLimit() {
  split_limit_callbacks_.Notify();
  changed_.Notify();
}

base::CallbackListSubscription WindowSpaces::ObserveSplitLimit(
    base::RepeatingClosure callback) {
  return split_limit_callbacks_.Add(std::move(callback));
}

void WindowSpaces::Selected(tabs::TabInterface* tab) {
  if (auto* parent = OpenTabData::From(tab).parent()) {
    tab = parent;
  }
  auto& data = OpenTabData::From(tab);
  if (restoring_ || transferring_ || closing_ || data.Locked(*this)) {
    return;
  }
  if (data.lock_tab()) {
    // Closing the last selectable tab can select the shared blank directly,
    // without going through ActivateSpace. Keep the unlocked Space usable.
    if (!empty_selection_ && !Locked(active_) && placeholder_tab_.empty()) {
      empty_selection_ = true;
      Save(tab->GetBrowserWindowInterface());
    }
    return;
  }
  placeholder_tab_.clear();
  if (std::exchange(empty_selection_, false)) {
    // DidActivate runs inside the strip's mutation guard. Retire the blank
    // afterwards so it cannot keep a window alive after its last real tab.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<BrowserWindowInterface> win) {
                         if (auto* spaces = WindowSpaces::MaybeFrom(win.get()))
                           spaces->DiscardUnusedBlank(win.get());
                       },
                       tab->GetBrowserWindowInterface()->GetWeakPtr()));
  }
  if (data.kind() == TabKind::kEssential) {
    if (!data.Visible(*this)) {
      auto match =
          std::ranges::find(spaces_, data.container(), &Space::container);
      // An Essential can outlive its container's last Space. In that case
      // selection changes the tab without switching the current Space.
      if (match != spaces_.end())
        active_ = match->id;
    }
    Save(tab->GetBrowserWindowInterface());
    return;
  }
  lock_state.settle.Stop();
  lock_state.waiting_for.clear();
  active_ = data.space();
  Find(active_)->last_tab = OpenTabData::Id(tab);
  RevealSelectedTab(tab, true);
  Save(tab->GetBrowserWindowInterface());
}

std::string WindowSpaces::Serialize(BrowserWindowInterface* window) const {
  base::ListValue list;
  for (const auto& space : spaces_) {
    auto item = base::DictValue()
                    .Set("id", space.id)
                    .Set("name", space.name)
                    .Set("last", space.last_tab);
    if (!space.theme_json.empty())
      item.Set("theme", space.theme_json);
    if (space.icon) {
      item.Set("icon", *space.icon);
    }
    if (!space.container.empty()) {
      item.Set("container", space.container);
    }
    list.Append(std::move(item));
  }
  base::DictValue positions;
  for (const auto& [id, position] : synced_positions_)
    positions.Set(id, static_cast<int>(position));
  // Chromium maps an omitted blank to index zero, which can also be an
  // intentionally selected Essential. Keep the protected Space's last tab.
  auto* active = window->GetTabStripModel()->GetActiveTab();
  const bool locked_blank =
      Locked(active_) && active && OpenTabData::From(active).lock_tab();
  return base::WriteJson(base::DictValue()
                             .Set("positions", std::move(positions))
                             .Set("synced", synced_)
                             .Set("active", active_)
                             .Set("empty_selection", empty_selection_)
                             .Set("locked_blank", locked_blank)
                             .Set("spaces", std::move(list)))
      .value();
}

void WindowSpaces::Restore(Profile* profile, const std::string& data) {
  auto state = base::JSONReader::ReadDict(data, base::JSON_PARSE_RFC).value();
  // Sessions predating window sync contain only normal synced windows.
  synced_ = state.FindBool("synced").value_or(true);
  active_ = *state.FindString("active");
  empty_selection_ = state.FindBool("empty_selection").value_or(false);
  restoring_blank_ =
      empty_selection_ ||
      (Locked(active_) && state.FindBool("locked_blank").value_or(false));
  synced_positions_.clear();
  if (auto* positions = state.FindDict("positions"))
    for (auto [key, value] : *positions)
      synced_positions_[key] = value.GetInt();
  spaces_.clear();
  for (const auto& value : *state.FindList("spaces")) {
    const auto& item = value.GetDict();
    const auto* icon = item.FindString("icon");
    const auto* container = item.FindString("container");
    const auto* theme = item.FindString("theme");
    spaces_.push_back({*item.FindString("id"), *item.FindString("name"),
                       icon ? std::make_optional(*icon) : std::nullopt,
                       *item.FindString("last"),
                       container && HasContainer(profile, *container)
                           ? *container
                           : "",
                       theme ? *theme : ""});
  }
}

void WindowSpaces::BeginRestore(BrowserWindowInterface* window,
                                const std::string& data) {
  restoring_ = true;
  Restore(window->GetProfile(), data);
  RestoreFolders(window);
  if (empty_selection_ || HasLockedSpace())
    EnsureBlank(window, empty_selection_ || Locked(active_));
}

void WindowSpaces::FinishRestore(BrowserWindowInterface* window) {
  restoring_ = false;
  restoring_blank_ = false;
  if (!window->GetProfile()->GetPrefs()->GetBoolean(
          "open.spaces.continue_where_left_off")) {
    for (auto& space : spaces_) {
      // The lock blank cannot repopulate the selection during restore.
      if (!Locked(space.id))
        space.last_tab.clear();
    }
  }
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
                                Serialize(window));
  }
  changed_.Notify();
  NotifyPeers(window);
}

// Keep the browser's trusted input separate from renderer navigation requests.
// A script opening a new window cannot request a preview by disposition alone.
class OpenTabData::Interaction
    : public content::WebContentsObserver,
      public content::RenderWidgetHost::InputEventObserver {
 public:
  explicit Interaction(tabs::TabInterface& tab)
      : content::WebContentsObserver(tab.GetContents()),
        pending_restore_(tab.GetContents()->GetUserData(kTabKey) != nullptr),
        discarded_(tab.RegisterWillDiscardContents(
            base::BindRepeating(&Interaction::Reattach,
                                base::Unretained(this)))) {}

  ~Interaction() override = default;

  LinkPress Take() {
    LinkPress press;
    press.pending = mouse_.IsObserving();
    press.modifiers = modifiers_;
    mouse_.Reset();
    // A press focuses its link. A link that wraps can have a focus rectangle
    // that says little about the place of the press.
    const bool pressed = press.pending || base::TimeTicks::Now() - pressed_at_ <
                                              base::Seconds(1);
    press.link = focus_;
    if (pressed && (!focus_.Contains(point_) || focus_.height() > 120))
      press.link = gfx::Rect(point_.x() - 60, point_.y() - 10, 120, 20);
    if (!pressed)
      press.modifiers = 0;
    if (!press.link.IsEmpty()) {
      press.link.Offset(-web_contents()
                             ->GetContainerBounds()
                             .OffsetFromOrigin());
    }
    return press;
  }
  bool pending_restore() const { return pending_restore_; }

 private:
  void Reattach(tabs::TabInterface*,
                content::WebContents*,
                content::WebContents* replacement) {
    mouse_.Reset();
    focus_ = gfx::Rect();
    Observe(replacement);
  }

  void OnFocusChangedInPage(
      const content::FocusedNodeDetails& details) override {
    focus_ = details.node_bounds_in_screen;
  }

  void TitleWasSet(content::NavigationEntry*) override { NotifyTabPeers(); }

  void DidFinishNavigation(content::NavigationHandle* navigation) override {
    if (navigation->IsInPrimaryMainFrame() && navigation->HasCommitted())
      pending_restore_ = false;
    NotifyTabPeers();
  }

  void NotifyTabPeers() {
    if (auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents())) {
      if (auto* window = tab->GetBrowserWindowInterface()) {
        if (auto* spaces = WindowSpaces::MaybeFrom(window)) {
          spaces->NotifyPeers(window);
        }
      }
    }
  }

  void RenderFrameDeleted(content::RenderFrameHost* frame) override {
    if (mouse_.IsObservingSource(frame->GetRenderWidgetHost())) {
      mouse_.Reset();
    }
  }

  // Mouse acknowledgements and OpenURL travel on separate pipes. Let the
  // renderer finish the click before expiring a gesture that didn't navigate.
  // A later input invalidates this callback, so it cannot clear a new click.
  void OnInputEventAck(const content::RenderWidgetHost&,
                       blink::mojom::InputEventResultSource,
                       blink::mojom::InputEventResultState,
                       const blink::WebInputEvent& event) override {
    if (event.GetType() == blink::WebInputEvent::Type::kMouseUp) {
      web_contents()->GetPrimaryMainFrame()->InsertVisualStateCallback(
          base::BindOnce(&Interaction::EndClick, weak_.GetWeakPtr()));
    }
  }

  void EndClick(bool presented) { mouse_.Reset(); }

  void DidGetUserInteraction(const blink::WebInputEvent& event) override {
    weak_.InvalidateWeakPtrs();
    using Input = blink::WebInputEvent;
    mouse_.Reset();
    if (event.GetType() != Input::Type::kMouseDown ||
        static_cast<const blink::WebMouseEvent&>(event).button !=
            blink::WebMouseEvent::Button::kLeft) {
      return;
    }
    auto* tab = tabs::TabInterface::GetFromContents(web_contents());
    auto* window = tab->GetBrowserWindowInterface();
    if (tab->IsSplit() && !tab->IsActivated()) {
      window->GetTabStripModel()->ActivateTab(tab->GetHandle());
    }
    modifiers_ = event.GetModifiers() & (Input::kAltKey | Input::kControlKey |
                                         Input::kMetaKey | Input::kShiftKey);
    point_ = gfx::ToRoundedPoint(
        static_cast<const blink::WebMouseEvent&>(event).PositionInScreen());
    pressed_at_ = base::TimeTicks::Now();
    mouse_.Observe(
        web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost());
  }

  int modifiers_ = 0;
  gfx::Point point_;
  base::TimeTicks pressed_at_;
  gfx::Rect focus_;
  bool pending_restore_;
  base::ScopedObservation<content::RenderWidgetHost,
                          content::RenderWidgetHost::InputEventObserver>
      mouse_{this};
  base::CallbackListSubscription discarded_;
  base::WeakPtrFactory<Interaction> weak_{this};
};

LinkPress OpenTabData::TakeLinkPress() {
  return interaction_->Take();
}

std::vector<tabs::TabInterface*> OpenTabData::peeks() const {
  std::vector<tabs::TabInterface*> open;
  for (const auto& peek : peeks_) {
    if (peek)
      open.push_back(peek.get());
  }
  return open;
}

tabs::TabInterface* OpenTabData::glance() const {
  const auto open = peeks();
  return open.empty() ? nullptr : open.back();
}

void OpenTabData::Attach(tabs::TabInterface* parent,
                         tabs::TabInterface* preview) {
  Detach();
  parent_ = parent->GetWeakPtr();
  From(parent).peeks_.push_back(preview->GetWeakPtr());
  Save(preview);
}

void OpenTabData::Detach() {
  dismissal_.Stop();
  if (parent_) {
    std::erase_if(From(parent_.get()).peeks_, [this](const auto& peek) {
      return !peek || &From(peek.get()) == this;
    });
  }
  parent_.reset();
}

void OpenTabData::Dismiss(base::OnceClosure expired) {
  auto parent = parent_;
  Detach();
  parent_ = parent;
  dismissal_.Start(FROM_HERE, base::Seconds(5), std::move(expired));
}

OpenTabData::OpenTabData(tabs::TabInterface& tab)
    : interaction_(std::make_unique<Interaction>(tab)),
      space_(WindowSpaces::From(tab.GetBrowserWindowInterface())
                 .TakeInsertionSpace()),
      registration_(tab.GetUnownedUserDataHost(), *this) {
  lock_tab_ = tab.GetContents()->GetUserData(kLockTab) != nullptr;
  if (lock_tab_)
    space_.clear();
  auto restored = tab.GetContents()->TakeUserData(kTabKey);
  if (!restored) {
    id_ = base::Uuid::GenerateRandomV4();
    const auto& partition = tab.GetContents()
                                ->GetSiteInstance()
                                ->GetSecurityPrincipal()
                                .GetStoragePartitionConfig();
    if (!partition.is_default() &&
        partition.partition_domain() == kContainerPartitionDomain) {
      container_ = partition.partition_name();
    }
  } else {
    const auto& value = static_cast<RestoredTab*>(restored.get())->data;
    // P2 stored just the UUID. Preserve its identity when upgrading a session.
    if (value.starts_with('{')) {
      auto data =
          base::JSONReader::ReadDict(value, base::JSON_PARSE_RFC).value();
      id_ = base::Uuid::ParseLowercase(*data.FindString("id"));
      space_ = *data.FindString("space");
      if (const auto* container = data.FindString("container");
          container && HasContainer(tab.GetBrowserWindowInterface()->GetProfile(),
                                    *container)) {
        container_ = *container;
      }
      if (const auto* icon = data.FindString("icon"))
        icon_ = *icon;
      if (const auto* label = data.FindString("custom_title"))
        custom_title_ = *label;
      single_left_ = data.FindBool("single_left").value_or(false);
      grid_ = data.FindBool("grid").value_or(false);
      if (const auto* url = data.FindString("pin")) {
        kind_ = space_.empty() ? TabKind::kEssential : TabKind::kPinned;
        pinned_entry_.emplace();
        pinned_entry_->set_index(0);
        pinned_entry_->set_virtual_url(GURL(*url));
        pinned_entry_->set_title(base::UTF8ToUTF16(*data.FindString("title")));
        if (const auto* folder = data.FindString("folder")) {
          folder_ = *folder;
        }
        if (const auto* live_item = data.FindString("live_item")) {
          live_folder_item_id_ = *live_item;
        }
      }
    } else {
      id_ = base::Uuid::ParseLowercase(value);
    }
  }
  CHECK(Index().emplace(id_, tab.GetHandle()).second);
  activated_ = tab.RegisterDidActivate(
      base::BindRepeating([](tabs::TabInterface* active) {
        WindowSpaces::From(active->GetBrowserWindowInterface())
            .calendar_anchor.clear();
        auto now = base::TimeTicks::Now();
        From(active).last_selected_ = now;
        if (auto* parent = From(active).parent()) {
          From(parent).last_selected_ = now;
        }
        WindowSpaces::From(active->GetBrowserWindowInterface())
            .Selected(active);
      }));
  detaching_ = tab.RegisterWillDetach(base::BindRepeating(
      [](tabs::TabInterface* tab, tabs::TabInterface::DetachReason) {
        if (From(tab).folder()) {
          WindowSpaces::From(tab->GetBrowserWindowInterface())
              .ForgetRevealedTab(tab);
        }
      }));
  pinned_ = tab.RegisterPinnedStateChanged(
      base::BindRepeating(&OpenTabData::OnPinned, base::Unretained(this)));
  if (auto* window = tab.GetBrowserWindowInterface()) {
    WindowSpaces::From(window).NotifyPeers(window);
  }
}

OpenTabData::~OpenTabData() {
  const std::string id = id_.AsLowercaseString();
  Index().erase(id_);
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (auto* spaces = WindowSpaces::MaybeFrom(window)) {
      if (spaces->placeholder_tab() == id) {
        spaces->ClearPlaceholder(window);
      } else if (spaces->synced()) {
        spaces->NotifyChanged();
      }
    }
  }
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

std::optional<std::string> OpenTabData::RestoredContainer(
    Profile* profile,
    const std::string& data) {
  if (!data.starts_with('{')) {
    return std::string();
  }
  auto parsed = base::JSONReader::ReadDict(data, base::JSON_PARSE_RFC);
  const auto* container = parsed ? parsed->FindString("container") : nullptr;
  if (container && !container->empty() && !HasContainer(profile, *container)) {
    return std::nullopt;
  }
  return container ? *container : std::string();
}

std::string OpenTabData::Id(const tabs::TabInterface* tab) {
  return From(tab).id_.AsLowercaseString();
}

std::string OpenTabData::Id(content::WebContents* contents) {
  return Id(tabs::TabInterface::GetFromContents(contents));
}

std::string OpenTabData::Serialize(content::WebContents* contents) {
  const auto& data = From(tabs::TabInterface::GetFromContents(contents));
  // Shutdown can snapshot the window before its tabs close. A preview
  // has no independent session identity until it is promoted.
  if (data.parent_ || data.lock_tab_) {
    return kPreview;
  }
  auto row = base::DictValue()
                 .Set("id", data.id_.AsLowercaseString())
                 .Set("space", data.space_);
  if (!data.container_.empty()) {
    row.Set("container", data.container_);
  }
  if (!data.icon_.empty())
    row.Set("icon", data.icon_);
  if (!data.custom_title_.empty())
    row.Set("custom_title", data.custom_title_);
  if (data.grid_) {
    row.Set("grid", true);
    if (data.single_left_) {
      row.Set("single_left", true);
    }
  }
  if (data.pinned_entry_) {
    row.Set("pin", data.pinned_entry_->virtual_url().spec());
    row.Set("title", data.pinned_entry_->title());
  }
  if (data.folder_) {
    row.Set("folder", *data.folder_);
  }
  if (data.live_folder_item_id_) {
    row.Set("live_item", *data.live_folder_item_id_);
  }
  return base::WriteJson(row).value();
}

void OpenTabData::PrepareForInsertion(WindowSpaces& spaces) {
  // A tab detached into a different window can leave its Space behind.
  if (!lock_tab_ && kind_ != TabKind::kEssential && !spaces.Find(space_) &&
      !spaces.Locked(space_)) {
    space_ = spaces.active();
  }
  if (folder_) {
    const auto* folder = spaces.FindFolder(*folder_);
    if (kind_ != TabKind::kPinned || !folder || folder->space != space_) {
      folder_.reset();
    }
  }
}

std::unique_ptr<content::WebContents> OpenTabData::CreateLockTab(
    Profile* profile) {
  content::WebContents::CreateParams params(profile);
  params.initially_hidden = true;
  params.desired_renderer_state =
      content::WebContents::CreateParams::kNoRendererProcess;
  auto blank = content::WebContents::Create(params);
  blank->SetUserData(kLockTab,
                     std::make_unique<base::SupportsUserData::Data>());
  return blank;
}

bool OpenTabData::Locked(const WindowSpaces& spaces) const {
  const auto& owner = parent_ ? From(parent_.get()) : *this;
  return !owner.lock_tab_ && owner.kind_ != TabKind::kEssential &&
         spaces.Locked(owner.space_);
}

bool OpenTabData::BlocksSelection(const WindowSpaces& spaces) const {
  // The saved active tab may have been a transient blank omitted by session
  // restore. Chromium's replacement selection can be from a different Space.
  return Locked(spaces) ||
         (spaces.restoring() && !lock_tab_ &&
          (spaces.restoring_blank() ||
           (spaces.Locked(spaces.active()) && kind_ != TabKind::kEssential)));
}

bool OpenTabData::Visible(const WindowSpaces& spaces) const {
  if (lock_tab_ || Locked(spaces))
    return false;
  if (kind_ != TabKind::kEssential)
    return space_ == spaces.active();
  if (!spaces.separate_essentials()) {
    return true;
  }
  auto active = std::ranges::find(spaces.all(), spaces.active(), &Space::id);
  CHECK(active != spaces.all().end());
  return container_ == active->container ||
         (active->container.empty() &&
          !std::ranges::contains(spaces.all(), container_, &Space::container));
}

std::u16string OpenTabData::Title(const tabs::TabInterface* tab) const {
  return custom_title_.empty() ? tab->GetContents()->GetTitle()
                               : base::UTF8ToUTF16(custom_title_);
}

void OpenTabData::Rename(tabs::TabInterface* tab, std::string title) {
  custom_title_ = base::UTF16ToUTF8(
      base::CollapseWhitespace(base::UTF8ToUTF16(title), false));
  Save(tab);
}

bool OpenTabData::Changed(const tabs::TabInterface* tab) const {
  // A restored pin starts with no change indicator until its first page
  // commits. Unloading later preserves the indicator and the committed URL.
  if (interaction_->pending_restore())
    return false;
  const GURL& url = tab->GetURL();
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

void OpenTabData::SetGrid(tabs::TabInterface* tab, bool grid) {
  if (grid_ != grid || single_left_) {
    single_left_ = false;
    grid_ = grid;
    Save(tab);
  }
}

// Collapse the removed leaf's column only. Two survivors are stacked iff
// they belonged to the same column before removal.
bool OpenTabData::RemoveGridLeaf(const std::vector<tabs::TabInterface*>& panes,
                                 tabs::TabInterface* removed) {
  if (!From(removed).grid()) {
    return false;
  }
  const size_t left = From(removed).single_left() ? 1 : 2;
  const bool lost_left = static_cast<size_t>(std::ranges::find(panes, removed) -
                                             panes.begin()) < left;
  const size_t remaining_left = left - lost_left;
  for (auto* pane : panes) {
    auto& data = From(pane);
    data.grid_ = pane != removed && panes.size() == 4;
    data.single_left_ = data.grid_ && remaining_left == 1;
    data.Save(pane);
  }
  return panes.size() == 3 && remaining_left != 1;
}

void OpenTabData::ApplyIdentity(tabs::TabInterface* tab,
                                const GURL& url,
                                const std::string& title,
                                const std::string& container,
                                const std::string& icon) {
  container_ = container;
  icon_ = icon;
  if (pinned_entry_) {
    pinned_entry_->set_virtual_url(url);
    pinned_entry_->set_title(base::UTF8ToUTF16(title));
  }
  Save(tab);
}

void OpenTabData::SetKind(tabs::TabInterface* tab, TabKind kind) {
  const auto& spaces = WindowSpaces::From(tab->GetBrowserWindowInterface());
  if (lock_tab_ || Locked(spaces) ||
      (kind_ == TabKind::kEssential && spaces.Locked(spaces.active())) ||
      kind == kind_) {
    return;
  }
  if (kind_ == TabKind::kNormal) {
    pinned_entry_.emplace();
    pinned_entry_->set_index(0);
    GURL url = tab->GetContents()->GetVisibleURL();
    pinned_entry_->set_virtual_url(url);
    pinned_entry_->set_title(tab->GetTitle());
  }
  if (kind == TabKind::kNormal) {
    pinned_entry_.reset();
  }
  if (kind != TabKind::kPinned && folder_) {
    WindowSpaces::From(tab->GetBrowserWindowInterface()).ForgetRevealedTab(tab);
    LeaveLiveFolder(tab);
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
  if (pinned == (kind_ != TabKind::kNormal)) {
    return;
  }
  // A detached split still parents its panes, but temporarily loses its
  // pinned ancestor. Only a strip can change their kind and folder.
  for (auto* ancestor = tab->GetParentCollection(); ancestor;
       ancestor = ancestor->GetParentCollection()) {
    if (ancestor->type() == tabs::TabCollection::Type::TABSTRIP) {
      SetKind(tab, pinned ? TabKind::kPinned : TabKind::kNormal);
      return;
    }
  }
}

void OpenTabData::Move(tabs::TabInterface* tab, const std::string& space) {
  auto& spaces = WindowSpaces::From(tab->GetBrowserWindowInterface());
  if (lock_tab_ || Locked(spaces) || spaces.Locked(space))
    return;
  if (folder_) {
    WindowSpaces::From(tab->GetBrowserWindowInterface()).ForgetRevealedTab(tab);
    LeaveLiveFolder(tab);
    folder_.reset();
  }
  space_ = space;
  Save(tab);
}

void OpenTabData::LeaveLiveFolder(tabs::TabInterface* tab) {
  if (!live_folder_item_id_)
    return;
  live_folders::RecordDismissal(tab->GetBrowserWindowInterface()->GetProfile(),
                                *live_folder_item_id_);
  live_folder_item_id_.reset();
}

void OpenTabData::SetFolder(tabs::TabInterface* tab, const Folder* folder) {
  if (!folder || folder_ != folder->id)
    LeaveLiveFolder(tab);
  WindowSpaces::From(tab->GetBrowserWindowInterface()).ForgetRevealedTab(tab);
  folder_ = folder ? std::make_optional(folder->id) : std::nullopt;
  Save(tab);
}

void OpenTabData::SetLiveFolderItemId(tabs::TabInterface* tab,
                                      std::optional<std::string> item_id) {
  live_folder_item_id_ = std::move(item_id);
  Save(tab);
}

}  // namespace open_desktop
