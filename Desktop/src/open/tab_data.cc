#include "open/tab_data.h"

#include "open/crash_loop.h"
#include "open/live_folders.h"
#include "open/sidebar_store.h"
#include "open/tab_actions.h"

#include <algorithm>
#include <map>
#include <utility>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/scoped_multi_source_observation.h"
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
#include "chrome/common/webui_url_constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/focused_node_details.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "services/network/public/mojom/clear_data_filter.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "ui/gfx/geometry/point_conversions.h"

namespace open_desktop {
namespace {

constexpr char kLockTab[] = "open.lock-tab";
constexpr char kSavedTitle[] = "open.saved-title";

struct SavedTitle : base::SupportsUserData::Data {
  explicit SavedTitle(int id) : id(id) {}
  const int id;
};

constexpr char kIntegrationOffersKey[] = "open.integrations.offers";

// Services whose offer a sidebar has shown.
constexpr char kOffersShown[] = "open.integrations.offers_shown";

struct IntegrationOffer {
  std::string service;
  // The tab that visited the service last.
  std::string tab;
};

struct IntegrationOffers : base::SupportsUserData::Data {
  std::vector<IntegrationOffer> pending;

  static IntegrationOffers* For(Profile* profile, bool create) {
    if (!profile || profile->IsOffTheRecord())
      return nullptr;
    auto* data = static_cast<IntegrationOffers*>(
        profile->GetUserData(kIntegrationOffersKey));
    if (!data && create) {
      auto created = std::make_unique<IntegrationOffers>();
      data = created.get();
      profile->SetUserData(kIntegrationOffersKey, std::move(created));
    }
    return data;
  }
};

std::string_view IntegrationServiceForUrl(const GURL& url) {
  if (!url.is_valid() || url.has_username() || url.has_password() ||
      !url.SchemeIs("https")) {
    return {};
  }
  if (url.host() == "calendar.google.com")
    return "google_calendar";
  if (url.host() == "github.com")
    return "github";
  return {};
}

// The sign-in page, and the steps after it such as /sessions/two-factor.
bool IsGitHubSignIn(const GURL& url) {
  return url.SchemeIs("https") && url.host() == "github.com" &&
         (url.path().starts_with("/login") ||
          url.path().starts_with("/session"));
}

bool IntegrationEligibleToOffer(Profile* profile, std::string_view service) {
  if (!profile || profile->IsOffTheRecord())
    return false;
  auto* prefs = profile->GetPrefs();
  if (!prefs)
    return false;
  if (service == "google_calendar") {
    const bool enabled =
        prefs->GetBoolean("open.integrations.enabled") &&
        prefs->GetBoolean("open.integrations.google_calendar.enabled");
    const bool prompted =
        prefs->GetBoolean("open.integrations.google_calendar.prompted");
    return !enabled && !prompted;
  }
  if (service == "github") {
    return !prefs->GetBoolean("open.integrations.github.enabled") &&
           !prefs->GetBoolean("open.integrations.github.prompted");
  }
  return false;
}

void NotifyProfileSidebars(Profile* profile) {
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
        window->GetProfile() != profile) {
      continue;
    }
    if (auto* spaces = WindowSpaces::MaybeFrom(window);
        spaces && !spaces->little() && !spaces->closing()) {
      spaces->NotifyChanged();
    }
  }
}

void MaybeOfferIntegration(content::WebContents* contents, const GURL& url) {
  if (!contents)
    return;
  auto* profile = Profile::FromBrowserContext(contents->GetBrowserContext());
  if (!profile || profile->IsOffTheRecord())
    return;
  const std::string_view service = IntegrationServiceForUrl(url);
  if (service.empty() || !IntegrationEligibleToOffer(profile, service))
    return;
  // "Turn On" pins the tab, so only a tab of the sidebar can bring the offer.
  auto* tab = tabs::TabInterface::MaybeGetFromContents(contents);
  auto* window = tab ? tab->GetBrowserWindowInterface() : nullptr;
  const auto* spaces = window ? WindowSpaces::MaybeFrom(window) : nullptr;
  if (!spaces || spaces->little() ||
      window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      OpenTabData::From(tab).parent())
    return;
  auto& pending = IntegrationOffers::For(profile, /*create=*/true)->pending;
  auto offer = std::ranges::find(pending, service, &IntegrationOffer::service);
  if (offer != pending.end()) {
    offer->tab = OpenTabData::Id(tab);
    return;
  }
  if (profile->GetPrefs()->GetDict(kOffersShown).contains(service))
    return;
  pending.push_back({std::string(service), OpenTabData::Id(tab)});
  NotifyProfileSidebars(profile);
}

using OpenTabIndex =
    std::map<std::pair<const Profile*, OpenTabId>, tabs::TabHandle>;
OpenTabIndex& Index() {
  static base::NoDestructor<OpenTabIndex> index;
  return *index;
}

// Session restore constructs WebContents before it constructs the TabModel.
struct RestoredTab : base::SupportsUserData::Data {
  explicit RestoredTab(base::DictValue value) : data(std::move(value)) {}
  base::DictValue data;
};

base::TimeDelta use_clock_offset;

}  // namespace

base::Time UseClock() {
  return base::Time::Now() + use_clock_offset;
}

