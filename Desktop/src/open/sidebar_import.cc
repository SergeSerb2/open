// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Adapted from Zen src/zen/migration/ZenMigrationUtils.sys.mjs, a9b6d24f.
#include "open/sidebar_import.h"

#include <algorithm>
#include <map>
#include <set>

#include "base/json/json_writer.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/content_serialized_navigation_builder.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"

namespace open_desktop {
using Window = BrowserWindowInterface;
using Dict = base::DictValue;
using List = base::ListValue;

tabs::TabInterface* InsertUnloaded(Window* window, const ImportedTab& item) {
  auto* profile = window->GetProfile();
  content::WebContents::CreateParams params(
      profile, CreateContainerSiteInstance(profile, item.url, item.container));
  params.initially_hidden = true;
  params.desired_renderer_state =
      content::WebContents::CreateParams::kNoRendererProcess;
  auto contents = content::WebContents::Create(params);
  sessions::SerializedNavigationEntry entry;
  entry.set_index(0);
  entry.set_title(base::UTF8ToUTF16(item.title));
  entry.set_virtual_url(item.url);
  auto entries =
      sessions::ContentSerializedNavigationBuilder::ToNavigationEntries(
          base::span_from_ref(entry), profile);
  contents->GetController().Restore(0, content::RestoreType::kRestored,
                                    &entries);
  auto data =
      Dict()
          .Set("id", item.id)
          .Set("space", item.kind == TabKind::kEssential ? "" : item.space)
          .Set("container", item.container)
          .Set("custom_title", item.custom_title);
  const bool pin = item.kind != TabKind::kNormal;
  if (pin) {
    data.Set("pin", item.url.spec());
    data.Set("title", item.title);
  }
  if (!item.folder.empty())
    data.Set("folder", item.folder);
  OpenTabData::StageRestore(contents.get(), base::WriteJson(data).value());
  auto* strip = window->GetTabStripModel();
  int index = strip->InsertWebContentsAt(strip->count(), std::move(contents),
                                         pin ? ADD_PINNED : ADD_NONE);
  auto* tab = strip->GetTabAtIndex(index);
  if (auto* service = SessionServiceFactory::GetForProfileIfExisting(profile))
    service->TabRestored(tab->GetContents(), pin);
  return tab;
}

namespace {
struct Node {
  std::string name;
  GURL url;
  bool renamed = false;
  std::vector<Node> children;
};

bool Importable(const GURL& url) {
  return url.is_valid() && (url.SchemeIsHTTPOrHTTPS() || url.SchemeIsFile() ||
                            url.SchemeIs("ftp"));
}

std::string Text(const Dict& d, std::string_view key) {
  const auto* s = d.FindString(key);
  return s ? *s : "";
}

struct Counts {
  int folders = 0;
  int tabs = 0;
};

void PinTree(Window* window,
             const Space& space,
             const std::vector<Node>& nodes,
             Counts& counts,
             std::string parent = {},
             size_t depth = 0) {
  auto& spaces = WindowSpaces::From(window);
  for (const auto& node : nodes) {
    if (node.url.is_valid()) {
      InsertUnloaded(window, {.url = node.url,
                              .title = node.name,
                              .space = space.id,
                              .container = space.container,
                              .folder = parent,
                              .custom_title = node.renamed ? node.name : ""});
      ++counts.tabs;
    } else {
      auto id = parent;
      if (depth < kMaxFolderDepth) {
        id = spaces.CreateFolder(
            window, space.id, node.name, spaces.FindFolder(parent),
            base::Uuid::GenerateRandomV4().AsLowercaseString(), true);
        ++counts.folders;
      }
      PinTree(window, space, node.children, counts, id, depth + 1);
    }
  }
}

// The cap applies to the sidebar mirror only, never the bookmarks store.
std::vector<Node> Bookmarks(bookmarks::BookmarkModel& model,
                            const bookmarks::BookmarkNode* parent,
                            const List& tree,
                            int& remaining,
                            int depth) {
  std::vector<Node> nodes;
  for (const auto& item : tree) {
    if (!item.is_dict())
      continue;
    const auto& d = item.GetDict();
    Node node;
    node.name = Text(d, d.contains("title") ? "title" : "name");
    auto title = base::UTF8ToUTF16(node.name);
    if (const auto* list = d.FindList("children")) {
      if (depth >= 32)
        continue;
      auto* folder = model.AddFolder(parent, parent->children().size(), title);
      node.children = Bookmarks(model, folder, *list, remaining, depth + 1);
      if (!node.children.empty())
        nodes.push_back(std::move(node));
    } else {
      node.url = GURL(Text(d, "url"));
      if (!Importable(node.url))
        continue;
      model.AddURL(parent, parent->children().size(), title, node.url);
      if (depth && remaining != 0) {
        if (remaining > 0)
          --remaining;
        nodes.push_back(std::move(node));
      }
    }
  }
  return nodes;
}

template <typename F>
void Pairs(const List* list, F process) {
  if (!list)
    return;
  for (size_t i = 1; i < list->size(); i += 2)
    process((*list)[i - 1], (*list)[i]);
}

std::string Directory(const Dict* marker) {
  const auto* dir =
      marker ? marker->FindStringByDottedPath("custom._0.directoryBasename")
             : nullptr;
  return dir ? *dir : "Default";
}

std::string ProfileContainer(Profile* profile, const std::string& dir) {
  if (dir == "Default")
    return {};
  for (auto [id, name] : profile->GetPrefs()->GetDict(kContainersPref)) {
    if (name == dir)
      return std::string(id);
  }
  return CreateContainer(profile, dir);
}

// The source stores a graph encoded as alternating Swift key/value pairs.
class ArcTree {
 public:
  explicit ArcTree(const List* items) {
    Pairs(items, [&](const auto&, const auto& item) {
      if (!item.is_dict())
        return;
      const auto& d = item.GetDict();
      if (auto* id = d.FindString("id")) {
        items_[*id] = &d;
        if (auto* parent = d.FindString("parentID"))
          children_[*parent].Append(*id);
      }
    });
  }

