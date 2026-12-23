// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Adapted from Zen src/zen/sync/ZenSpacesSyncModel.sys.mjs and
// src/zen/sync/ZenSpacesSyncApplier.sys.mjs, a9b6d24f.
#include "open/device_sync.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/containers/adapters.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/token.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/simple_message_box.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "crypto/hash.h"
#include "open/archive.h"
#include "open/sidebar_import.h"
#include "open/tab_actions.h"
#include "ui/base/base_window.h"

namespace open_desktop {
namespace {
using Dict = base::DictValue;
using List = base::ListValue;
using Value = base::Value;
using Window = BrowserWindowInterface;
using IdSet = std::set<std::string>;
const char* Builtin(std::string_view guid) {
  if (guid == "builtin-1")
    return "Personal";
  if (guid == "builtin-2")
    return "Work";
  if (guid == "builtin-3")
    return "Banking";
  if (guid == "builtin-4")
    return "Shopping";
  return nullptr;
}

std::string Field(const Dict& data, std::string_view key) {
  const auto* value = data.FindString(key);
  return value ? *value : "";
}
Value Nullable(const std::string& s) {
  return s.empty() ? Value() : Value(s);
}

std::string Digest(const Dict& record) {
  // DictValue iterates in key order, including dictionaries nested in arrays.
  return base::Base64Encode(
      crypto::hash::Sha256(base::WriteJson(record).value()));
}

void Record(List& records,
            std::string_view id,
            std::string_view kind,
            Dict data) {
  auto record = Dict().Set("kind", kind).Set("data", std::move(data));
  record.Set("digest", Digest(record));
  record.Set("id", id);
  records.Append(std::move(record));
}

using SplitId = split_tabs::SplitTabId;

// Preserve all 128 bits across the UUID wire format and Chromium tokens.
std::string WireId(SplitId split) {
  std::string id = base::ToLowerASCII(split.ToString());
  for (size_t offset : {20, 16, 12, 8})
    id.insert(offset, "-");
  return id;
}

std::optional<SplitId> ReadSplitId(std::string id) {
  if (base::Uuid::ParseLowercase(id).is_valid())
    std::erase(id, '-');
  auto token = base::Token::FromString(base::ToUpperASCII(id));
  if (!token || token->is_zero())
    return std::nullopt;
  return SplitId::FromRawToken(*token);
}

std::string LocalIcon(std::string icon) {
  std::string_view value(icon);
  if (value.starts_with("moz-remote-image:"))
    value.remove_prefix(17);
  const GURL url(value);
  return url.is_valid() && (url.SchemeIs("data") || url.SchemeIs("about") ||
                            url.SchemeIs("chrome") || url.SchemeIs("resource"))
             ? url.spec()
             : "";
}

// The tabs of a batch that are in the Archive of the other device.
using Archived = std::map<std::string, ArchiveReason>;

// True if this tab, or the split that it is in, is not unused on this device.
bool UsedHere(tabs::TabInterface* tab) {
  return std::ranges::any_of(
      tab->IsSplit() ? SplitPanes(tab) : Panes{tab}, [](auto* pane) {
        return UseClock() - OpenTabData::From(pane).last_used() <
                   base::Hours(kArchiveHours[1]) ||
               !Archive::Keeps(pane).empty();
      });
}

void CloseRemoteTab(tabs::TabInterface* tab, const Archived& archived) {
  auto* owner = tab->GetBrowserWindowInterface();
  if (auto it = archived.find(OpenTabData::Id(tab)); it != archived.end())
    Archive::For(owner->GetProfile())->File(tab, it->second);
  auto* strip = owner->GetTabStripModel();
  if (strip->count() == 1)
    ShowStart(owner);
  strip->CloseTab(tab->GetHandle(), CLOSE_NONE);
}

IdSet SpaceMembers(Window* window, const std::string& id) {
  IdSet members;
  for (const auto& folder : WindowSpaces::From(window).folders()) {
    if (folder.space == id)
      members.insert(folder.id);
  }
  // Match DeleteSpace's close set, including children hidden from SidebarTabs.
  auto owners = WindowSpaces::From(window).Peers(window);
  owners.push_back(window);
  for (auto* owner : owners) {
    for (auto* tab : *owner->GetTabStripModel()) {
      const auto& data = OpenTabData::From(tab);
      if (data.kind() == TabKind::kEssential || data.space() != id)
        continue;
      members.insert(OpenTabData::Id(tab));
      if (auto split = tab->GetSplit())
        members.insert(WireId(*split));
    }
  }
  return members;
}

// The caller retries the batch. A dialog may only record a decision, never
// delete a Space independently of the moves and tombstones in that batch.
struct SpaceRemovals : base::SupportsUserData::Data {
  enum class State { kWaiting, kAsking, kApproved, kDeclined };

  struct Request {
    std::string name;
    IdSet members;
    IdSet moves;
    State state = State::kWaiting;
  };

  static SpaceRemovals& For(Profile* profile) {
    static int key;
    if (!profile->GetUserData(&key))
      profile->SetUserData(&key, std::make_unique<SpaceRemovals>());
    return *static_cast<SpaceRemovals*>(profile->GetUserData(&key));
  }

