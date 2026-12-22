// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Adapted from Zen src/zen/migration/ZenMigrationUtils.sys.mjs, a9b6d24f.
#include "open/sidebar_import.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "build/build_config.h"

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
#include "open/sidebar_store.h"

namespace open_desktop {
using Window = BrowserWindowInterface;
using Dict = base::DictValue;
using List = base::ListValue;

std::unique_ptr<content::WebContents> MakeUnloaded(Window* window,
                                                   const ImportedTab& item) {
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
  return contents;
}

tabs::TabInterface* InsertUnloaded(Window* window, const ImportedTab& item) {
  auto contents = MakeUnloaded(window, item);
  auto data =
      Dict()
          .Set("id", item.id)
          .Set("space", item.kind == TabKind::kEssential ? "" : item.space)
          .Set("container", item.container)
          .Set("custom_title", item.custom_title);
  if (item.kind != TabKind::kNormal) {
    data.Set("pin", item.url.spec());
    data.Set("title", item.title);
  }
  if (!item.folder.empty())
    data.Set("folder", item.folder);
  return InsertRecord(window, std::move(contents), data);
}

tabs::TabInterface* InsertRecord(Window* window,
                                 std::unique_ptr<content::WebContents> contents,
                                 const Dict& record) {
  const bool pin = record.contains("pin");
  OpenTabData::StageRestore(contents.get(), WriteRecord(kTabKey, record));
  auto* strip = window->GetTabStripModel();
  int index = strip->InsertWebContentsAt(strip->count(), std::move(contents),
                                         pin ? ADD_PINNED : ADD_NONE);
  auto* tab = strip->GetTabAtIndex(index);
  if (auto* service =
          SessionServiceFactory::GetForProfileIfExisting(window->GetProfile()))
    service->TabRestored(tab->GetContents(), pin);
  return tab;
}

namespace {
// Count before mutating bookmarks, the strip or profile preferences. An Arc
// item graph is visited once per ID, even when a malformed file repeats edges.
struct Budget {
  int tabs = 2000;
  int folders = 500;
  int spaces = 100;
  bool Visit(const List& list) {
    for (const auto& item : list) {
      if (item.is_dict() && !Visit(item.GetDict()))
        return false;
      if (item.is_list() && !Visit(item.GetList()))
        return false;
    }
    return true;
  }
  bool Visit(const Dict& item) {
    if ((item.contains("url") || item.contains("savedURL")) && --tabs < 0)
      return false;
    if ((item.contains("children") || item.contains("list") ||
         (item.FindString("type") && *item.FindString("type") == "folder")) &&
        --folders < 0)
      return false;
    if (auto* pairs = item.FindList("spaces")) {
      spaces -= static_cast<int>(pairs->size() / 2);
      if (spaces < 0)
        return false;
    }
    for (auto [key, value] : item) {
      if (value.is_dict() && !Visit(value.GetDict()))
        return false;
      if (value.is_list() && !Visit(value.GetList()))
        return false;
    }
    return true;
  }
};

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
  return s ? base::UTF16ToUTF8(
                 base::TrimWhitespace(base::UTF8ToUTF16(*s), base::TRIM_ALL))
           : "";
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
  std::string name =
      dir ? std::string(base::TrimWhitespaceASCII(*dir, base::TRIM_ALL)) : "";
  return name.empty() ? "Default" : name;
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

std::optional<std::string> ArcIcon(const Dict& space) {
  auto* icon = space.FindDictByDottedPath("customInfo.iconType");
  if (!icon)
    return std::nullopt;
  auto text = Text(*icon, "emoji_v2");
  if (text.empty()) {
    auto point = icon->FindInt("emoji");
    if (!point || !base::IsValidCodepoint(*point))
      return std::nullopt;
    base::WriteUnicodeCharacter(*point, &text);
  }
  return text;
}

void CollectColors(const Dict& node, List& colors, int depth) {
  if (colors.size() == 3 || depth > 32)
    return;
  if (node.contains("red") && node.contains("green") && node.contains("blue")) {
    if (node.FindDouble("alpha").value_or(1) <= 0)
      return;
    List rgb;
    for (auto* channel : {"red", "green", "blue"}) {
      auto value = node.FindDouble(channel);
      if (!value)
        return;
      rgb.Append(
          static_cast<int>(std::round(std::clamp(*value, 0., 1.) * 255)));
    }
    for (const auto& color : colors)
      if (*color.GetDict().FindList("c") == rgb)
        return;
    colors.Append(Dict()
                      .Set("type", "explicit-lightness")
                      .Set("c", std::move(rgb))
                      .Set("isPrimary", colors.empty())
                      .Set("isCustom", false)
                      .Set("algorithm", ""));
    return;
  }
  for (auto [key, value] : node) {
    if (value.is_dict())
      CollectColors(value.GetDict(), colors, depth + 1);
    if (value.is_list())
      for (const auto& child : value.GetList())
        if (child.is_dict())
          CollectColors(child.GetDict(), colors, depth + 1);
  }
}

std::string ArcTheme(const Dict& space) {
  auto* style = space.FindDictByDottedPath(
      "customInfo.windowTheme.background.single._0.style.color._0");
  if (!style)
    return {};
  auto* single = style->FindDictByDottedPath("blendedSingleColor._0");
  auto* gradient = style->FindDictByDottedPath("blendedGradient._0");
  auto* info = single ? single : gradient;
  List colors;
  CollectColors(info ? *info : *style, colors, 0);
  if (colors.empty())
    return {};
  const auto& first = *colors.front().GetDict().FindList("c");
  int brightness = 0;
  for (const auto& c : first)
    brightness = std::max(brightness, c.GetInt());
  for (auto& color : colors)
    color.GetDict().Set("lightness",
                        static_cast<int>(std::round(brightness * 100. / 255)));
  double opacity = 0.5, texture = 0;
  std::string overlay = "grain";
  if (auto* modifiers = info ? info->FindDict("modifiers") : nullptr) {
#if BUILDFLAG(IS_MAC)
    constexpr double minimum = 0.3;
#else
    constexpr double minimum = 0.25;
#endif
    if (auto intensity = modifiers->FindDouble("intensityFactor"))
      opacity = minimum + std::clamp(*intensity, 0., 1.) * (0.8 - minimum);
    if (auto noise = modifiers->FindDouble("noiseFactor"))
      texture = std::clamp(std::round(*noise * 16), 0., 15.) / 16;
    auto type = Text(*modifiers, "overlay");
    if (type == "sand" || type == "denim" || type == "tweed")
      overlay = type;
  }
  return base::WriteJson(Dict()
                             .Set("type", "gradient")
                             .Set("gradientColors", std::move(colors))
                             .Set("opacity", opacity)
                             .Set("texture", texture)
                             .Set("textureType", overlay))
      .value();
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
        if (!seen_.insert(child.GetString()).second)
          continue;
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

bool FitsImportBudget(const Dict& document) {
  return Budget().Visit(document);
}

std::optional<Dict> ImportBookmarks(Window* window, const List& tree) {
  auto* model =
      BookmarkModelFactory::GetForBrowserContext(window->GetProfile());
  if (!SidebarRefusal(window).empty() || !model || !model->loaded() || !Budget().Visit(tree))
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

std::optional<Dict> ImportArcSidebar(Window* window,
                                     const Dict& document,
                                     const std::string* profile) {
  auto& spaces = WindowSpaces::From(window);
  int imported = 0, essentials = 0;
  Budget budget;
  if (!SidebarRefusal(window).empty() || !budget.Visit(document))
    return std::nullopt;
  // Reserve at most one additional overflow Space per profile with
  // favorites but no corresponding Space in its container.
  Pairs(document.FindListByDottedPath("sidebar.containers"),
        [&](const auto& key, const auto& value) {
          if (!key.is_dict() || !key.GetDict().contains("global") ||
              !value.is_dict())
            return;
          std::set<std::string> profiles;
          Pairs(value.GetDict().FindList("spaces"), [&](const auto&,
                                                        const auto& raw) {
            if (raw.is_dict())
              profiles.insert(Directory(raw.GetDict().FindDict("profile")));
          });
          Pairs(value.GetDict().FindList("topAppsContainerIDs"),
                [&](const auto& marker, const auto&) {
                  if (profiles.insert(Directory(marker.GetIfDict())).second)
                    --budget.spaces;
                });
        });
  if (budget.spaces < 0)
    return std::nullopt;
  if (profile && (profile->empty() || *profile == "zen-all-profiles"))
    profile = nullptr;
  std::map<std::string, std::string> first;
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
          if (!first.contains(dir) && dir == "Default" &&
              active->container.empty() &&
              PinnedItems(window, active->id).empty()) {
            id = active->id;
            spaces.Rename(window, *active, name);
          } else {
            id = spaces.Create(window, name, std::nullopt,
                               ProfileContainer(window->GetProfile(), dir));
          }
          auto* space = spaces.Find(id);
          space->icon = ArcIcon(d);
          space->theme_json = ArcTheme(d);
          spaces.UpdateSpace(window, *space);
          first.try_emplace(dir, id);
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
                  if (!essential && !first.contains(dir)) {
                    // Exports may have a favorites list but no Space for this
                    // profile. Keep overflow in the same cookie container.
                    auto it =
                        std::ranges::find(spaces.all(), jar, &Space::container);
                    if (it != spaces.all().end()) {
                      first.emplace(dir, it->id);
                    } else {
                      first.emplace(
                          dir, spaces.Create(window, dir, std::nullopt, jar));
                      ++imported;
                    }
                  }
                  InsertUnloaded(
                      window, {.url = n.url,
                               .title = n.name,
                               .space = first.contains(dir) ? first.at(dir)
                                                            : spaces.active(),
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