void AdvanceUseClock(base::TimeDelta delta) {
  use_clock_offset += delta;
}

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
  if (auto* store = SidebarStore::For(profile))
    store->ReleaseStoredPins(id, /*keep=*/false);
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetProfile() != profile) {
      continue;
    }
    if (auto* spaces = WindowSpaces::MaybeFrom(window)) {
      spaces->ClearContainer(window, id);
    }
  }
  // The configuration needs the container's record.
  auto* partition = profile->GetStoragePartition(
      ContainerStoragePartitionConfig(profile, id));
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
  partition->ClearData(content::StoragePartition::REMOVE_DATA_MASK_ALL,
                       blink::StorageKey(), base::Time(), base::Time::Max(),
                       base::DoNothing());
  partition->GetNetworkContext()->ClearHttpCache(
      base::Time(), base::Time::Max(), nullptr, base::DoNothing());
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
    active_ = original.active_;
    folders_ = original.folders_;
    for (auto& folder : folders_)
      folder.revealed.clear();
  }
  if (window->GetType() == BrowserWindowInterface::TYPE_NORMAL) {
    if (auto* store = SidebarStore::For(window->GetProfile()))
      store->Open(window);
  }
}

bool WindowSpaces::Shares(BrowserWindowInterface* window) const {
  return synced_ && window->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
         SidebarStore::For(window->GetProfile());
}

std::vector<std::string>& WindowSpaces::Order(BrowserWindowInterface* window) {
  return Shares(window) ? SidebarStore::For(window->GetProfile())->order
                        : order_;
}

void WindowSpaces::Adopt(BrowserWindowInterface* window,
                         const base::DictValue& document) {
  spaces_ = ReadSpaces(window->GetProfile(), *document.FindList("spaces"));
  folders_ = ReadFolders(*document.FindList("folders"));
  active_ = *document.FindString("active");
  auto* strip = window->GetTabStripModel();
  if (strip->empty())
    return;
  for (auto* tab : *strip)
    OpenTabData::From(tab).PrepareForInsertion(*this);
  Save(window);
}

