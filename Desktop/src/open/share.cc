// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Adapted from Zen src/zen/share/{ZenShareManager.mjs,share.schema.json},
// a9b6d24f.
#include "open/share.h"

#include <algorithm>
#include "base/json/json_writer.h"
#include "base/strings/string_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "open/sidebar_import.h"
#include "url/origin.h"

namespace open_desktop {
namespace {
using Dict = base::DictValue;
using List = base::ListValue;
using Value = base::Value;
using Window = BrowserWindowInterface;

bool WebURL(const std::string& raw) {
  const GURL url(raw);
  return (raw.starts_with("http://") || raw.starts_with("https://")) &&
         url.is_valid() && url.SchemeIsHTTPOrHTTPS();
}

bool Fields(const Dict& node, std::initializer_list<std::string_view> names) {
  for (auto [name, val] : node)
    if (!std::ranges::contains(names, name))
      return false;
  return true;
}
bool OptionalString(const Dict& node, std::string_view key) {
  return !node.contains(key) || node.FindString(key);
}

bool ValidColor(const Dict& color) {
  const auto* rgb = color.FindList("c");
  if (!rgb || rgb->size() != 3 || !color.FindString("type") ||
      !std::ranges::all_of(
          *rgb, [](const Value& v) { return v.is_int() || v.is_double(); }) ||
      !OptionalString(color, "algorithm") ||
      !OptionalString(color, "lightness") ||
      (color.contains("isCustom") && !color.FindBool("isCustom").has_value()) ||
      (color.contains("isPrimary") &&
       !color.FindBool("isPrimary").has_value()) ||
      !Fields(color, {"type", "c", "isCustom", "algorithm", "isPrimary",
                      "lightness", "position"}))
    return false;
  if (!color.contains("position"))
    return true;
  const auto* point = color.FindDict("position");
  return point && Fields(*point, {"x", "y"}) &&
         point->FindDouble("x").has_value() &&
         point->FindDouble("y").has_value();
}

bool ValidTab(const Dict& d) {
  auto* url = d.FindString("url");
  return d.FindString("type") && *d.FindString("type") == "tab" && url &&
         WebURL(*url) && OptionalString(d, "label") &&
         OptionalString(d, "image") &&
         (!d.contains("isPinned") || d.FindBool("isPinned").has_value()) &&
         Fields(d, {"type", "url", "label", "image", "isPinned"});
}

bool ValidItem(const Dict& d, int depth) {
  const auto* type = d.FindString("type");
  if (!type || depth > 32)
    return false;
  if (*type == "tab")
    return depth && ValidTab(d);
  if (*type == "splitView") {
    const auto* tabs = d.FindList("tabs");
    return Fields(d, {"type", "tabs"}) && tabs && tabs->size() >= 2 &&
           tabs->size() <= 4 && std::ranges::all_of(*tabs, [](const Value& t) {
             return t.is_dict() && ValidTab(t.GetDict());
           });
  }
  if (*type == "space" && !depth) {
    if (!Fields(d, {"type", "name", "items", "theme"}))
      return false;
    if (d.contains("theme")) {
      const auto* theme = d.FindDict("theme");
      const auto* colors = d.FindListByDottedPath("theme.gradientColors");
      if (!theme || !theme->FindString("type") ||
          *theme->FindString("type") != "gradient" || !colors ||
          colors->empty() || !Fields(*theme, {"type", "gradientColors"}))
        return false;
      for (const auto& entry : *colors) {
        if (!entry.is_dict() || !ValidColor(entry.GetDict()))
          return false;
      }
    }
  } else if (*type != "folder" || !OptionalString(d, "icon") ||
             !Fields(d, {"type", "name", "icon", "items"}))
    return false;
  const auto* items = d.FindList("items");
  return d.FindString("name") && items &&
         std::ranges::all_of(*items, [&](const Value& item) {
           return item.is_dict() && ValidItem(item.GetDict(), depth + 1);
         });
}

void AddTab(List& items, tabs::TabInterface* tab) {
  auto append = [](List& list, tabs::TabInterface* t) {
    const auto& data = OpenTabData::From(t);
    const auto url = t->GetURL();
    if (data.parent() || !url.SchemeIsHTTPOrHTTPS())
      return;
    list.Append(Dict()
                    .Set("type", "tab")
                    .Set("url", url.spec())
                    .Set("label", data.Title(t))
                    .Set("isPinned", t->IsPinned()));
  };
  if (!tab->IsSplit()) {
    append(items, tab);
    return;
  }
  auto panes = SplitPanes(tab);
  if (panes.front() != tab)
    return;
  List members;
  for (auto* p : panes)
    append(members, p);
  if (members.size() >= 2)
    items.Append(
        Dict().Set("type", "splitView").Set("tabs", std::move(members)));
}
List SerializeItems(const std::vector<PinnedItem>& pinned) {
  List list;
  for (const auto& item : pinned) {
    if (item.tab)
      AddTab(list, item.tab);
    else
      list.Append(Dict()
                      .Set("type", "folder")
                      .Set("name", item.folder->name)
                      .Set("items", SerializeItems(item.children)));
  }
  return list;
}
void ImportItems(Window* window,
                 const Space& space,
                 const List& items,
                 std::string folder = {},
                 size_t depth = 0,
                 bool eager = false) {
  auto& spaces = WindowSpaces::From(window);
  auto add = [&](const Dict& item, bool pin) {
    const auto& url = *item.FindString("url");
    CHECK(WebURL(url));
    const auto* label = item.FindString("label");
    return InsertUnloaded(
        window,
        {.url = GURL(url),
         .title = label ? *label : "",
         .space = space.id,
         .kind = pin || !folder.empty() ? TabKind::kPinned : TabKind::kNormal,
         .container = space.container,
         .folder = folder,
         .custom_title = {}});
  };
  for (const auto& value : items) {
    const auto& d = value.GetDict();
    if (auto* nested = d.FindList("items")) {
      std::string id = folder;
      if (depth < kMaxFolderDepth)
        id = spaces.CreateFolder(
            window, space.id, *d.FindString("name"), spaces.FindFolder(folder),
            base::Uuid::GenerateRandomV4().AsLowercaseString(), true);
      ImportItems(window, space, *nested, id, depth + 1);
    } else if (auto* members = d.FindList("tabs")) {
      Panes panes;
      bool pin = std::ranges::all_of(*members, [](const auto& t) {
        return t.GetDict().FindBool("isPinned").value_or(false);
      });
      for (const auto& t : *members)
        panes.push_back(add(t.GetDict(), pin));
      if (eager) {
        for (auto* pane : panes)
          pane->GetContents()->GetController().LoadIfNecessary();
        CreateSplit(panes, "grid");
      } else {
        CreateSplit(panes, "grid", split_tabs::SplitTabId::GenerateNew());
      }
    } else
      add(d, d.FindBool("isPinned").value_or(false));
  }
}
}  // namespace

Value ParseShareURL(const PrefService& prefs, const GURL& url) {
  GURL origin(prefs.GetString("open.share.base_url"));
  if (!origin.SchemeIsHTTPOrHTTPS() || !origin.is_valid() || !url.is_valid() ||
      origin.has_username() || origin.has_password() || url.has_username() ||
      url.has_password() || !url::Origin::Create(origin).IsSameOriginWith(url))
    return {};
  std::string_view path = url.path();
  path.remove_prefix(1);
  if (path.ends_with('/'))
    path.remove_suffix(1);
  size_t slash = path.find('/');
  if (slash == std::string_view::npos)
    return {};
  auto type = path.substr(0, slash);
  if (type == "split")
    type = "split-view";
  if (type != "space" && type != "folder" && type != "split-view" &&
      type != "boost")
    return {};
  auto id = path.substr(slash + 1);
  if (id.size() != 19)
    return {};
  for (size_t i = 0; i < id.size(); ++i)
    if (i % 5 == 4 ? id[i] != '-' : !base::IsAsciiAlphaNumeric(id[i]))
      return {};
  return Value(Dict().Set("type", type).Set("id", base::ToUpperASCII(id)));
}

bool ValidateShare(const Dict& document) {
  auto* d = document.FindDict("shared");
  return Fields(document, {"version", "shared"}) &&
         OptionalString(document, "version") && d && ValidItem(*d, 0);
}

Dict SerializeSpace(Window* window, const std::string& id) {
  auto* space = WindowSpaces::From(window).Find(id);
  if (!space || WindowSpaces::From(window).Locked(id))
    return {};
  List items = SerializeItems(PinnedItems(window, id));
  for (auto* tab : SidebarTabs(window)) {
    const auto& data = OpenTabData::From(tab);
    if (data.space() == id && data.kind() == TabKind::kNormal)
      AddTab(items, tab);
  }
  return Dict()
      .Set("version", "1")
      .Set("shared", Dict()
                         .Set("type", "space")
                         .Set("name", space->name)
                         .Set("items", std::move(items)));
}

bool ImportShare(Window* window,
                 const Dict& document,
                 std::string* created_space) {
  if (!SidebarRefusal(window).empty() || !ValidateShare(document) ||
      !FitsImportBudget(document))
    return false;
  const auto& d = *document.FindDict("shared");
  auto& spaces = WindowSpaces::From(window);
  if (*d.FindString("type") == "space") {
    auto name = *d.FindString("name");
    base::TrimWhitespaceASCII(name, base::TRIM_ALL, &name);
    auto id =
        spaces.Create(window, name.empty() ? "Space" : name, std::nullopt);
    if (created_space)
      *created_space = id;
    auto* space = spaces.Find(id);
    if (auto* theme = d.FindDict("theme")) {
      space->theme_json = base::WriteJson(*theme).value();
      spaces.UpdateSpace(window, *space);
    }
    ImportItems(window, *space, *d.FindList("items"));
    spaces.Save(window);
  } else {
    ImportItems(window, *spaces.Find(spaces.active()), List().Append(d.Clone()),
                {}, 0, *d.FindString("type") == "splitView");
  }
  return true;
}
}  // namespace open_desktop
