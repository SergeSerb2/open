// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Adapted from Zen src/zen/sync/ZenSpacesSyncModel.sys.mjs and
// src/zen/sync/ZenSpacesSyncApplier.sys.mjs, a9b6d24f.
#include "open/device_sync.h"

#include <algorithm>
#include <map>
#include <set>

#include "base/base64.h"
#include "base/json/json_writer.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "crypto/hash.h"
#include "open/sidebar_import.h"

namespace open_desktop {
namespace {
using Dict = base::DictValue;
using List = base::ListValue;
using Value = base::Value;
using Window = BrowserWindowInterface;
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

void Record(List& records,
            std::string_view id,
            std::string_view kind,
            Dict data) {
  // DictValue iterates in key order, including dictionaries nested in arrays.
  auto record = Dict().Set("kind", kind).Set("data", std::move(data));
  const auto digest = crypto::hash::Sha256(base::WriteJson(record).value());
  record.Set("digest", base::Base64Encode(digest));
  record.Set("id", id);
  records.Append(std::move(record));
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
}  // namespace

List ProjectSidebar(Window* window) {
  List records, order;
  Dict essentials;
  std::map<std::string, List> children;
  auto& spaces = WindowSpaces::From(window);
  for (auto [guid, name] :
       window->GetProfile()->GetPrefs()->GetDict(kContainersPref)) {
    if (Builtin(guid) && name.GetString() == Builtin(guid))
      continue;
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
    return !d.parent() && (normal || d.kind() != TabKind::kNormal) &&
           OpenTabData::Id(tab) != spaces.placeholder_tab() &&
           (d.pinned_entry() || tab->GetURL().SchemeIsHTTPOrHTTPS());
  };
  for (auto* tab : tabs) {
    if (!syncable(tab))
      continue;
    auto id = OpenTabData::Id(tab);
    const auto& d = OpenTabData::From(tab);
    const auto& pin = d.pinned_entry();
    bool frozen = pin && !pin->virtual_url().IsAboutBlank();
    bool essential = d.kind() == TabKind::kEssential;
    Record(records, id, "tab",
           Dict()
               .Set("tabId", id)
               .Set("url",
                    frozen ? pin->virtual_url().spec() : tab->GetURL().spec())
               .Set("title", frozen ? pin->title() : tab->GetTitle())
               .Set("icon", Value())
               .Set("hasStaticIcon", false)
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
    // Insert each ancestor when the first descendant is encountered, so
    // folder ordering follows the sidebar rather than dictionary order.
    for (auto folder = d.folder(); folder;) {
      auto* f = spaces.FindFolder(*folder);
      auto& siblings = children[f->parent.value_or(f->space)];
      if (std::ranges::contains(siblings, Value(f->id)))
        break;
      siblings.Append(f->id);
      folder = f->parent;
    }
    auto& sequence = children[d.folder().value_or(d.space())];
    if (auto split = tab->GetSplit()) {
      auto panes = SplitPanes(tab);
      if (panes.size() >= 2 && std::ranges::all_of(panes, syncable)) {
        if (panes.front() != tab)
          continue;
        id = split->ToString();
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
  for (const auto& f : spaces.folders()) {
    auto& siblings = children[f.parent.value_or(f.space)];
    if (!std::ranges::contains(siblings, Value(f.id)))
      siblings.Append(f.id);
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
    Record(records, s.id, "space",
           Dict()
               .Set("uuid", s.id)
               .Set("name", s.name)
               .Set("icon", Nullable(s.icon.value_or("")))
               .Set("theme", Value())
               .Set("containerGuid", Nullable(s.container))
               .Set("children", std::move(children[s.id])));
  }
  Record(records, "layout", "layout",
         Dict()
             .Set("spaces", std::move(order))
             .Set("essentials", std::move(essentials)));
  return records;
}

List ApplySidebar(Window* window, const List& records) {
  auto& spaces = WindowSpaces::From(window);
  auto* profile = window->GetProfile();
  List failed;
  std::set<std::string> removed, seen;
  std::map<std::string, std::vector<const Dict*>> batch;
  for (const auto& raw : records) {
    auto* r = raw.GetIfDict();
    auto id = r ? Field(*r, "id") : "";
    if (id.empty() || !seen.insert(id).second) {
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
        kind != "container" && kind != "split")
      continue;
    if (!payload->FindDict("data") ||
        (!base::Uuid::ParseLowercase(id).is_valid() &&
         !(kind == "container" && Builtin(id)))) {
      failed.Append(id);
      continue;
    }
    batch[kind].push_back(r);
  }
  auto data = [](const Dict* r) -> const Dict& {
    const auto* payload = r->FindDict("cleartext");
    return *(payload ? payload : r)->FindDict("data");
  };
  for (auto* r : batch["container"]) {
    auto name = Field(data(r), "name");
    const auto& id = *r->FindString("id");
    if (name.empty())
      failed.Append(id);
    else
      ScopedDictPrefUpdate(profile->GetPrefs(), kContainersPref)->Set(id, name);
  }
  for (const auto& id : removed) {
    if (auto* tab = OpenTabData::Find(id);
        tab && std::ranges::contains(SidebarTabs(window), tab)) {
      auto* strip = tab->GetBrowserWindowInterface()->GetTabStripModel();
      if (strip->count() == 1)
        failed.Append(id);
      else
        strip->CloseTab(tab->GetHandle(), CLOSE_NONE);
    }
    // A remote Space deletion requires explicit local confirmation.
    if (spaces.Find(id) && spaces.all().size() > 1)
      failed.Append(id);
  }
  for (auto* r : batch["space"]) {
    const auto& d = data(r);
    auto id = Field(*r, "id"), jar = Field(d, "containerGuid"),
         name = Field(d, "name");
    if (name.empty() || !EnsureContainer(profile, jar)) {
      failed.Append(id);
      continue;
    }
    if (auto* current = spaces.Find(id))
      spaces.Rename(window, *current, name);
    else
      spaces.Create(window, name,
                    d.FindString("icon") ? std::make_optional(Field(d, "icon"))
                                         : std::nullopt,
                    jar, id);
  }
  auto& folders = batch["folder"];
  for (size_t level = 0; level < kMaxFolderDepth && !folders.empty(); ++level) {
    std::erase_if(folders, [&](const Dict* r) {
      const auto& d = data(r);
      auto id = Field(*r, "id"), space = Field(d, "workspaceUuid"),
           parent = Field(d, "parentFolderId");
      auto* f = spaces.FindFolder(parent);
      if (!parent.empty() && (!f || f->space != space ||
                              spaces.FolderLevel(*f) + 1 >= kMaxFolderDepth))
        return false;
      if (!spaces.Find(space))
        return false;
      if (spaces.FindFolder(id))
        spaces.RenameFolder(window, id, Field(d, "name"));
      else
        spaces.CreateFolder(window, space, Field(d, "name"), f, id,
                            d.FindBool("collapsed").value_or(true));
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
    bool pinned = essential || d.FindBool("pinned").value_or(true);
    if (!pinned && !NormalTabs(window))
      continue;
    auto* f = spaces.FindFolder(folder);
    GURL url(Field(d, "url"));
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() ||
        (!essential && !spaces.Find(space)) ||
        (!folder.empty() &&
         (!f || f->space != space || !pinned || essential)) ||
        !EnsureContainer(profile, jar)) {
      failed.Append(id);
      continue;
    }
    TabKind kind = essential ? TabKind::kEssential
                   : pinned  ? TabKind::kPinned
                             : TabKind::kNormal;
    if (auto* existing = OpenTabData::Find(id)) {
      auto& state = OpenTabData::From(existing);
      if (!std::ranges::contains(SidebarTabs(window), existing) ||
          state.container() != jar || state.kind() != kind ||
          state.space() != space ||
          (state.pinned_entry() ? state.pinned_entry()->virtual_url()
                                : existing->GetURL()) != url ||
          (state.folder().value_or("") != folder &&
           !MoveTabToFolder(existing, f))) {
        failed.Append(id);
        continue;
      }
      state.Rename(existing, Field(d, "staticLabel"));
    } else {
      InsertUnloaded(window, {url, Field(d, "title"), space, kind, jar, folder,
                              Field(d, "staticLabel"), id});
    }
  }
  for (auto* r : batch["split"]) {
    const auto& d = data(r);
    if (!NormalTabs(window) && d.FindBool("pinned") == false)
      continue;
    Panes panes;
    const auto* ids = d.FindList("tabs");
    if (ids)
      for (auto& member : *ids) {
        auto* tab = member.is_string() ? OpenTabData::Find(member.GetString())
                                       : nullptr;
        if (!tab || tab->GetBrowserWindowInterface() != window ||
            std::ranges::contains(panes, tab))
          break;
        panes.push_back(tab);
      }
    if (!ids || panes.size() != ids->size() || panes.size() < 2 ||
        !CreateSplit(panes, Field(d, "gridType")).empty())
      failed.Append(Field(*r, "id"));
  }
  for (size_t depth = kMaxFolderDepth; depth > 0; --depth) {
    for (const auto& id : removed) {
      auto* f = spaces.FindFolder(id);
      if (f && spaces.FolderLevel(*f) + 1 == depth &&
          !spaces.DeleteEmptyFolder(window, id))
        failed.Append(id);
    }
  }
  return failed;
}
}  // namespace open_desktop