void WindowSpaces::AdoptNew(BrowserWindowInterface* window,
                            const base::DictValue& document) {
  const auto spaces =
      ReadSpaces(window->GetProfile(), *document.FindList("spaces"));
  const auto folders = ReadFolders(*document.FindList("folders"));
  auto owners = Peers(window);
  owners.push_back(window);
  for (auto* owner : owners) {
    auto& state = From(owner);
    for (const auto& space : spaces) {
      if (!state.Find(space.id))
        state.spaces_.push_back(space);
    }
    for (const auto& folder : folders) {
      if (!state.FindFolder(folder.id))
        state.folders_.push_back(folder);
    }
  }
  // Save notifies peer observers, so update every window first.
  for (auto* owner : owners)
    From(owner).Save(owner);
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
  // The blank under the preview is now what the window shows.
  auto* active = window->GetTabStripModel()->GetActiveTab();
  if (active && OpenTabData::From(active).lock_tab() && !Locked(active_))
    empty_selection_ = true;
  changed_.Notify();
  NotifyPeers(window);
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

void WindowSpaces::SaveFolders(BrowserWindowInterface* window) {
  // A split can move to another strip at any time. Publish its entire ancestry
  // before notifying either sidebar. Revealed rows belong to the window and
  // are not part of the shared record.
  for (auto* target : Peers(window)) {
    auto& peer = From(target);
    for (const auto& folder : folders_) {
      if (!peer.Find(folder.space))
        continue;
      if (auto* copy = peer.FindMutableFolder(folder.id)) {
        copy->name = folder.name;
        copy->space = folder.space;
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
  }
  Save(window);
}

void WindowSpaces::MoveFolder(BrowserWindowInterface* window,
                              const std::string& id,
                              const std::string& space,
                              const Folder* parent) {
  auto* root = FindMutableFolder(id);
  root->parent = parent ? std::make_optional(parent->id) : std::nullopt;
  for (auto& folder : folders_) {
    for (const Folder* ancestor = &folder; ancestor;
         ancestor = ancestor->parent ? FindFolder(*ancestor->parent) : nullptr) {
      if (ancestor == root) {
        folder.space = space;
        break;
      }
    }
  }
  SaveFolders(window);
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
  SaveFolders(window);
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
  const bool live = folder->is_live_folder;
  for (auto* owner : peers)
    std::erase_if(From(owner).folders_,
                  [&](const Folder& f) { return f.id == id; });
  SaveFolders(window);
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
  SaveFolders(window);
  return folders_.back().id;
}

void WindowSpaces::RenameFolder(BrowserWindowInterface* window,
                                const std::string& id,
                                std::string name) {
  auto* folder = FindMutableFolder(id);
  base::TrimWhitespaceASCII(name, base::TRIM_ALL, &name);
  folder->name = name.empty() ? "Folder" : std::move(name);
  SaveFolders(window);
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
  SaveFolders(window);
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
  SaveFolders(window);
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

void WindowSpaces::PreviewSpaceTheme(BrowserWindowInterface* window,
                                     const std::string& id,
                                     const std::string& theme_json) {
  if (auto* match = Find(id)) {
    match->theme_json = theme_json;
    frame_blend.changed.Notify();
    changed_.Notify();
  }
  for (auto* peer : Peers(window)) {
    auto& other = From(peer);
    if (auto* match = other.Find(id)) {
      match->theme_json = theme_json;
      other.frame_blend.changed.Notify();
      other.changed_.Notify();
    }
  }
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
  if (arranging_)
    return index;
  if (!pinned.value_or(false) && spaces_.size() == 1 && moving == -1 &&
      OpenTabData::From(tab).kind() == TabKind::kNormal) {
    return index;
  }
  // OnPinned runs inside the native move. Use the final kind now, while the
  // tab still belongs to its old collection.
  const auto& moved = OpenTabData::From(tab);
  const bool pin = pinned.value_or(moved.kind() != TabKind::kNormal);
  auto rank = [this](TabKind kind, const std::string& space) {
    const auto position =
        std::ranges::find(spaces_, space, &Space::id) - spaces_.begin();
    return std::pair(kind == TabKind::kNormal,
                     kind == TabKind::kEssential ? -1 : position);
  };
  const auto target =
      pin == (moved.kind() != TabKind::kNormal)
          ? rank(moved.kind(), moved.space())
          : rank(pin ? TabKind::kPinned : TabKind::kNormal,
                 moved.kind() == TabKind::kEssential ? active_ : moved.space());
  // The folders around a tab, from the outermost to its own.
  using Path = std::vector<std::string>;
  auto path = [this](const OpenTabData& data) {
    Path ids;
    for (auto id = data.folder(); id; id = FindFolder(*id)->parent)
      ids.insert(ids.begin(), *id);
    return ids;
  };
  int start = 0;
  std::vector<Path> section;
  int i = -1;
  // GetTabAtIndex() counts from the first tab at each call.
  for (auto* other_tab : strip) {
    if (++i >= moving && i < moving + moving_count)
      continue;
    const auto& data = OpenTabData::From(other_tab);
    const auto other = rank(data.kind(), data.space());
    start += other < target;
    if (other == target)
      section.push_back(path(data));
  }
  const int end = start + static_cast<int>(section.size());
  index = std::clamp(index, start, end);
  if (!pin || moved.kind() == TabKind::kEssential)
    return index;

  // The tabs of a folder stay together. Take the nearest place that keeps the
  // tab with its own folders and outside all others.
  const Path own = path(moved);
  auto fits = [&](size_t gap) {
    const Path above = gap ? section[gap - 1] : Path();
    const Path below = gap < section.size() ? section[gap] : Path();
    const auto shared = std::ranges::mismatch(above, below).in1 - above.begin();
    if (std::ranges::mismatch(own, above).in2 - above.begin() < shared)
      return false;
    return std::ranges::all_of(own, [&](const std::string& id) {
      auto has = [&](const Path& ids) { return std::ranges::contains(ids, id); };
      return has(above) || has(below) || std::ranges::none_of(section, has);
    });
  };
  for (int distance = 0; distance <= end - start; ++distance) {
    for (int place : {index - distance, index + distance}) {
      if (place >= start && place <= end && fits(place - start))
        return place;
    }
  }
  return index;
}

void WindowSpaces::ShowSplitLimit() {
  split_limit_callbacks_.Notify();
  changed_.Notify();
}

base::CallbackListSubscription WindowSpaces::ObserveSplitLimit(
    base::RepeatingClosure callback) {
  return split_limit_callbacks_.Add(std::move(callback));
}

bool WindowSpaces::KeepSpace(BrowserWindowInterface* window,
                             const std::vector<tabs::TabInterface*>& leaving) {
  if (closing_ || transferring_ || restoring_ || little_ || Locked(active_) ||
      window->GetType() != BrowserWindowInterface::TYPE_NORMAL)
    return false;
  bool shows_leaving = false, others = false, blank = false;
  for (auto* tab : *window->GetTabStripModel()) {
    const auto& data = OpenTabData::From(tab);
    const bool goes =
        std::ranges::contains(leaving, tab) ||
        (data.parent() && std::ranges::contains(leaving, data.parent()));
    if (goes) {
      shows_leaving |= tab->IsActivated();
    } else if (data.lock_tab()) {
      blank = true;
    } else if (!data.parent()) {
      if (data.Visible(*this))
        return false;
      others = true;
    }
  }
  if (!shows_leaving || !others)
    return false;
  // The page can refuse to close.
  PostDiscardUnusedBlank(window);
  return !blank;
}

void WindowSpaces::PostDiscardUnusedBlank(BrowserWindowInterface* window) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<BrowserWindowInterface> win) {
                       if (auto* spaces = WindowSpaces::MaybeFrom(win.get()))
                         spaces->DiscardUnusedBlank(win.get());
                     },
                     window->GetWeakPtr()));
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
    if (!empty_selection_ && !Locked(active_) && placeholder_tab_.empty() &&
        !crash_hold_) {
      empty_selection_ = true;
      Save(tab->GetBrowserWindowInterface());
    }
    return;
  }
  const bool replaced_preview = !placeholder_tab_.empty();
  placeholder_tab_.clear();
  const bool replaced_hold = std::exchange(crash_hold_, false);
  if (replaced_hold) {
    crash_hold_tab_.clear();
  }
  auto* browser = tab->GetBrowserWindowInterface();
  if (std::exchange(empty_selection_, false) || replaced_preview ||
      replaced_hold) {
    // DidActivate runs inside the strip's mutation guard. Retire the blank
    // afterwards so it cannot keep a window alive after its last real tab.
    PostDiscardUnusedBlank(browser);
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
  } else {
    lock_state.settle.Stop();
    lock_state.waiting_for.clear();
    active_ = data.space();
  }
  Find(active_)->last_tab = OpenTabData::Id(tab);
  RevealSelectedTab(tab, true);
  Save(tab->GetBrowserWindowInterface());
}

