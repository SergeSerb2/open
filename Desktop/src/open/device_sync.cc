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
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/token.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/simple_message_box.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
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

void ConfirmRemoval(Window* window, const Space& space) {
  chrome::ShowQuestionMessageBoxAsync(
      window->GetWindow()->GetNativeWindow(), u"Remove Space?",
      u"Another device removed “" + base::UTF8ToUTF16(space.name) +
          u"”. Remove this Space and its tabs here too?",
      base::BindOnce(
          [](base::WeakPtr<Window> owner, std::string id,
             chrome::MessageBoxResult choice) {
            if (!owner || choice != chrome::MESSAGE_BOX_RESULT_YES)
              return;
            auto& state = WindowSpaces::From(owner.get());
            if (!state.Find(id) || state.all().size() <= 1)
              return;
            auto windows = state.Peers(owner.get());
            windows.push_back(owner.get());
            for (auto* w : windows) {
              auto& local = WindowSpaces::From(w);
              if (local.active() == id) {
                const auto& next =
                    local.all()[local.all().front().id == id ? 1 : 0];
                ActivateSpace(w, next);
              }
            }
            for (auto* tab : SidebarTabs(owner.get()))
              if (OpenTabData::From(tab).space() == id)
                CloseRemoteTab(tab);
            // A page can veto close in beforeunload. Keep its Space in that
            // case.
            for (auto* tab : SidebarTabs(owner.get()))
              if (OpenTabData::From(tab).space() == id)
                return;
            state.RemoveSpace(owner.get(), id);
          },
          window->GetWeakPtr(), space.id));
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
    const auto& pin = d.pinned_entry();
    const auto& url = pin && !pin->virtual_url().IsAboutBlank()
                          ? pin->virtual_url()
                          : tab->GetURL();
    return !d.parent() && (normal || d.kind() != TabKind::kNormal) &&
           url.SchemeIsHTTPOrHTTPS();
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
  for (const auto& f : spaces.folders()) {
    auto& siblings = children[f.parent.value_or(f.space)];
    if (!std::ranges::contains(siblings, Value(f.id)))
      siblings.Append(f.id);
  }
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
  auto owners = spaces.Peers(window);
  owners.push_back(window);
  for (const auto& id : removed) {
    if (HasContainer(profile, id))
      ScopedDictPrefUpdate(profile->GetPrefs(), kContainersPref)->Remove(id);
    if (auto* tab = OpenTabData::Find(id);
        tab && std::ranges::contains(SidebarTabs(window), tab))
      CloseRemoteTab(tab);
  }
  for (const auto& id : removed) {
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
    auto pin = d.FindBool("pinned");
    if (!pin || (essential && !*pin)) {
      failed.Append(id);
      continue;
    }
    bool pinned = *pin;
    if (essential)
      space.clear();
    if (!pinned && !NormalTabs(window))
      continue;
    auto* f = spaces.FindFolder(folder);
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
    auto* tab = OpenTabData::Find(id);
    if (tab) {
      auto& state = OpenTabData::From(tab);
      if (!std::ranges::contains(SidebarTabs(window), tab)) {
        failed.Append(id);
        continue;
      }
      auto* owner = tab->GetBrowserWindowInterface();
      auto* strip = owner->GetTabStripModel();
      bool partition = state.container() != jar;
      auto* old = tab->GetContents();
      if (partition && (tab->IsActivated() || tab->IsVisible())) {
        // Never relabel a live document as belonging to a different cookie jar.
        failed.Append(id);
        continue;
      }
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
      if (partition || (!old->GetPrimaryMainFrame()->IsRenderFrameLive() &&
                        (tab->GetURL() != url ||
                         tab->GetTitle() != base::UTF8ToUTF16(item.title)))) {
        WindowSpaces::From(owner).ForgetRevealedTab(tab);
        strip->DiscardWebContents(old, MakeUnloaded(owner, item));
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
    if (!NormalTabs(window) && d.FindBool("pinned") == false)
      continue;
    Panes panes;
    const auto* ids = d.FindList("tabs");
    if (ids)
      for (auto& member : *ids) {
        auto* tab = member.is_string() ? OpenTabData::Find(member.GetString())
                                       : nullptr;
        if (!tab || !std::ranges::contains(SidebarTabs(window), tab) ||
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
    if (spaces.FindFolder(id))
      spaces.UngroupFolder(window, id);
  for (const auto& id : removed)
    if (auto* space = spaces.Find(id); space && spaces.all().size() > 1)
      ConfirmRemoval(window, *space);

  std::map<std::string, size_t> order;
  std::map<std::string, Panes> splits;
  for (auto* tab : SidebarTabs(window))
    if (auto split = tab->GetSplit())
      splits[WireId(*split)].push_back(tab);
  auto append = [&](const List* items) {
    if (!items)
      return;
    for (const auto& item : *items) {
      if (!item.is_string())
        continue;
      const auto& id = item.GetString();
      if (auto it = splits.find(id); it != splits.end()) {
        order.try_emplace(id, order.size());
        for (auto* pane : SplitPanes(it->second.front()))
          order.try_emplace(OpenTabData::Id(pane), order.size());
      } else if (spaces.Find(id) || spaces.FindFolder(id) ||
                 OpenTabData::Find(id)) {
        order.try_emplace(id, order.size());
      }
    }
  };
  for (auto* r : batch["layout"]) {
    append(data(r).FindList("spaces"));
    if (auto* groups = data(r).FindDict("essentials"))
      for (auto [key, items] : *groups)
        append(items.GetIfList());
  }
  for (auto kind : {"space", "folder"})
    for (auto* r : batch[kind])
      append(data(r).FindList("children"));
  if (!order.empty())
    spaces.ApplyOrder(window, order);
  return failed;
}
}  // namespace open_desktop