  void Answer(std::string id, chrome::MessageBoxResult choice) {
    auto it = requests.find(id);
    if (dialog_owner && it != requests.end() &&
        it->second.state == State::kAsking)
      it->second.state = choice == chrome::MESSAGE_BOX_RESULT_YES
                             ? State::kApproved
                             : State::kDeclined;
    dialog_owner.reset();
  }

  // No child tombstone (even on a separate retry) may bypass the question.
  // Return the IDs whose removal belongs to DeleteSpace, or hold the batch.
  std::optional<IdSet> Prepare(Window* window,
                               const IdSet& retained,
                               const IdSet& removed,
                               const IdSet& deleting,
                               const IdSet& incoming) {
    auto& spaces = WindowSpaces::From(window);
    // A closed dialog owner invalidates the answer, not the hold. Only a
    // successfully applied Space record can supersede a pending deletion.
    for (auto& [id, request] : requests) {
      if (!dialog_owner && request.state == State::kAsking)
        request.state = State::kWaiting;
    }
    // Remember moves even if this batch cannot ask yet (locked, last
    // Space, or a different Space's question). A retry may omit them.
    std::map<std::string, IdSet> groups;
    for (const auto& id : deleting) {
      auto& request = requests[id];
      auto members = SpaceMembers(window, id);
      for (const auto& child : members) {
        if (retained.contains(child))
          request.moves.insert(child);
      }
      groups.emplace(id, std::move(members));
    }
    IdSet dependents;
    if (removed.empty() && deleting.empty())
      return dependents;
    // An incoming replacement can be created before DeleteSpace checks
    // the last-Space rule. Never ask if the batch has no possible survivor.
    if (std::ranges::any_of(deleting, [&](const auto& id) {
          return spaces.Locked(id);
        }))
      return std::nullopt;
    if (!deleting.empty() && incoming.empty() &&
        std::ranges::all_of(spaces.all(), [&](const Space& s) {
          return deleting.contains(s.id) || spaces.Locked(s.id);
        }))
      return std::nullopt;
    for (const auto& [id, request] : requests) {
      if (deleting.contains(id) || incoming.contains(id))
        continue;
      const auto members = SpaceMembers(window, id);
      if (std::ranges::any_of(removed, [&](const auto& child) {
            return members.contains(child);
          }))
        return std::nullopt;
    }
    // Track every affected Space even while the first question is open.
    bool ready = true;
    for (auto& [id, members] : groups) {
      const auto* space = spaces.Find(id);
      auto& request = requests[id];
      if (request.state == State::kApproved &&
          (request.name != space->name ||
           !std::ranges::includes(request.members, members)))
        request.state = State::kWaiting;
      if (request.state == State::kWaiting) {
        request.name = space->name;
        request.members = std::move(members);
        if (ready && !dialog_owner) {
          request.state = State::kAsking;
          Ask(window, *space);
        }
        ready = false;
      } else if (request.state == State::kApproved) {
        // A partial retry cannot turn an omitted move into a close.
        for (const auto& move : request.moves) {
          if (members.contains(move) && !retained.contains(move) &&
              !removed.contains(move))
            ready = false;
        }
        dependents.insert(members.begin(), members.end());
      } else {
        ready = false;  // Still open or explicitly declined.
      }
    }
    if (!ready)
      return std::nullopt;
    return dependents;
  }

  void Ask(Window* window, const Space& space) {
    // At most one outstanding question per profile. An old window's
    // callback cannot answer a new question after its owner goes away.
    weak.InvalidateWeakPtrs();
    dialog_owner = window->GetWeakPtr();
    chrome::ShowQuestionMessageBoxAsync(
        window->GetWindow()->GetNativeWindow(), u"Remove Space?",
        u"Another device removed “" + base::UTF8ToUTF16(space.name) +
            u"”. Remove this Space and its tabs here too?",
        base::BindOnce(&SpaceRemovals::Answer, weak.GetWeakPtr(), space.id));
  }