ExtraData WindowSpaces::Serialize(BrowserWindowInterface* window) const {
  base::DictValue last;
  for (const auto& space : spaces_) {
    if (!space.last_tab.empty())
      last.Set(space.id, space.last_tab);
  }
  // Chromium maps an omitted blank to index zero, which can also be an
  // intentionally selected Essential. Keep the protected Space's last tab.
  auto* active = window->GetTabStripModel()->GetActiveTab();
  const bool locked_blank =
      Locked(active_) && active && OpenTabData::From(active).lock_tab();
  auto state = base::DictValue()
                   .Set("synced", synced_)
                   .Set("active", active_)
                   .Set("empty_selection", empty_selection_)
                   .Set("locked_blank", locked_blank)
                   .Set("last", std::move(last));
  // The sidebar store has these for a window that shares its sidebar. Without
  // its file on disk, the session is the only copy.
  const auto* store =
      Shares(window) ? SidebarStore::For(window->GetProfile()) : nullptr;
  if (!store || !store->durable()) {
    base::ListValue order;
    for (const auto& id : store ? store->order : order_)
      order.Append(id);
    state.Set("spaces", WriteSpaces(spaces_));
    state.Set("folders", WriteFolders(folders_));
    state.Set("order", std::move(order));
  }
  return WriteRecord(kWindowKey, state);
}

void WindowSpaces::Restore(BrowserWindowInterface* window,
                           const ExtraData& extra_data) {
  // The start page that a restore replaces is not a part of the session.
  empty_selection_ = false;
  const auto record = ReadWindowRecord(extra_data);
  if (!record.has_value()) {
    if (record.error() == NoRecord::kMalformed) {
      LOG(ERROR) << "Keeping a damaged window separate from the shared sidebar";
      synced_ = false;
      // Initialize() may already have copied the shared sidebar.
      spaces_ = {{base::Uuid::GenerateRandomV4().AsLowercaseString(), "Space",
                  std::nullopt, "", ""}};
      active_ = spaces_.front().id;
      folders_.clear();
    }
    return;
  }
  const auto& state = *record;
  synced_ = *state.FindBool("synced");
  const auto* spaces = state.FindList("spaces");
  const auto* store =
      Shares(window) ? SidebarStore::For(window->GetProfile()) : nullptr;
  if (spaces && (!store || !store->document())) {
    spaces_ = ReadSpaces(window->GetProfile(), *spaces);
    folders_ = ReadFolders(*state.FindList("folders"));
    auto& ids = Order(window);
    ids.clear();
    for (const auto& id : *state.FindList("order"))
      ids.push_back(id.GetString());
  }
  if (const auto* active = state.FindString("active"); Find(*active))
    active_ = *active;
  else if (!Find(active_))
    active_ = spaces_.front().id;
  const auto* last = state.FindDict("last");
  for (auto& space : spaces_) {
    if (const auto* id = last->FindString(space.id))
      space.last_tab = *id;
  }
  empty_selection_ = state.FindBool("empty_selection").value_or(false);
  restoring_blank_ =
      empty_selection_ ||
      (Locked(active_) && state.FindBool("locked_blank").value_or(false));
}

void WindowSpaces::BeginRestore(BrowserWindowInterface* window,
                                const ExtraData& extra_data) {
  restoring_ = true;
  Restore(window, extra_data);
  const bool hold_loads = CrashLoop::HoldLoads(window->GetProfile());
  if (hold_loads) {
    crash_hold_ = true;
    crash_hold_tab_.clear();
  }
  if (empty_selection_ || HasLockedSpace() || hold_loads)
    EnsureBlank(window, empty_selection_ || Locked(active_) || hold_loads);
}

bool WindowSpaces::Synced(const ExtraData& extra_data) {
  const auto state = ReadWindowRecord(extra_data);
  return state.has_value() ? *state->FindBool("synced")
                           : state.error() == NoRecord::kAbsent;
}

