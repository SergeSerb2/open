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
#include "chrome/browser/ui/browser_commands.h"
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
#include "open/sidebar_import.h"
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

void CloseRemoteTab(tabs::TabInterface* tab) {
  auto* owner = tab->GetBrowserWindowInterface();
  auto* strip = owner->GetTabStripModel();
  if (strip->count() == 1)
    chrome::NewTab(owner, NewTabTypes::kNoUserAction);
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
                               const IdSet& seen,
                               const IdSet& removed,
                               bool incoming_space) {
    auto& spaces = WindowSpaces::From(window);
    // A closed dialog owner invalidates the answer, not the hold. Only a
    // successfully applied Space record can supersede a pending deletion.
    for (auto& [id, request] : requests) {
      if (!dialog_owner && request.state == State::kAsking)
        request.state = State::kWaiting;
    }
    // Record the hold before any early return, including the last-Space rule.
    for (const auto& id : removed) {
      if (spaces.Find(id))
        requests.try_emplace(id);
    }
    IdSet dependents;
    if (removed.empty())
      return dependents;
    // An incoming replacement can be created before DeleteSpace checks
    // the last-Space rule. Never ask if the batch has no possible survivor.
    if (!incoming_space &&
        std::ranges::all_of(spaces.all(), [&](const Space& s) {
          return removed.contains(s.id);
        }))
      return std::nullopt;
    for (const auto& [id, request] : requests) {
      if (removed.contains(id))
        continue;
      const auto members = SpaceMembers(window, id);
      if (std::ranges::any_of(removed, [&](const auto& child) {
            return members.contains(child);
          }))
        return std::nullopt;
    }
    // Track every affected Space even while the first question is open.
    bool ready = true;
    for (const auto& id : removed) {
      const auto* space = spaces.Find(id);
      if (!space)
        continue;
      auto members = SpaceMembers(window, id);
      auto& request = requests[id];
      for (const auto& child : members) {
        if (seen.contains(child) && !removed.contains(child))
          request.moves.insert(child);
      }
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
          if (members.contains(move) && !seen.contains(move))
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

// Resolve membership after tab moves and explicit deletions. A folder-only
// tombstone also removes its remaining descendants in every synced window.
bool DeleteRemoteFolder(Window* window,
                        const std::string& id,
                        const IdSet& retained) {
  auto& spaces = WindowSpaces::From(window);
  if (!spaces.FindFolder(id))
    return true;
  if (retained.contains(id))
    return false;
  std::vector<std::string> members;
  for (auto* tab : SidebarTabs(window)) {
    if (OpenTabData::From(tab).folder() != id)
      continue;
    // A rejected or opted-out move must not become an implicit deletion.
    if (retained.contains(OpenTabData::Id(tab)))
      return false;
    members.push_back(OpenTabData::Id(tab));
  }
  for (const auto& member : members) {
    if (auto* tab = OpenTabData::Find(member))
      CloseRemoteTab(tab);
  }

  // Delete from the leaves up. DeleteEmptyFolder checks all strips, so a
  // pending or vetoed beforeunload keeps its ancestry intact for retry.
  std::vector<std::string> children;
  for (const auto& folder : spaces.folders()) {
    if (folder.parent == id)
      children.push_back(folder.id);
  }
  for (const auto& child : children) {
    if (!DeleteRemoteFolder(window, child, retained))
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
  auto tabs = SidebarTabs(window);
  auto syncable = [&](auto* tab) {
    const auto& d = OpenTabData::From(tab);
    const auto& pin = d.pinned_entry();
    const auto& url = pin && !pin->virtual_url().IsAboutBlank()
                          ? pin->virtual_url()
                          : tab->GetURL();
    return !d.parent() && (normal || d.kind() != TabKind::kNormal) &&
           url.SchemeIsHTTPOrHTTPS();
  };
  for (auto* tab : tabs) {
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
    if (essential) {
      essentials.EnsureList(d.container().empty() ? "default" : d.container())
          ->Append(id);
      continue;
    }
    auto& sequence = d.kind() == TabKind::kNormal
                         ? normal_children[d.space()]
                         : children[d.folder().value_or(d.space())];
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
                   .Set("workspaceUuid", d.space())
                   .Set("folderId", Nullable(d.folder().value_or("")))
                   .Set("gridType", SplitLayout(tab))
                   .Set("pinned", pin.has_value()));
      }
    }
    sequence.Append(id);
  }
  for (const auto& f : spaces.folders())
    children[f.parent.value_or(f.space)].Append(f.id);
  for (auto& [parent, siblings] : children) {
    std::ranges::stable_sort(siblings, {}, [&](const Value& entry) {
      return spaces.SyncedPosition(entry.GetString());
    });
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
               .Set("theme", s.theme_json.empty()
                                 ? Value()
                                 : base::JSONReader::Read(s.theme_json,
                                                          base::JSON_PARSE_RFC)
                                       .value())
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
  IdSet removed, seen;
  std::map<std::string, std::vector<const Dict*>> batch;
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
    if (r && locked.contains(id) && spaces.Find(id) &&
        r->FindBool("deleted").value_or(false))
      removals.requests.try_emplace(id);
    if (id.empty() || !seen.insert(id).second || locked.contains(id)) {
      failed.Append(id);
      continue;
    }
    if (r->FindBool("deleted").value_or(false)) {
      removed.insert(id);
      continue;
    }
    const auto* payload = r->FindDict("cleartext");
    if (!payload)
      payload = r;
    auto kind = Field(*payload, "kind");
    if (kind != "tab" && kind != "folder" && kind != "space" &&
        kind != "container" && kind != "split" && kind != "layout")
      continue;
    if (!payload->FindDict("data") ||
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

  auto dependents =
      removals.Prepare(window, seen, removed, !batch["space"].empty());
  if (!dependents)
    return retry_batch();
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
  auto owners = spaces.Peers(window);
  owners.push_back(window);
  for (const auto& id : removed) {
    if (dependents->contains(id))
      continue;
    if (auto* tab = OpenTabData::Find(id);
        tab && std::ranges::contains(SidebarTabs(window), tab))
      CloseRemoteTab(tab);
  }
  for (const auto& id : removed) {
    if (dependents->contains(id))
      continue;
    if (auto split = ReadSplitId(id)) {
      for (auto* owner : owners) {
        auto* strip = owner->GetTabStripModel();
        if (strip->ListSplits().contains(*split))
          strip->RemoveSplit(*split);
      }
    }
  }
  for (auto* r : batch["space"]) {
    const auto& d = data(r);
    auto id = Field(*r, "id"), jar = Field(d, "containerGuid"),
         name = Field(d, "name");
    if (name.empty() || !EnsureContainer(profile, jar)) {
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
    auto* tab = OpenTabData::Find(id);
    // Validate both endpoints before changing a split, kind or Container.
    if (spaces.Locked(space) ||
        (tab && (!std::ranges::contains(SidebarTabs(window), tab) ||
                 OpenTabData::From(tab).Locked(spaces)))) {
      failed.Append(id);
      continue;
    }
    // An Essential demotion first adopts its owner's active Space. Check
    // that intermediate destination before tearing down any split.
    if (tab && !essential &&
        OpenTabData::From(tab).kind() == TabKind::kEssential) {
      const auto& owner_spaces =
          WindowSpaces::From(tab->GetBrowserWindowInterface());
      if (owner_spaces.Locked(owner_spaces.active())) {
        failed.Append(id);
        continue;
      }
    }
    GURL url(Field(d, "url"));
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() ||
        (!essential && !spaces.Find(space)) ||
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
      if (!pinned && live && (!same_url || tab->GetURL() != url || pending)) {
        // A live normal tab projects its page URL. Leave both the page and
        // the caller's digest alone until we can apply the incoming URL.
        failed.Append(id);
        continue;
      }
      if (partition && (live || tab->IsActivated() || tab->IsVisible())) {
        // Never relabel a live document as belonging to a different cookie jar.
        failed.Append(id);
        continue;
      }
      // Capture the previous reset target before a kind change. A discarded
      // pin can have a full history at a different page from its reset URL.
      const auto& previous_pin = state.pinned_entry();
      const bool away_from_pin =
          pinned && previous_pin && entry &&
          !previous_pin->virtual_url().IsAboutBlank() &&
          entry->GetVirtualURL() != previous_pin->virtual_url();
      if (state.kind() != kind || state.space() != space ||
          state.folder().value_or("") != folder) {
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
        auto* tab = member.is_string() ? OpenTabData::Find(member.GetString())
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
  for (const auto& id : removed)
    seen.erase(id);
  for (const auto& id : removed) {
    if (!dependents->contains(id) && !DeleteRemoteFolder(window, id, seen))
      failed.Append(id);
  }
  for (const auto& id : removed) {
    if (!spaces.Find(id))
      continue;
    // Do not turn a failed or opted-out move into a deletion. A vetoed
    // close also leaves the caller's whole snapshot intact for retry.
    if (std::ranges::any_of(
            SpaceMembers(window, id),
            [&](const auto& child) { return seen.contains(child); }) ||
        !DeleteSpace(window, id, /*user_gesture=*/false))
      return retry_batch();
    removals.requests.erase(id);
  }

  std::map<std::string, Ids> pins, normal, essentials, splits;
  for (auto* tab : SidebarTabs(window)) {
    const auto& state = OpenTabData::From(tab);
    auto id = OpenTabData::Id(tab);
    if (auto split = tab->GetSplit()) {
      auto panes = SplitPanes(tab);
      if (panes.front() != tab)
        continue;
      id = WireId(*split);
      for (auto* pane : panes)
        splits[id].push_back(OpenTabData::Id(pane));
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
  for (const auto& folder : spaces.folders())
    pins[folder.parent.value_or(folder.space)].push_back(folder.id);

  std::map<std::string, size_t> order;
  auto arrange = [&](Ids& siblings, const List* incoming) {
    if (!incoming || incoming->empty() || siblings.empty())
      return;
    std::ranges::stable_sort(siblings, {}, [&](const std::string& id) {
      return spaces.SyncedPosition(id);
    });
    ApplyRelativeOrder(siblings, *incoming);
    for (const auto& id : siblings) {
      order.try_emplace(id, order.size());
      if (auto it = splits.find(id); it != splits.end()) {
        for (const auto& pane : it->second)
          order.try_emplace(pane, order.size());
      }
    }
  };
  for (auto* r : batch["layout"]) {
    if (const auto* ids = data(r).FindList("spaces")) {
      for (const auto& id : *ids) {
        if (id.is_string() && spaces.Find(id.GetString()))
          order.try_emplace(id.GetString(), order.size());
      }
    }
    if (auto* groups = data(r).FindDict("essentials")) {
      for (auto [key, items] : *groups)
        arrange(essentials[std::string(key)], items.GetIfList());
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
  if (!order.empty()) {
    // ApplyOrder also sorts Spaces using saved positions. Fill any missing
    // positions from the current local order so a child update cannot undo a
    // Library reorder made since the last layout.
    for (const auto& space : spaces.all())
      order.try_emplace(space.id, order.size());
    spaces.ApplyOrder(window, order);
  }
  Dict result;
  if (uploaded) {
    // Acknowledge the incoming identity, not a fresh projection. Local
    // differences (including unsent edits) must remain visible to the diff.
    Dict next = uploaded->Clone();
    for (const auto& id : removed) {
      if (!std::ranges::contains(failed, Value(id)))
        next.Remove(id);
    }
    for (const auto& [kind, items] : batch) {
      for (auto* r : items) {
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