  std::map<std::string, Request> requests;
  base::WeakPtr<Window> dialog_owner;
  base::WeakPtrFactory<SpaceRemovals> weak{this};
};

// Use the same document and lock checks before a grouped deletion and
// immediately before changing the tab. A strip update can change selection.
bool CanUpdateTab(Window* window,
                  tabs::TabInterface* tab,
                  const GURL& url,
                  const std::string& jar,
                  bool pinned,
                  bool essential) {
  if (!std::ranges::contains(SidebarTabs(window), tab))
    return false;
  const auto& state = OpenTabData::From(tab);
  if (state.Locked(WindowSpaces::From(window)))
    return false;
  // An Essential demotion first adopts its owner's active Space.
  if (!essential && state.kind() == TabKind::kEssential) {
    const auto& owner = WindowSpaces::From(tab->GetBrowserWindowInterface());
    if (owner.Locked(owner.active()))
      return false;
  }
  auto* contents = tab->GetContents();
  auto& controller = contents->GetController();
  const bool pending = controller.GetPendingEntry() != nullptr;
  const bool live =
      contents->GetPrimaryMainFrame()->IsRenderFrameLive() || pending;
  // Never relabel a live document as belonging to another cookie jar.
  if (state.container() != jar &&
      (live || tab->IsActivated() || tab->IsVisible()))
    return false;
  // A live normal tab must actually project the incoming URL.
  auto* entry = controller.GetLastCommittedEntry();
  return pinned || !live ||
         (!pending && entry && entry->GetVirtualURL() == url &&
          tab->GetURL() == url);
}

bool NormalTabs(Window* window) {
  return window->GetProfile()->GetPrefs()->GetBoolean(
      "open.device_sync.normal_tabs");
}
bool EnsureContainer(Profile* profile, const std::string& id) {
  if (id.empty() || HasContainer(profile, id))
    return true;
  if (!Builtin(id))
    return false;
  ScopedDictPrefUpdate(profile->GetPrefs(), kContainersPref)
      ->Set(id, Builtin(id));
  return true;
}

// The items that the other devices have exactly as they are here.
IdSet KnownElsewhere(Window* window, const Dict* uploaded) {
  IdSet known;
  if (!uploaded)
    return known;
  const auto projection = ProjectSidebar(window, nullptr);
  for (const auto& record : *projection.FindList("records")) {
    const auto& item = record.GetDict();
    const auto& id = *item.FindString("id");
    if (Field(*uploaded, id) == *item.FindString("digest"))
      known.insert(id);
  }
  return known;
}

// Resolve membership after tab moves and explicit deletions. A folder-only
// tombstone also removes the descendants in `gone`, in every synced window. The
// device that deleted the folder did not know the others. They take its place.
bool DeleteRemoteFolder(Window* window,
                        const std::string& id,
                        const IdSet& retained,
                        const IdSet& gone,
                        const Archived& archived) {
  auto& spaces = WindowSpaces::From(window);
  if (!spaces.FindFolder(id))
    return true;
  if (retained.contains(id))
    return false;
  const auto* profile = window->GetProfile();
  std::vector<std::string> moving, closing, nested;
  IdSet kept;
  // A folder comes before its contents.
  for (const auto& item : SidebarItems(window)) {
    const auto* folder = spaces.FindFolder(item);
    auto* tab = folder ? nullptr : OpenTabData::Find(profile, item);
    const auto parent = folder ? folder->parent : OpenTabData::From(tab).folder();
    bool inside = false, stays = false;
    for (const auto* above = parent ? spaces.FindFolder(*parent) : nullptr;
         above && !inside;
         above = above->parent ? spaces.FindFolder(*above->parent) : nullptr) {
      inside = above->id == id;
      stays |= kept.contains(above->id);
    }
    if (!inside)
      continue;
    // A rejected or opted-out move must not become an implicit deletion.
    if (retained.contains(item))
      return false;
    if (stays)
      continue;
    if (folder) {
      if (gone.contains(item)) {
        nested.push_back(item);
      } else {
        kept.insert(item);
        moving.push_back(item);
      }
      continue;
    }
    // A split leaves as one item, or closes as one.
    const auto panes = tab->IsSplit() ? SplitPanes(tab) : Panes{tab};
    if (std::ranges::all_of(panes, [&](auto* pane) {
          return gone.contains(OpenTabData::Id(pane));
        })) {
      closing.push_back(item);
    } else if (panes.front() == tab) {
      moving.push_back(item);
    }
  }

  const auto* root = spaces.FindFolder(id);
  const MoveTarget place{.section = TabKind::kPinned,
                         .space = root->space,
                         .folder = root->parent.value_or(""),
                         .neighbor = id,
                         .before = true};
  for (const auto& item : moving) {
    if (!MoveItems(window, {item}, place).empty())
      return false;
  }
  for (const auto& item : closing) {
    if (auto* tab = OpenTabData::Find(profile, item))
      CloseRemoteTab(tab, archived);
  }
  // Delete from the leaves up. DeleteEmptyFolder checks all strips, so a
  // pending or vetoed beforeunload keeps its ancestry intact for retry.
  for (const auto& folder : base::Reversed(nested)) {
    if (!spaces.DeleteEmptyFolder(window, folder))
      return false;
  }
  return spaces.DeleteEmptyFolder(window, id);
}

// Apply constraints only within one sidebar section. Moving a listed item
// after its predecessor only when inverted leaves unlisted local tabs in
// their original gaps. A split occupies one slot, regardless of pane count.
using Ids = std::vector<std::string>;
void ApplyRelativeOrder(Ids& siblings, const List& incoming) {
  auto previous = siblings.end();
  for (const auto& item : incoming) {
    if (!item.is_string())
      continue;
    auto current = std::ranges::find(siblings, item.GetString());
    if (current == siblings.end())
      continue;
    if (previous != siblings.end() && current < previous) {
      std::rotate(current, current + 1, previous + 1);
    } else {
      previous = current;
    }
  }
}
}  // namespace

Dict ProjectSidebar(Window* window, const Dict* uploaded) {
  IdSet present;
  List records, order;
  Dict essentials;
  std::map<std::string, List> children, normal_children;
  auto& spaces = WindowSpaces::From(window);
  for (auto [guid, name] :
       window->GetProfile()->GetPrefs()->GetDict(kContainersPref)) {
    if (Builtin(guid) && name.GetString() == Builtin(guid)) {
      present.emplace(guid);
      continue;
    }
    Record(records, guid, "container",
           Dict()
               .Set("guid", guid)
               .Set("name", name.GetString())
               .Set("icon", "")
               .Set("color", ""));
  }
  const bool normal = NormalTabs(window);
  auto syncable = [&](auto* tab) {
    const auto& d = OpenTabData::From(tab);
    const auto& pin = d.pinned_entry();
    const auto& url = pin && !pin->virtual_url().IsAboutBlank()
                          ? pin->virtual_url()
                          : tab->GetURL();
    return !d.parent() && (normal || d.kind() != TabKind::kNormal) &&
           url.SchemeIsHTTPOrHTTPS();
  };
  for (const auto& item : SidebarItems(window)) {
    if (const auto* folder = spaces.FindFolder(item)) {
      children[folder->parent.value_or(folder->space)].Append(item);
      continue;
    }
    auto* tab = OpenTabData::Find(window->GetProfile(), item);
    const auto& d = OpenTabData::From(tab);
    if (!syncable(tab))
      continue;
    auto id = OpenTabData::Id(tab);
    const auto& pin = d.pinned_entry();
    bool frozen = pin && !pin->virtual_url().IsAboutBlank();
    bool essential = d.kind() == TabKind::kEssential;
    Record(records, id, "tab",
           Dict()
               .Set("tabId", id)
               .Set("url",
                    frozen ? pin->virtual_url().spec() : tab->GetURL().spec())
               .Set("title", frozen ? pin->title() : tab->GetTitle())
               .Set("icon", Nullable(d.icon()))
               .Set("hasStaticIcon", !d.icon().empty())
               .Set("defaultContainer", false)
               .Set("containerGuid", Nullable(d.container()))
               .Set("pinned", pin.has_value())
               .Set("essential", essential)
               .Set("workspaceUuid", Nullable(d.space()))
               .Set("folderId", Nullable(d.folder().value_or("")))
               .Set("staticLabel", Nullable(d.custom_title())));
    if (auto split = tab->GetSplit()) {
      auto panes = SplitPanes(tab);
      if (panes.size() >= 2 && std::ranges::all_of(panes, syncable)) {
        if (panes.front() != tab)
          continue;
        id = WireId(*split);
        List members;
        for (auto* pane : panes)
          members.Append(OpenTabData::Id(pane));
        Record(records, id, "split",
               Dict()
                   .Set("splitId", id)
                   .Set("tabs", std::move(members))
                   .Set("workspaceUuid", Nullable(d.space()))
                   .Set("folderId", Nullable(d.folder().value_or("")))
                   .Set("gridType", SplitLayout(tab))
                   .Set("pinned", pin.has_value()));
      }
    }
    if (essential) {
      essentials.EnsureList(d.container().empty() ? "default" : d.container())
          ->Append(id);
      continue;
    }
    auto& sequence = d.kind() == TabKind::kNormal
                         ? normal_children[d.space()]
                         : children[d.folder().value_or(d.space())];
    sequence.Append(id);
  }
  for (const auto& f : spaces.folders()) {
    Record(records, f.id, "folder",
           Dict()
               .Set("folderId", f.id)
               .Set("name", f.name)
               .Set("icon", Value())
               .Set("live", Value())
               .Set("workspaceUuid", f.space)
               .Set("parentFolderId", Nullable(f.parent.value_or("")))
               .Set("children", std::move(children[f.id])));
  }
  for (const auto& s : spaces.all()) {
    order.Append(s.id);
    // Pinned items and folders always precede normal tabs in the sidebar.
    for (auto& id : normal_children[s.id])
      children[s.id].Append(std::move(id));
    Record(records, s.id, "space",
           Dict()
               .Set("uuid", s.id)
               .Set("name", s.name)
               .Set("icon", Nullable(s.icon.value_or("")))
               .Set("theme", base::JSONReader::Read(s.theme_json,
                                                    base::JSON_PARSE_RFC)
                                 .value_or(Value()))
               .Set("containerGuid", Nullable(s.container))
               .Set("children", std::move(children[s.id])));
  }
  Record(records, "layout", "layout",
         Dict()
             .Set("spaces", std::move(order))
             .Set("essentials", std::move(essentials)));
  Dict result;
  if (uploaded) {
    List changed, deleted;
    if (!spaces.all().empty()) {
      for (const auto& record : records) {
        const auto& item = record.GetDict();
        const auto& id = *item.FindString("id");
        present.insert(id);
        if (Field(*uploaded, id) != *item.FindString("digest"))
          changed.Append(id);
      }
      // Eligibility can change without deletion (opt-out, an internal URL,
      // or a move out of the synced sidebar). Count identities in the actual
      // strips, including splits with a withheld pane.
      for (auto* owner : GetAllBrowserWindowInterfaces()) {
        if (owner->GetProfile() != window->GetProfile())
          continue;
        for (auto* tab : *owner->GetTabStripModel()) {
          present.insert(OpenTabData::Id(tab));
          if (auto split = tab->GetSplit())
            present.insert(WireId(*split));
        }
      }
      for (auto [id, digest] : *uploaded) {
        if (!present.contains(std::string(id)))
          deleted.Append(id);
      }
    }
    result.Set("changed", std::move(changed));
    result.Set("deleted", std::move(deleted));
  }
  result.Set("records", std::move(records));
  return result;
}

Dict ApplySidebar(Window* window, const List& records, const Dict* uploaded) {
  const bool sync_normal = NormalTabs(window);
  auto& spaces = WindowSpaces::From(window);
  auto* profile = window->GetProfile();
  List failed;
  IdSet seen, retained, removed, deleting;
  Archived archived;
  std::map<std::string, std::vector<const Dict*>> batch;
  // Tabs, folders and Spaces keep their kind. A record of another kind would
  // give two items one ID.
  auto other_kind = [&](const std::string& id, std::string_view kind) {
    return (kind != "tab" && OpenTabData::Find(profile, id)) ||
           (kind != "folder" && spaces.FindFolder(id)) ||
           (kind != "space" && spaces.Find(id));
  };
  // Reject locked content before processing tombstones or changing order.
  std::set<std::string> locked;
  if (spaces.HasLockedSpace()) {
    for (const auto& space : spaces.all()) {
      if (spaces.Locked(space.id))
        locked.insert(space.id);
    }
    for (const auto& folder : spaces.folders()) {
      if (spaces.Locked(folder.space))
        locked.insert(folder.id);
    }
    for (auto* tab : SidebarTabs(window)) {
      if (!OpenTabData::From(tab).Locked(spaces))
        continue;
      locked.insert(OpenTabData::Id(tab));
      if (auto split = tab->GetSplit())
        locked.insert(WireId(*split));
    }
  }
  auto& removals = SpaceRemovals::For(profile);
  for (const auto& raw : records) {
    auto* r = raw.GetIfDict();
    auto id = r ? Field(*r, "id") : "";
    // Collect intent even when a lock prevents applying the record.
    const bool deleted = r && r->FindBool("deleted").value_or(false);
    if (!deleted)
      retained.insert(id);
    else if (spaces.Find(id))
      deleting.insert(id);
    if (id.empty() || !seen.insert(id).second || locked.contains(id)) {
      failed.Append(id);
      continue;
    }
    if (deleted) {
      removed.insert(id);
      if (auto reason = r->FindInt("archived"); reason && *reason >= 0 &&
          *reason <= static_cast<int>(ArchiveReason::kCleared)) {
        archived.emplace(id, static_cast<ArchiveReason>(*reason));
      }
      continue;
    }
    const auto* payload = r->FindDict("cleartext");
    if (!payload)
      payload = r;
    auto kind = Field(*payload, "kind");
    if (kind != "tab" && kind != "folder" && kind != "space" &&
        kind != "container" && kind != "split" && kind != "layout")
      continue;
    if (!payload->FindDict("data") || other_kind(id, kind) ||
        !(kind == "layout"  ? id == "layout"
          : kind == "split" ? ReadSplitId(id).has_value()
                            : base::Uuid::ParseLowercase(id).is_valid() ||
                                  (kind == "container" && Builtin(id)))) {
      failed.Append(id);
      continue;
    }
    if (!sync_normal && (kind == "tab" || kind == "split") &&
        payload->FindDict("data")->FindBool("pinned") == false)
      continue;
    batch[kind].push_back(r);
  }
  auto data = [](const Dict* r) -> const Dict& {
    const auto* payload = r->FindDict("cleartext");
    return *(payload ? payload : r)->FindDict("data");
  };
  auto retry_batch = [&]() {
    Dict result;
    if (uploaded)
      result.Set("uploaded", uploaded->Clone());
    IdSet retry = removed;
    for (const auto& id : failed)
      retry.insert(id.GetString());
    for (const auto& [kind, items] : batch) {
      for (auto* item : items)
        retry.insert(*item->FindString("id"));
    }
    List ids;
    for (const auto& id : retry)
      ids.Append(id);
    result.Set("failed", std::move(ids));
    return result;
  };

  // Only a Space that can actually be applied can release a hold or
  // serve as a replacement. Its Container may arrive in this same batch.
  IdSet incoming_containers, incoming_spaces;
  for (auto* r : batch["container"]) {
    if (!Field(data(r), "name").empty())
      incoming_containers.insert(Field(*r, "id"));
  }
  auto available_container = [&](const std::string& jar) {
    return jar.empty() || Builtin(jar) || incoming_containers.contains(jar) ||
           (!removed.contains(jar) && HasContainer(profile, jar));
  };
  for (auto* r : batch["space"]) {
    const auto& id = *r->FindString("id");
    if (!std::ranges::contains(failed, Value(id)) &&
        !Field(data(r), "name").empty() &&
        available_container(Field(data(r), "containerGuid")))
      incoming_spaces.insert(id);
  }
  auto dependents =
      removals.Prepare(window, retained, removed, deleting, incoming_spaces);
  if (!dependents)
    return retry_batch();
  // Compare before this batch changes anything.
  IdSet gone = KnownElsewhere(window, uploaded);
  gone.insert(removed.begin(), removed.end());

  // Validate moves before any writes, including unrelated tombstones and
  // Container synthesis. The destination Space may be part of this retry.
  if (!deleting.empty()) {
    if (!failed.empty() || incoming_spaces.size() != batch["space"].size() ||
        incoming_containers.size() != batch["container"].size())
      return retry_batch();
    std::map<std::string, const Dict*> incoming_folders;
    for (auto* r : batch["folder"])
      incoming_folders.emplace(Field(*r, "id"), &data(r));
    IdSet moving;
    for (auto* r : batch["tab"]) {
      const auto& d = data(r);
      const auto& id = *r->FindString("id");
      const auto space = Field(d, "workspaceUuid");
      const auto jar = Field(d, "containerGuid");
      const bool essential = d.FindBool("essential").value_or(false);
      auto pin = d.FindBool("pinned");
      GURL url(Field(d, "url"));
      if (!pin || (essential && !*pin) || !url.is_valid() ||
          !url.SchemeIsHTTPOrHTTPS() || !available_container(jar))
        return retry_batch();
      if (!essential &&
          (spaces.Locked(space) || deleting.contains(space) ||
           (!spaces.Find(space) && !incoming_spaces.contains(space))))
        return retry_batch();
      // Follow new and existing ancestors without materializing a Folder
      // until every move has a surviving destination.
      auto folder = Field(d, "folderId");
      for (size_t depth = 0; !folder.empty(); ++depth) {
        if (!*pin || essential || depth >= kMaxFolderDepth ||
            removed.contains(folder))
          return retry_batch();
        if (const auto* f = spaces.FindFolder(folder)) {
          if (f->space != space || f->is_live_folder)
            return retry_batch();
          folder = f->parent.value_or("");
        } else {
          auto it = incoming_folders.find(folder);
          if (it == incoming_folders.end() ||
              Field(*it->second, "workspaceUuid") != space)
            return retry_batch();
          folder = Field(*it->second, "parentFolderId");
        }
      }
      if (auto* tab = OpenTabData::Find(profile, id)) {
        if (!CanUpdateTab(window, tab, url, jar, *pin, essential))
          return retry_batch();
        moving.insert(id);
        if (auto split = tab->GetSplit())
          moving.insert(WireId(*split));
      }
    }
    // An opted-out or unsupported child update cannot be applied as a move.
    for (const auto& id : *dependents) {
      if (retained.contains(id) && !moving.contains(id))
        return retry_batch();
    }
  }
  for (auto* r : batch["container"]) {
    auto name = Field(data(r), "name");
    const auto& id = *r->FindString("id");
    if (name.empty())
      failed.Append(id);
    else
      ScopedDictPrefUpdate(profile->GetPrefs(), kContainersPref)->Set(id, name);
  }
  for (const auto& id : removed) {
    // DeleteContainer also closes members for a user-initiated removal.
    // Sync may only run its assignment and preference cleanup on an empty jar.
    if (HasContainer(profile, id) &&
        (CountContainerTabs(profile, id) || !DeleteContainer(profile, id)))
      failed.Append(id);
  }
  for (auto* r : batch["space"]) {
    const auto& d = data(r);
    auto id = Field(*r, "id"), jar = Field(d, "containerGuid"),
         name = Field(d, "name");
    if (!incoming_spaces.contains(id) || !EnsureContainer(profile, jar)) {
      failed.Append(id);
      continue;
    }
    if (!spaces.Find(id))
      spaces.Create(window, name, std::nullopt, jar, id);
    auto* current = spaces.Find(id);
    current->name = name;
    current->container = jar;
    current->icon = d.FindString("icon") ? std::make_optional(Field(d, "icon"))
                                         : std::nullopt;
    current->theme_json = d.FindDict("theme")
                              ? base::WriteJson(*d.FindDict("theme")).value()
                              : "";
    spaces.UpdateSpace(window, *current);
    removals.requests.erase(id);
  }
  auto owners = spaces.Peers(window);
  owners.push_back(window);
  auto close_tabs_and_splits = [&]() {
    // A tab that is used here outlives its time on the other device. The
    // tombstone comes again.
    IdSet stays;
    for (const auto& [id, reason] : archived) {
      auto* tab = OpenTabData::Find(profile, id);
      if (reason != ArchiveReason::kUnused || !tab || !UsedHere(tab))
        continue;
      stays.insert(id);
      if (auto split = tab->GetSplit(); split && removed.contains(WireId(*split)))
        stays.insert(WireId(*split));
    }
    for (const auto& id : stays)
      failed.Append(id);
    for (const auto& id : removed) {
      if (dependents->contains(id) || stays.contains(id))
        continue;
      if (auto* tab = OpenTabData::Find(profile, id);
          tab && std::ranges::contains(SidebarTabs(window), tab))
        CloseRemoteTab(tab, archived);
    }
    for (const auto& id : removed) {
      if (dependents->contains(id) || stays.contains(id))
        continue;
      if (auto split = ReadSplitId(id)) {
        for (auto* owner : owners) {
          auto* strip = owner->GetTabStripModel();
          if (strip->ListSplits().contains(*split))
            Unsplit(strip, *split);
        }
      }
    }
  };
  // For grouped deletions, even an unrelated close must wait until the
  // moves have succeeded and DeleteSpace has accepted every group.
  if (deleting.empty())
    close_tabs_and_splits();
  auto folders = batch["folder"];
  for (size_t level = 0; level < kMaxFolderDepth && !folders.empty(); ++level) {
    std::erase_if(folders, [&](const Dict* r) {
      const auto& d = data(r);
      auto id = Field(*r, "id"), space = Field(d, "workspaceUuid"),
           parent = Field(d, "parentFolderId");
      auto* f = spaces.FindFolder(parent);
      if (!parent.empty() && (!f || f->is_live_folder || f->space != space ||
                              spaces.FolderLevel(*f) + 1 >= kMaxFolderDepth))
        return false;
      if (!spaces.Find(space) || spaces.Locked(space))
        return false;
      if (const auto* existing = spaces.FindFolder(id)) {
        if (existing->space != space || existing->parent.value_or("") != parent)
          return false;
        spaces.RenameFolder(window, id, Field(d, "name"));
      } else {
        spaces.CreateFolder(window, space, Field(d, "name"), f, id,
                            d.FindBool("collapsed").value_or(true));
      }
      return true;
    });
  }
  for (auto* r : folders)
    failed.Append(Field(*r, "id"));
  for (auto* r : batch["tab"]) {
    const auto& d = data(r);
    auto id = Field(*r, "id"), space = Field(d, "workspaceUuid"),
         folder = Field(d, "folderId");
    auto jar = Field(d, "containerGuid");
    bool essential = d.FindBool("essential").value_or(false);
    auto pin = d.FindBool("pinned");
    if (!pin || (essential && !*pin)) {
      failed.Append(id);
      continue;
    }
    bool pinned = *pin;
    if (essential)
      space.clear();
    auto* f = spaces.FindFolder(folder);
    auto* tab = OpenTabData::Find(profile, id);
    GURL url(Field(d, "url"));
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() ||
        (!essential && (!spaces.Find(space) || spaces.Locked(space))) ||
        (tab && !CanUpdateTab(window, tab, url, jar, pinned, essential)) ||
        (!folder.empty() && (!f || f->is_live_folder || f->space != space ||
                             !pinned || essential)) ||
        !EnsureContainer(profile, jar)) {
      failed.Append(id);
      continue;
    }
    TabKind kind = essential ? TabKind::kEssential
                   : pinned  ? TabKind::kPinned
                             : TabKind::kNormal;
    ImportedTab item{url,    Field(d, "title"),       space, kind, jar,
                     folder, Field(d, "staticLabel"), id};
    if (tab) {
      auto& state = OpenTabData::From(tab);
      auto* owner = tab->GetBrowserWindowInterface();
      auto* strip = owner->GetTabStripModel();
      bool partition = state.container() != jar;
      auto* old = tab->GetContents();
      auto& controller = old->GetController();
      auto* entry = controller.GetLastCommittedEntry();
      const bool pending = controller.GetPendingEntry() != nullptr;
      const bool live =
          old->GetPrimaryMainFrame()->IsRenderFrameLive() || pending;
      const bool same_url = entry && entry->GetVirtualURL() == url;
      // Capture the previous reset target before a kind change. A discarded
      // pin can have a full history at a different page from its reset URL.
      const auto& previous_pin = state.pinned_entry();
      const bool away_from_pin =
          pinned && previous_pin && entry &&
          !previous_pin->virtual_url().IsAboutBlank() &&
          entry->GetVirtualURL() != previous_pin->virtual_url();
      if (state.kind() != kind || state.space() != space ||
          state.folder().value_or("") != folder) {
        // The split comes back below. Its panes keep the shape of their grid.
        if (auto split = tab->GetSplit())
          strip->RemoveSplit(*split);
        state.SetKind(tab, kind);
        state.Move(tab, space);
        state.SetFolder(tab, f);
        if (tab->IsPinned() != pinned)
          strip->SetTabPinned(tab->GetHandle(), pinned);
      }
      const bool replace = partition || (!live && !same_url && !away_from_pin);
      const auto title = base::UTF8ToUTF16(item.title);
      const bool retitle = !live && same_url && entry->GetTitle() != title;
      if (replace) {
        WindowSpaces::From(owner).ForgetRevealedTab(tab);
        strip->DiscardWebContents(old, MakeUnloaded(owner, item));
      } else if (retitle) {
        entry->SetTitle(title);
      }
      if (replace || retitle) {
        if (auto* service =
                SessionServiceFactory::GetForProfileIfExisting(profile))
          service->TabRestored(tab->GetContents(), pinned);
      }
      state.Rename(tab, item.custom_title);
    } else {
      tab = InsertUnloaded(window, item);
    }
    OpenTabData::From(tab).ApplyIdentity(tab, url, item.title, jar,
                                         LocalIcon(Field(d, "icon")));
  }
  for (auto* r : batch["split"]) {
    const auto& d = data(r);
    if (!d.FindBool("pinned").has_value()) {
      failed.Append(Field(*r, "id"));
      continue;
    }
    Panes panes;
    const auto* ids = d.FindList("tabs");
    if (ids)
      for (auto& member : *ids) {
        auto* tab = member.is_string()
                        ? OpenTabData::Find(profile, member.GetString())
                        : nullptr;
        if (!tab || !std::ranges::contains(SidebarTabs(window), tab) ||
            OpenTabData::From(tab).Locked(spaces) ||
            tab->IsPinned() != *d.FindBool("pinned") ||
            std::ranges::contains(panes, tab))
          break;
        panes.push_back(tab);
      }
    auto split = *ReadSplitId(Field(*r, "id"));
    bool conflict = false;
    for (auto* owner : owners)
      if (owner->GetTabStripModel()->ListSplits().contains(split) &&
          std::ranges::none_of(
              panes, [&](auto* tab) { return tab->GetSplit() == split; }))
        conflict = true;
    if (conflict || !ids || panes.size() != ids->size() ||
        !CreateSplit(panes, Field(d, "gridType"), split).empty())
      failed.Append(Field(*r, "id"));
  }
  // Check all groups before closing anything. In particular, a missing
  // Folder or a refused move in the last group must leave the first intact.
  for (const auto& id : deleting) {
    if (std::ranges::any_of(
            SpaceMembers(window, id),
            [&](const auto& child) { return retained.contains(child); }))
      return retry_batch();
  }
  for (const auto& id : deleting) {
    if (!DeleteSpace(window, id, /*user_gesture=*/false))
      return retry_batch();
    removals.requests.erase(id);
  }
  if (!deleting.empty())
    close_tabs_and_splits();
  for (const auto& id : removed) {
    if (!dependents->contains(id) &&
        !DeleteRemoteFolder(window, id, retained, gone, archived))
      failed.Append(id);
  }