void WindowSpaces::Reopen(BrowserWindowInterface* window,
                          const ExtraData& extra_data) {
  Restore(window, extra_data);
  // The caller selects a tab.
  empty_selection_ = false;
  restoring_blank_ = false;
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
    // The window can have had only the blank, under a preview of another tab.
    if (OpenTabData::From(active).lock_tab() && !Locked(active_) &&
        !crash_hold_)
      empty_selection_ = true;
    // A restored selection should be visible without changing the saved
    // collapse state.
    if (crash_hold_ && !crash_hold_tab_.empty()) {
      if (auto* held =
              OpenTabData::Find(window->GetProfile(), crash_hold_tab_)) {
        RevealSelectedTab(held, false);
      }
    } else {
      RevealSelectedTab(active, false);
    }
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
    for (const auto& [key, piece] : Serialize(window))
      service->AddWindowExtraData(window->GetSessionID(), key.c_str(), piece);
  }
  if (Shares(window))
    SidebarStore::For(window->GetProfile())->Changed();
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
    press.pending = std::exchange(pending_, false);
    press.modifiers = modifiers_;
    // A press focuses its link. A link that wraps can have a focus rectangle
    // that says little about the place of the press.
    press.link = focus_;
    if (point_ && (!focus_.Contains(*point_) || focus_.height() > 120))
      press.link = gfx::Rect(point_->x() - 60, point_->y() - 10, 120, 20);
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
    EndClick(/*presented=*/false);
    point_.reset();
    focus_ = gfx::Rect();
    Observe(replacement);
  }

  void OnFocusChangedInPage(
      const content::FocusedNodeDetails& details) override {
    focus_ = details.node_bounds_in_screen;
  }

  void TitleWasSet(content::NavigationEntry* entry) override {
    // SessionTabHelper saves the navigation before a late title arrives.
    // Skip the blank start page and save only the first title per entry.
    auto& controller = web_contents()->GetController();
    if (entry && entry == controller.GetLastCommittedEntry() &&
        !entry->IsInitialEntry() && !entry->GetURL().IsAboutBlank() &&
        !entry->GetTitle().empty()) {
      const auto* saved =
          static_cast<SavedTitle*>(entry->GetUserData(kSavedTitle));
      if (!saved || saved->id != entry->GetUniqueID()) {
        // Mark before notifying observers, including any reentrant updates.
        entry->SetUserData(kSavedTitle,
                           std::make_unique<SavedTitle>(entry->GetUniqueID()));
        controller.NotifyEntryChanged(entry);
      }
    }
    NotifyTabPeers();
  }

  void DidFinishNavigation(content::NavigationHandle* navigation) override {
    if (!navigation->IsInPrimaryMainFrame()) {
      return;
    }
    if (navigation->HasCommitted()) {
      pending_restore_ = false;
      if (!navigation->IsErrorPage()) {
        MaybeOfferIntegration(web_contents(), navigation->GetURL());
        if (IsGitHubSignIn(navigation->GetPreviousPrimaryMainFrameURL()) &&
            !IsGitHubSignIn(navigation->GetURL())) {
          auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents());
          auto* profile =
              Profile::FromBrowserContext(web_contents()->GetBrowserContext());
          if (tab && !profile->IsOffTheRecord())
            live_folders::OnGitHubSignIn(profile, From(tab).container());
        }
      }
    }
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
    // A frame of the same process shares the widget of its parent.
    auto* widget = frame->GetRenderWidgetHost();
    if ((!frame->GetParent() ||
         frame->GetParent()->GetRenderWidgetHost() != widget) &&
        widgets_.IsObservingSource(widget)) {
      widgets_.RemoveObservation(widget);
    }
  }

  // A click has the modifiers of its release.
  void OnInputEvent(const content::RenderWidgetHost&,
                    const blink::WebInputEvent& event,
                    InputEventSource) override {
    if (event.GetType() == blink::WebInputEvent::Type::kMouseUp)
      modifiers_ = Modifiers(event);
  }

  // Mouse acknowledgements and OpenURL travel on separate pipes. Let the
  // renderer finish the click before expiring a gesture that didn't navigate.
  // A later input invalidates this callback, so it cannot clear a new click.
  void OnInputEventAck(const content::RenderWidgetHost& widget,
                       blink::mojom::InputEventResultSource,
                       blink::mojom::InputEventResultState,
                       const blink::WebInputEvent& event) override {
    if (event.GetType() != blink::WebInputEvent::Type::kMouseUp)
      return;
    // The frame with the click can have a renderer of its own.
    web_contents()->GetPrimaryMainFrame()->ForEachRenderFrameHostWithAction(
        [&](content::RenderFrameHost* frame) {
          if (frame->GetRenderWidgetHost() != &widget)
            return content::RenderFrameHost::FrameIterationAction::kContinue;
          frame->InsertVisualStateCallback(
              base::BindOnce(&Interaction::EndClick, weak_.GetWeakPtr()));
          return content::RenderFrameHost::FrameIterationAction::kStop;
        });
  }

  void EndClick(bool presented) {
    pending_ = false;
    widgets_.RemoveAllObservations();
  }

  static int Modifiers(const blink::WebInputEvent& event) {
    using Input = blink::WebInputEvent;
    return event.GetModifiers() & (Input::kAltKey | Input::kControlKey |
                                   Input::kMetaKey | Input::kShiftKey);
  }

  void DidGetUserInteraction(const blink::WebInputEvent& event) override {
    weak_.InvalidateWeakPtrs();
    auto* tab = tabs::TabInterface::GetFromContents(web_contents());
    From(tab).Use(tab);
    EndClick(/*presented=*/false);
    modifiers_ = Modifiers(event);
    point_.reset();
    if (event.GetType() != blink::WebInputEvent::Type::kMouseDown ||
        static_cast<const blink::WebMouseEvent&>(event).button !=
            blink::WebMouseEvent::Button::kLeft) {
      return;
    }
    auto* window = tab->GetBrowserWindowInterface();
    if (tab->IsSplit() && !tab->IsActivated()) {
      window->GetTabStripModel()->ActivateTab(tab->GetHandle());
    }
    point_ = gfx::ToRoundedPoint(
        static_cast<const blink::WebMouseEvent&>(event).PositionInScreen());
    pending_ = true;
    web_contents()->GetPrimaryMainFrame()->ForEachRenderFrameHost(
        [this](content::RenderFrameHost* frame) {
          auto* widget = frame->GetRenderWidgetHost();
          if (frame->IsRenderFrameLive() && !widgets_.IsObservingSource(widget))
            widgets_.AddObservation(widget);
        });
  }

  bool pending_ = false;
  // Of the last input.
  int modifiers_ = 0;
  // On the screen, if the last input was a left click.
  std::optional<gfx::Point> point_;
  gfx::Rect focus_;
  bool pending_restore_;
  // Every widget of the page during a left click.
  base::ScopedMultiSourceObservation<
      content::RenderWidgetHost,
      content::RenderWidgetHost::InputEventObserver>
      widgets_{this};
  base::CallbackListSubscription discarded_;
  base::WeakPtrFactory<Interaction> weak_{this};
};

LinkPress OpenTabData::TakeLinkPress() {
  return interaction_->Take();
}