  std::vector<Node> Collect(const std::string& id,
                            bool flatten,
                            int depth = 0) {
    std::vector<Node> nodes;
    if (depth > 32 || id.empty() || !seen_.insert(id).second)
      return nodes;
    const List* ids =
        items_.contains(id) ? items_.at(id)->FindList("childrenIds") : nullptr;
    if (!ids || ids->empty())
      ids = &children_[id];
    for (const auto& child : *ids) {
      if (!child.is_string() || !items_.contains(child.GetString()))
        continue;
      const auto& item = *items_.at(child.GetString());
      const auto* data = item.FindDict("data");
      if (!data)
        continue;
      Node n;
      n.name = Text(item, "title");
      if (const auto* tab = data->FindDict("tab")) {
        n.url = GURL(Text(*tab, "savedURL"));
        if (!Importable(n.url))
          continue;
        auto saved = Text(*tab, "savedTitle");
        if (n.name.empty())
          n.name = saved;
        n.renamed = n.name != saved;
      } else if (data->contains("list") || data->contains("splitView")) {
        n.children = Collect(child.GetString(), flatten, depth + 1);
        if (n.children.empty())
          continue;
        if (flatten || data->contains("splitView")) {
          for (auto& entry : n.children)
            nodes.push_back(std::move(entry));
          continue;
        }
      } else
        continue;
      nodes.push_back(std::move(n));
    }
    return nodes;
  }

 private:
  std::map<std::string, const Dict*> items_;
  std::map<std::string, List> children_;
  std::set<std::string> seen_;
};
}  // namespace

std::optional<Dict> ImportBookmarks(Window* window, const List& tree) {
  auto* model =
      BookmarkModelFactory::GetForBrowserContext(window->GetProfile());
  if (!model || !model->loaded())
    return std::nullopt;
  auto* prefs = window->GetProfile()->GetPrefs();
  int limit = prefs->GetInteger("open.migration.bookmarks_max_tabs");
  int remaining =
      !prefs->GetBoolean("open.migration.bookmarks_as_pinned_folders") ? 0
      : limit                                                          ? limit
                                                                       : -1;
  auto nodes = Bookmarks(*model, model->other_node(), tree, remaining, 0);
  Counts counts;
  auto& spaces = WindowSpaces::From(window);
  PinTree(window, *spaces.Find(spaces.active()), nodes, counts);
  return Dict()
      .Set("folders_created", counts.folders)
      .Set("tabs_created", counts.tabs);
}

Dict ImportArcSidebar(Window* window,
                      const Dict& document,
                      const std::string* profile) {
  auto& spaces = WindowSpaces::From(window);
  int imported = 0, essentials = 0;
  std::string first;
  Pairs(
      document.FindListByDottedPath("sidebar.containers"),
      [&](const auto& key, const auto& value) {
        if (!key.is_dict() || !key.GetDict().contains("global") ||
            !value.is_dict())
          return;
        const auto& container = value.GetDict();
        ArcTree tree(container.FindList("items"));
        Pairs(container.FindList("spaces"), [&](const auto&, const auto& raw) {
          if (!raw.is_dict())
            return;
          const auto& d = raw.GetDict();
          auto dir = Directory(d.FindDict("profile"));
          if (profile && *profile != dir)
            return;
          std::string name = Text(d, "title");
          if (name.empty())
            name = Text(d, "id") == "thebrowser.company.defaultPersonalSpaceID"
                       ? "Personal"
                       : "Space " + base::NumberToString(imported + 1);
          std::string id;
          auto* active = spaces.Find(spaces.active());
          if (!imported && dir == "Default" && active->container.empty() &&
              PinnedItems(window, active->id).empty()) {
            id = active->id;
            spaces.Rename(window, *active, name);
          } else {
            id = spaces.Create(window, name, std::nullopt,
                               ProfileContainer(window->GetProfile(), dir));
          }
          if (first.empty())
            first = id;
          ++imported;
          Pairs(d.FindList("containerIDs"),
                [&](const auto& section, const auto& parent) {
                  if (!section.is_string() || section.GetString() != "pinned" ||
                      !parent.is_string())
                    return;
                  Counts counts;
                  PinTree(window, *spaces.Find(id),
                          tree.Collect(parent.GetString(), false), counts);
                });
        });
        Pairs(container.FindList("topAppsContainerIDs"),
              [&](const auto& marker, const auto& parent) {
                if (!parent.is_string())
                  return;
                auto dir = Directory(marker.GetIfDict());
                if (profile && *profile != dir)
                  return;
                auto jar = ProfileContainer(window->GetProfile(), dir);
                auto count =
                    std::ranges::count_if(SidebarTabs(window), [&](auto* tab) {
                      const auto& d = OpenTabData::From(tab);
                      return d.kind() == TabKind::kEssential &&
                             d.container() == jar;
                    });
                for (auto& n : tree.Collect(parent.GetString(), true)) {
                  bool essential = count++ < 12;
                  InsertUnloaded(
                      window, {.url = n.url,
                               .title = n.name,
                               .space = first.empty() ? spaces.active() : first,
                               .kind = essential ? TabKind::kEssential
                                                 : TabKind::kPinned,
                               .container = jar,
                               .folder = {},
                               .custom_title = n.renamed ? n.name : ""});
                  if (essential)
                    ++essentials;
                }
              });
      });
  return Dict()
      .Set("spaces_imported", imported)
      .Set("essentials_imported", essentials);
}
}  // namespace open_desktop