  // The items of each place in their current order. Sync names a split by its
  // own ID, and its first pane has the position.
  auto items = SidebarItems(window);
  std::map<std::string, Ids> pins, normal, essentials;
  std::map<std::string, std::string> first_panes;
  for (const auto& item : items) {
    if (const auto* folder = spaces.FindFolder(item)) {
      pins[folder->parent.value_or(folder->space)].push_back(item);
      continue;
    }
    auto* tab = OpenTabData::Find(profile, item);
    const auto& state = OpenTabData::From(tab);
    auto id = item;
    if (auto split = tab->GetSplit()) {
      if (SplitPanes(tab).front() != tab)
        continue;
      id = WireId(*split);
      first_panes.emplace(id, item);
    }
    if (state.kind() == TabKind::kEssential) {
      essentials[state.container().empty() ? "default" : state.container()]
          .push_back(id);
    } else if (state.kind() == TabKind::kNormal) {
      normal[state.space()].push_back(id);
    } else {
      pins[state.folder().value_or(state.space())].push_back(id);
    }
  }

  auto arrange = [&](Ids siblings, const List* incoming) {
    if (!incoming || incoming->empty())
      return;
    auto local = [&](const std::string& id) {
      auto it = first_panes.find(id);
      return it == first_panes.end() ? id : it->second;
    };
    // The siblings exchange their own places. Everything else stays.
    std::vector<size_t> places;
    for (const auto& id : siblings)
      places.push_back(std::ranges::find(items, local(id)) - items.begin());
    ApplyRelativeOrder(siblings, *incoming);
    for (size_t i = 0; i < siblings.size(); ++i)
      items[places[i]] = local(siblings[i]);
  };
  for (auto* r : batch["layout"]) {
    if (const auto* ids = data(r).FindList("spaces")) {
      Ids order;
      for (const auto& id : *ids) {
        if (id.is_string())
          order.push_back(id.GetString());
      }
      spaces.ReorderSpaces(window, order);
    }
    if (auto* groups = data(r).FindDict("essentials")) {
      for (auto [key, group] : *groups)
        arrange(essentials[std::string(key)], group.GetIfList());
    }
  }
  for (auto kind : {"space", "folder"}) {
    for (auto* r : batch[kind]) {
      const auto& id = *r->FindString("id");
      if (std::ranges::contains(failed, Value(id)))
        continue;
      const auto* children = data(r).FindList("children");
      arrange(pins[id], children);
      if (sync_normal)
        arrange(normal[id], children);
    }
  }
  // Also puts the tabs that changed their Space or folder in their new place.
  ApplyOrder(window, std::move(items));
  Dict result;
  if (uploaded) {
    // Acknowledge the incoming identity, not a fresh projection. Local
    // differences (including unsent edits) must remain visible to the diff.
    Dict next = uploaded->Clone();
    for (const auto& id : removed) {
      if (!std::ranges::contains(failed, Value(id)))
        next.Remove(id);
    }
    for (const auto& [kind, records_for_kind] : batch) {
      for (auto* r : records_for_kind) {
        const auto& id = *r->FindString("id");
        if (!std::ranges::contains(failed, Value(id)))
          next.Set(
              id,
              Digest(Dict().Set("kind", kind).Set("data", data(r).Clone())));
      }
    }
    result.Set("uploaded", std::move(next));
  }
  result.Set("failed", std::move(failed));
  return result;
}
}  // namespace open_desktop