std::vector<tabs::TabInterface*> OpenTabData::peeks() const {
  std::vector<tabs::TabInterface*> open;
  for (const auto& peek : peeks_) {
    if (peek && !From(peek.get()).dismissed())
      open.push_back(peek.get());
  }
  return open;
}

tabs::TabInterface* OpenTabData::glance() const {
  const auto open = peeks();
  return open.empty() ? nullptr : open.back();
}

OpenTabData::OpenTabData(tabs::TabInterface& tab)
    : interaction_(std::make_unique<Interaction>(tab)),
      profile_(tab.GetBrowserWindowInterface()->GetProfile()),
      space_(WindowSpaces::From(tab.GetBrowserWindowInterface())
                 .TakeInsertionSpace()),
      registration_(tab.GetUnownedUserDataHost(), *this) {
  const std::string insertion_space = space_;
  lock_tab_ = IsLockTab(tab.GetContents());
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
    const auto& data = static_cast<RestoredTab*>(restored.get())->data;
    id_ = base::Uuid::ParseLowercase(*data.FindString("id"));
    space_ = *data.FindString("space");
    // A pin stays with a deleted container until the user decides. A normal
    // tab only comes from a closed tab or an old session.
    if (const auto* container = data.FindString("container");
        container &&
        (data.contains("pin") || HasContainer(profile_, *container))) {
      container_ = *container;
    }
    if (const auto* icon = data.FindString("icon"))
      icon_ = *icon;
    if (const auto* label = data.FindString("custom_title"))
      custom_title_ = *label;
    if (auto used = data.FindDouble("used")) {
      // A time from before the first Open Desktop or from the future is a
      // wrong clock or a damaged record. That tab counts as used now.
      constexpr base::Time kFirst =
          base::Time::FromSecondsSinceUnixEpoch(1796083200);  // 2026-12-01
      const auto time = base::Time::FromSecondsSinceUnixEpoch(*used);
      if (time >= kFirst && time < last_used_)
        last_used_ = time;
    }
    single_left_ = data.FindBool("single_left").value_or(false);
    grid_ = data.FindBool("grid").value_or(false);
    if (const auto* url = data.FindString("pin")) {
      kind_ = space_.empty() ? TabKind::kEssential : TabKind::kPinned;
      pinned_entry_.emplace();
      pinned_entry_->set_index(0);
      pinned_entry_->set_virtual_url(GURL(*url));
      pinned_entry_->set_title(base::UTF8ToUTF16(*data.FindString("title")));
      if (const auto* folder = data.FindString("folder"))
        folder_ = *folder;
      if (const auto* live_item = data.FindString("live_item"))
        live_folder_item_id_ = *live_item;
    }
  }
  if (Index().contains({profile_, id_})) {
    // A record can outlive its tab, for example in the list of recently closed
    // tabs. The open tab keeps the identity. This one is a new normal tab.
    id_ = base::Uuid::GenerateRandomV4();
    kind_ = TabKind::kNormal;
    pinned_entry_.reset();
    folder_.reset();
    live_folder_item_id_.reset();
    if (space_.empty())
      space_ = insertion_space;
  }
  Index().emplace(std::pair(profile_.get(), id_), tab.GetHandle());
  activated_ = tab.RegisterDidActivate(
      base::BindRepeating([](tabs::TabInterface* active) {
        WindowSpaces::From(active->GetBrowserWindowInterface())
            .calendar_anchor.clear();
        auto now = base::TimeTicks::Now();
        From(active).last_selected_ = now;
        if (auto* parent = From(active).parent()) {
          From(parent).last_selected_ = now;
        }
        From(active).Use(active);
        WindowSpaces::From(active->GetBrowserWindowInterface())
            .Selected(active);
      }));
  // The time on screen counts. A tab that was open all day is not old.
  hiding_ = tab.RegisterWillBecomeHidden(base::BindRepeating(
      [](tabs::TabInterface* hidden) { From(hidden).Use(hidden); }));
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

namespace {

// A closing window shows nothing new. A new tab can have the id by now.
void TabGone(const std::string& id) {
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    auto* spaces = WindowSpaces::MaybeFrom(window);
    if (!spaces || spaces->closing() || window->GetTabStripModel()->empty())
      continue;
    if (spaces->placeholder_tab() == id &&
        !OpenTabData::Find(window->GetProfile(), id)) {
      spaces->ClearPlaceholder(window);
    } else if (spaces->synced()) {
      spaces->NotifyChanged();
    }
  }
}

}  // namespace

OpenTabData::~OpenTabData() {
  Index().erase({profile_, id_});
  // The closing tab is still in its strip here, but nobody can find it by its
  // id any more. The windows look at their tabs again when it has left.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&TabGone, id_.AsLowercaseString()));
}

OpenTabData& OpenTabData::From(tabs::TabInterface* tab) {
  return *Get(tab->GetUnownedUserDataHost());
}

const OpenTabData& OpenTabData::From(const tabs::TabInterface* tab) {
  return *Get(tab->GetUnownedUserDataHost());
}

tabs::TabInterface* OpenTabData::Find(const Profile* profile,
                                      const std::string& id) {
  auto it = Index().find({profile, base::Uuid::ParseLowercase(id)});
  return it == Index().end() ? nullptr : it->second.Get();
}

tabs::TabInterface* OpenTabData::Find(const std::string& id) {
  const auto uuid = base::Uuid::ParseLowercase(id);
  tabs::TabInterface* found = nullptr;
  for (const auto& [key, handle] : Index()) {
    if (key.second != uuid)
      continue;
    if (found)
      return nullptr;
    found = handle.Get();
  }
  return found;
}

void OpenTabData::TakeNewId(tabs::TabInterface* tab) {
  Index().erase({profile_, id_});
  id_ = base::Uuid::GenerateRandomV4();
  Index().emplace(std::pair(profile_.get(), id_), tab->GetHandle());
  Save(tab);
}

bool OpenTabData::UnusedNewTab(tabs::TabInterface* tab) {
  const auto& data = From(tab);
  const GURL url = tab->GetContents()->GetVisibleURL();
  return data.kind_ == TabKind::kNormal && !tab->IsSplit() && !data.glance() &&
         tab->GetContents()->GetController().GetEntryCount() <= 1 &&
         (url == chrome::kChromeUINewTabURL ||
          url == chrome::kChromeUINewTabPageURL);
}

bool OpenTabData::LeavesNoHistory(content::WebContents* contents) {
  auto* tab = tabs::TabInterface::GetFromContents(contents);
  auto* window = tab->GetBrowserWindowInterface();
  const auto& spaces = WindowSpaces::From(window);
  return spaces.closing() && spaces.Shares(window) &&
         (From(tab).kind_ != TabKind::kNormal ||
          (UnusedNewTab(tab) && !spaces.Peers(window).empty()));
}

void OpenTabData::StageRestore(content::WebContents* contents,
                               const ExtraData& data) {
  if (auto row = ReadTabRecord(data); row.has_value()) {
    contents->SetUserData(kTabKey,
                          std::make_unique<RestoredTab>(*std::move(row)));
  } else if (row.error() == NoRecord::kMalformed) {
    LOG(ERROR) << "Ignoring the damaged session record of a tab";
  }
}

std::optional<std::string> OpenTabData::RestoredContainer(
    Profile* profile,
    const ExtraData& data) {
  const auto row = ReadTabRecord(data);
  if (!row.has_value()) {
    return row.error() == NoRecord::kAbsent ? std::make_optional<std::string>()
                                            : std::nullopt;
  }
  const auto* container = row->FindString("container");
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

bool OpenTabData::IsOpen(const Profile* profile, const ExtraData& extra_data) {
  const auto row = ReadTabRecord(extra_data);
  return row.has_value() && Find(profile, *row->FindString("id"));
}

ExtraData OpenTabData::Serialize(content::WebContents* contents, bool closed) {
  auto* tab = tabs::TabInterface::GetFromContents(contents);
  const auto& data = From(tab);
  // Shutdown can snapshot the window before its tabs close. A preview
  // has no independent session identity until it is promoted.
  if (data.parent_ || data.lock_tab_) {
    return {{kTabKey, kPreview}};
  }
  auto* window = tab->GetBrowserWindowInterface();
  if (!closed && data.kind_ != TabKind::kNormal &&
      WindowSpaces::From(window).Shares(window) &&
      SidebarStore::For(window->GetProfile())->durable()) {
    auto row = base::DictValue()
                   .Set("id", data.id_.AsLowercaseString())
                   .Set("space", data.space_);
    if (!data.container_.empty())
      row.Set("container", data.container_);
    return WriteRecord(kTabKey, row);
  }
  auto row = data.Record();
  if (!closed && data.kind_ == TabKind::kNormal)
    row.Set("used", data.last_used_.InSecondsFSinceUnixEpoch());
  return WriteRecord(kTabKey, row);
}

static void SaveSession(tabs::TabInterface* tab) {
  auto* window = tab->GetBrowserWindowInterface();
  if (auto* service = SessionServiceFactory::GetForProfileIfExisting(
          window->GetProfile())) {
    const auto id = sessions::SessionTabHelper::IdForTab(tab->GetContents());
    for (const auto& [key, piece] : OpenTabData::Serialize(tab->GetContents()))
      service->AddTabExtraData(window->GetSessionID(), id, key.c_str(), piece);
  }
}

void OpenTabData::Use(tabs::TabInterface* tab) {
  const base::Time now = UseClock();
  if (parent_)
    From(parent_.get()).Use(parent_.get());
  if (now - last_used_ >= base::Minutes(1))
    SetLastUsed(tab, now);
  else
    last_used_ = now;
}

void OpenTabData::SetLastUsed(tabs::TabInterface* tab, base::Time time) {
  last_used_ = time;
  if (kind_ != TabKind::kNormal)
    return;
  // Only the session file reads this. The sidebar did not change.
  SaveSession(tab);
}

base::DictValue OpenTabData::Record() const {
  auto row = base::DictValue()
                 .Set("id", id_.AsLowercaseString())
                 .Set("space", space_);
  if (!container_.empty()) {
    row.Set("container", container_);
  }
  if (!icon_.empty())
    row.Set("icon", icon_);
  if (!custom_title_.empty())
    row.Set("custom_title", custom_title_);
  if (grid_) {
    row.Set("grid", true);
    if (single_left_) {
      row.Set("single_left", true);
    }
  }
  if (pinned_entry_) {
    row.Set("pin", pinned_entry_->virtual_url().spec());
    row.Set("title", pinned_entry_->title());
  }
  if (folder_) {
    row.Set("folder", *folder_);
  }
  if (live_folder_item_id_) {
    row.Set("live_item", *live_folder_item_id_);
  }
  return row;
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

bool OpenTabData::IsLockTab(const content::WebContents* contents) {
  return contents->GetUserData(kLockTab) != nullptr;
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
          (spaces.restoring_blank() || spaces.crash_hold() ||
           (spaces.Locked(spaces.active()) && kind_ != TabKind::kEssential)));
}

bool OpenTabData::Visible(const WindowSpaces& spaces) const {
  return VisibleIn(spaces, spaces.active());
}

bool OpenTabData::VisibleIn(const WindowSpaces& spaces,
                            const std::string& space) const {
  if (lock_tab_ || Locked(spaces))
    return false;
  if (kind_ != TabKind::kEssential)
    return space_ == space;
  if (!spaces.separate_essentials()) {
    return true;
  }
  auto active = std::ranges::find(spaces.all(), space, &Space::id);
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
  if (pending_restore())
    return false;
  const GURL& url = tab->GetURL();
  return kind_ == TabKind::kPinned && !url.is_empty() && !url.IsAboutBlank() &&
         !pinned_entry_->virtual_url().EqualsIgnoringRef(url);
}

bool OpenTabData::pending_restore() const {
  return interaction_->pending_restore();
}

void OpenTabData::Save(tabs::TabInterface* tab) {
  auto* window = tab->GetBrowserWindowInterface();
  SaveSession(tab);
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

bool OpenTabData::MissingContainer(tabs::TabInterface* tab) const {
  return !container_.empty() && (!HasContainer(profile_, container_) ||
                                 tab->GetContents()
                                     ->GetSiteInstance()
                                     ->GetSecurityPrincipal()
                                     .GetStoragePartitionConfig()
                                     .is_default());
}

void OpenTabData::LeaveContainer(tabs::TabInterface* tab) {
  container_.clear();
  Save(tab);
}

void OpenTabData::SetKind(tabs::TabInterface* tab, TabKind kind) {
  auto* window = tab->GetBrowserWindowInterface();
  auto& spaces = WindowSpaces::From(window);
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
  if (spaces.Shares(window))
    SidebarStore::For(profile_)->PinChanged(window, Id(tab),
                                             kind != TabKind::kNormal);
  if (kind == TabKind::kNormal)
    pinned_entry_.reset();
  if (kind != TabKind::kPinned && folder_) {
    spaces.ForgetRevealedTab(tab);
    LeaveLiveFolder(tab);
    folder_.reset();
  }
  if (kind == TabKind::kEssential) {
    space_.clear();
  } else if (kind_ == TabKind::kEssential) {
    space_ = spaces.active();
  }
  kind_ = kind;
  // Its days as a pin do not count against it.
  last_used_ = UseClock();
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
  if (lock_tab_ || kind_ == TabKind::kEssential || Locked(spaces) ||
      spaces.Locked(space))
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

void OpenTabData::MoveWithFolder(tabs::TabInterface* tab,
                                 const std::string& space) {
  if (space_ != space) {
    space_ = space;
    Save(tab);
  }
}

void OpenTabData::SetLiveFolderItemId(tabs::TabInterface* tab,
                                      std::optional<std::string> item_id) {
  live_folder_item_id_ = std::move(item_id);
  Save(tab);
}

std::string PendingIntegrationOffer(Profile* profile) {
  auto* offers = IntegrationOffers::For(profile, /*create=*/false);
  if (!offers)
    return {};
  std::erase_if(offers->pending, [&](const IntegrationOffer& offer) {
    return !IntegrationEligibleToOffer(profile, offer.service);
  });
  return offers->pending.empty() ? std::string()
                                 : offers->pending.front().service;
}

void IntegrationOfferShown(Profile* profile, const std::string& service) {
  if (PendingIntegrationOffer(profile) != service || service.empty())
    return;
  auto* prefs = profile->GetPrefs();
  ScopedDictPrefUpdate(prefs, kOffersShown)->Set(service, true);
  prefs->CommitPendingWrite();
}

void RespondIntegrationOffer(BrowserWindowInterface* window,
                             std::string_view service,
                             bool accept) {
  auto* profile = window->GetProfile();
  auto* offers = IntegrationOffers::For(profile, /*create=*/false);
  if (!offers)
    return;
  // Two windows show the offer. Only the first answer counts.
  auto offer =
      std::ranges::find(offers->pending, service, &IntegrationOffer::service);
  if (offer == offers->pending.end())
    return;
  const std::string visited = offer->tab;
  offers->pending.erase(offer);
  auto* prefs = profile->GetPrefs();
  if (service == "google_calendar") {
    prefs->SetBoolean("open.integrations.google_calendar.prompted", true);
    if (accept) {
      prefs->SetBoolean("open.integrations.enabled", true);
      prefs->SetBoolean("open.integrations.google_calendar.enabled", true);
      // The next event shows on a pinned Calendar tab.
      auto* tab = OpenTabData::Find(profile, visited);
      if (tab && OpenTabData::From(tab).kind() == TabKind::kNormal &&
          IntegrationServiceForUrl(tab->GetContents()->GetVisibleURL()) ==
              service) {
        SetTabKind(tab, TabKind::kPinned);
      }
    } else {
      prefs->SetBoolean("open.integrations.google_calendar.enabled", false);
    }
  } else if (service == "github") {
    prefs->SetBoolean("open.integrations.github.prompted", true);
    prefs->SetBoolean("open.integrations.github.enabled", accept);
    if (accept && !live_folders::HasPullRequests(profile)) {
      live_folders::Create(window, "github:pull-requests",
                           GURL("https://github.com/pulls"), "Pull requests");
    }
  } else {
    return;
  }
  NotifyProfileSidebars(profile);
}

}  // namespace open_desktop
