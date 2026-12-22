// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// The file schemas and the recovery order follow Zen 1.27.1b (the same in
// 1.26b): src/zen/sessionstore/ZenSessionManager.sys.mjs,
// src/zen/folders/ZenFolders.mjs, src/zen/split-view/ZenViewSplitter.mjs and
// src/browser/components/sessionstore/TabState-sys-mjs.patch.
#include "open/zen_profile.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/hash/sha1.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ref.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "open/moz_lz4.h"
#include "open/sidebar_file.h"
#include "sql/database.h"
#include "sql/statement.h"

namespace open_desktop {
namespace {

using Path = base::FilePath;
using Dict = base::DictValue;
using List = base::ListValue;

constexpr int64_t kMaxSessionFile = 64 * 1024 * 1024;
constexpr int64_t kMaxDatabase = int64_t{2} * 1024 * 1024 * 1024;
constexpr size_t kMaxSpaces = 100;
constexpr size_t kMaxFolders = 1000;
constexpr size_t kMaxTabs = 5000;
constexpr size_t kMaxPanes = 4;
constexpr int kMaxBookmarks = 50000;
constexpr int kMaxHistory = 200000;
constexpr size_t kMaxUrl = 64 * 1024;
constexpr size_t kMaxName = 400;
constexpr size_t kMaxTitle = 1024;
constexpr size_t kMaxIcon = 64 * 1024;
// All icons together, with their addresses. Many tabs can name one icon.
constexpr size_t kMaxIcons = 32 * 1024 * 1024;
// The history service deletes older visits.
constexpr base::TimeDelta kHistoryAge = base::Days(90);

std::string Text(const Dict& row, std::string_view key) {
  const auto* text = row.FindString(key);
  return text ? *text : std::string();
}

std::string Clean(std::string_view text, size_t size) {
  // JSON is checked by its reader. Text from a database is not.
  if (!base::IsStringUTF8(text))
    return {};
  return std::string(base::TruncateUTF8ToByteSize(
      base::TrimWhitespaceASCII(text, base::TRIM_ALL), size));
}

// The same source item always gets the same ID.
std::string StableId(std::string_view kind, std::string_view source) {
  auto hex = base::ToLowerASCII(base::HexEncode(
      base::SHA1HashString(base::StrCat({"open-import:", kind, ":", source}))));
  // The shape of a random UUID, because the store checks it.
  hex[12] = '4';
  hex[16] = 'a';
  return base::StrCat({hex.substr(0, 8), "-", hex.substr(8, 4), "-",
                       hex.substr(12, 4), "-", hex.substr(16, 4), "-",
                       hex.substr(20, 12)});
}

GURL Openable(std::string_view text) {
  if (text.size() > kMaxUrl)
    return GURL();
  GURL url(text);
  return url.is_valid() && (url.SchemeIsHTTPOrHTTPS() || url.SchemeIsFile())
             ? url
             : GURL();
}

bool Blank(std::string_view url) {
  return url.empty() || url == "about:blank" || url == "about:newtab" ||
         url == "about:home" || url == "about:privatebrowsing";
}

void Skip(std::vector<ZenSkipped>& list, std::string_view what, int count = 1) {
  if (count == 0)
    return;
  auto it = std::ranges::find(list, what, &ZenSkipped::what);
  if (it == list.end())
    list.push_back({std::string(what), count});
  else
    it->count += count;
}

// Space icons can be files inside the other browser. Open shows text, so each
// file name gets the closest emoji.
constexpr std::pair<std::string_view, std::string_view> kIcons[] = {
    {"airplane", "✈️"},     {"american-football", "🏈"},
    {"baseball", "⚾"},     {"basket", "🧺"},
    {"bed", "🛏️"},          {"bell", "🔔"},
    {"book", "📖"},         {"bookmark", "🔖"},
    {"briefcase", "💼"},    {"brush", "🖌️"},
    {"bug", "🐛"},          {"build", "🔧"},
    {"cafe", "☕"},         {"call", "📞"},
    {"card", "💳"},         {"chat", "💬"},
    {"checkbox", "☑️"},     {"circle", "⚪"},
    {"cloud", "☁️"},        {"code", "💻"},
    {"coins", "🪙"},        {"construct", "🛠️"},
    {"cutlery", "🍴"},      {"egg", "🥚"},
    {"extension-puzzle", "🧩"}, {"eye", "👁️"},
    {"fast-food", "🍔"},    {"fish", "🐟"},
    {"flag", "🚩"},         {"flame", "🔥"},
    {"flask", "🧪"},        {"folder", "📁"},
    {"game-controller", "🎮"}, {"globe", "🌐"},
    {"globe-1", "🌍"},      {"grid-2x2", "🔲"},
    {"grid-3x3", "🔳"},     {"heart", "❤️"},
    {"ice-cream", "🍦"},    {"image", "🖼️"},
    {"inbox", "📥"},        {"key", "🔑"},
    {"layers", "📚"},       {"leaf", "🍃"},
    {"lightning", "⚡"},    {"location", "📍"},
    {"lock-closed", "🔒"},  {"logo-github", "🐙"},
    {"logo-rss", "📰"},     {"logo-usd", "💲"},
    {"mail", "✉️"},         {"map", "🗺️"},
    {"megaphone", "📣"},    {"moon", "🌙"},
    {"music", "🎵"},        {"navigate", "🧭"},
    {"nuclear", "☢️"},      {"page", "📄"},
    {"palette", "🎨"},      {"paw", "🐾"},
    {"people", "👥"},       {"pizza", "🍕"},
    {"planet", "🪐"},       {"present", "🎁"},
    {"rocket", "🚀"},       {"school", "🎓"},
    {"shapes", "🔷"},       {"shirt", "👕"},
    {"skull", "💀"},        {"square", "⬜"},
    {"squares", "🗂️"},      {"star", "⭐"},
    {"star-1", "🌟"},       {"stats-chart", "📊"},
    {"sun", "☀️"},          {"tada", "🎉"},
    {"terminal", "⌨️"},     {"ticket", "🎫"},
    {"time", "🕒"},         {"trash", "🗑️"},
    {"triangle", "🔺"},     {"video", "🎬"},
    {"volume-high", "🔊"},  {"wallet", "👛"},
    {"warning", "⚠️"},      {"water", "💧"},
    {"weight", "🏋️"}};

std::string SpaceIcon(std::string_view icon) {
  constexpr std::string_view kSuffix = ".svg";
  if (!icon.ends_with(kSuffix)) {
    // An icon is a short text. Anything longer or like a path is not one.
    return icon.size() <= 64 && icon.find_first_of(":/") == icon.npos
               ? std::string(icon)
               : std::string();
  }
  icon.remove_suffix(kSuffix.size());
  icon = icon.substr(icon.rfind('/') + 1);
  const auto* it = std::ranges::find(
      kIcons, icon, &std::pair<std::string_view, std::string_view>::first);
  return it == std::end(kIcons) ? std::string() : std::string(it->second);
}

// Copies only the fields that the theme code reads, within their ranges.
std::string Theme(const Dict* theme) {
  const auto* colors = theme ? theme->FindList("gradientColors") : nullptr;
  if (!colors || colors->empty() || colors->size() > 8)
    return {};
  List clean;
  for (const auto& value : *colors) {
    const auto* color = value.GetIfDict();
    const auto* channels = color ? color->FindList("c") : nullptr;
    // A custom color is CSS text. The picker stores its channels as well only
    // in some cases, so without channels the color is left out.
    if (!channels || channels->size() != 3)
      continue;
    List rgb;
    for (const auto& channel : *channels) {
      if (channel.is_double() || channel.is_int()) {
        rgb.Append(
            static_cast<int>(std::clamp(channel.GetDouble(), 0., 255.)));
      }
    }
    if (rgb.size() != 3)
      continue;
    auto row = Dict()
                   .Set("c", std::move(rgb))
                   .Set("isCustom", color->FindBool("isCustom").value_or(false))
                   .Set("isPrimary",
                        color->FindBool("isPrimary").value_or(clean.empty()))
                   .Set("algorithm", Clean(Text(*color, "algorithm"), 32))
                   .Set("type", Clean(Text(*color, "type"), 32));
    if (auto lightness = color->FindDouble("lightness"))
      row.Set("lightness", std::clamp(*lightness, 0., 100.));
    if (const auto* point = color->FindDict("position")) {
      row.Set("position",
              Dict()
                  .Set("x", std::clamp(point->FindDouble("x").value_or(0),
                                       -10000., 10000.))
                  .Set("y", std::clamp(point->FindDouble("y").value_or(0),
                                       -10000., 10000.)));
    }
    clean.Append(std::move(row));
  }
  if (clean.empty())
    return {};
  auto texture = Text(*theme, "textureType");
  if (texture != "sand" && texture != "denim" && texture != "tweed")
    texture = "grain";
  return base::WriteJson(
             Dict()
                 .Set("type", "gradient")
                 .Set("gradientColors", std::move(clean))
                 .Set("opacity", std::clamp(
                                     theme->FindDouble("opacity").value_or(0.5),
                                     0., 1.))
                 .Set("texture", std::clamp(
                                     theme->FindDouble("texture").value_or(0),
                                     0., 1.))
                 .Set("textureType", texture))
      .value();
}

// A style word goes into CSS class names.
std::string Style(std::string_view word, std::string_view fallback) {
  return std::string(!word.empty() && word.size() <= 32 &&
                             std::ranges::all_of(word, [](char c) {
                               return base::IsAsciiLower(c) || c == '-';
                             })
                         ? word
                         : fallback);
}

std::vector<ZenContainer> ReadContainers(const Path& file) {
  std::string json;
  if (!base::ReadFileToStringWithMaxSize(file, &json, 1024 * 1024))
    return {};
  const auto document = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  const auto* rows = document ? document->FindList("identities") : nullptr;
  if (!rows)
    return {};
  std::vector<ZenContainer> containers;
  for (const auto& value : *rows) {
    const auto* row = value.GetIfDict();
    const auto id = row ? row->FindInt("userContextId") : std::nullopt;
    if (!id || *id <= 0 || !row->FindBool("public").value_or(false) ||
        containers.size() == 200)
      continue;
    // The containers that older profiles start with have a text ID, no name.
    auto name = Clean(Text(*row, "name"), kMaxName);
    const auto text_id = base::ToLowerASCII(
        Text(*row, row->contains("l10nId") ? "l10nId" : "l10nID"));
    if (name.empty()) {
      for (std::string_view known : {"Personal", "Work", "Banking", "Shopping"})
        if (text_id.contains(base::ToLowerASCII(known)))
          name = known;
    }
    if (name.empty())
      name = "Container " + base::NumberToString(*id);
    containers.push_back({base::NumberToString(*id), std::move(name),
                          Style(Text(*row, "color"), "blue"),
                          Style(Text(*row, "icon"), "fingerprint")});
  }
  return containers;
}

// Reads one string or boolean, as written: `"text"` or `true`.
std::string ReadPref(std::string_view prefs, std::string_view name) {
  const auto start = base::StrCat({"user_pref(\"", name, "\", "});
  const auto at = prefs.find(start);
  if (at == prefs.npos)
    return {};
  prefs.remove_prefix(at + start.size());
  return std::string(prefs.substr(0, prefs.find(");")));
}

class SidebarReader {
 public:
  SidebarReader(const Dict& source,
                std::vector<ZenContainer> containers,
                std::string active,
                std::vector<ZenSkipped>& skipped)
      : source_(source), active_(std::move(active)), skipped_(skipped) {
    result_.containers = std::move(containers);
  }

  // Nothing is used unless all of it can be used.
  std::optional<ZenSidebar> Read() {
    const auto* tabs = source_->FindList("tabs");
    if (!tabs || !ReadSpaces() || !ReadFolders())
      return std::nullopt;
    for (const auto& tab : *tabs) {
      if (!tab.is_dict() || !ReadTab(tab.GetDict()))
        return std::nullopt;
    }
    for (const auto& [id, folder] : folders_) {
      if (!folder.split)
        PlaceFolder(id);
    }
    PlaceSplits();
    for (auto& item : items_) {
      if (!item.row) {
        result_.order.Append(folders_.at(item.id).id);
        continue;
      }
      const bool pin = item.row->contains("pin");
      result_.order.Append(*item.row->FindString("id"));
      result_.essentials += pin && Text(*item.row, "space").empty();
      (pin ? result_.pins : result_.tabs).Append(std::move(*item.row));
    }
    result_.active = spaces_.at(active_);
    return std::move(result_);
  }

 private:
  struct SourceFolder {
    std::string id;
    std::string space;
    std::string name;
    std::string parent;
    bool collapsed = false;
    bool split = false;
    bool placed = false;
  };
  // A folder, or a tab with its row.
  struct Item {
    std::string id;
    std::optional<Dict> row;
    std::string split;
  };

  // Each window of a session repeats the Spaces, the folders and the synced
  // tabs. The limits count an item once.
  bool ReadSpaces() {
    const auto* rows = source_->FindList("spaces");
    if (!rows || rows->empty())
      return false;
    std::string first;
    for (const auto& value : *rows) {
      const auto* row = value.GetIfDict();
      const auto source = row ? Text(*row, "uuid") : std::string();
      if (source.empty())
        return false;
      if (spaces_.contains(source))
        continue;
      if (spaces_.size() == kMaxSpaces)
        return false;
      if (first.empty())
        first = source;
      const auto id = StableId("space", source);
      spaces_.emplace(source, id);
      auto name = Clean(Text(*row, "name"), kMaxName);
      if (name.empty())
        name = "Space " + base::NumberToString(spaces_.size());
      auto space = Dict().Set("id", id).Set("name", std::move(name));
      const auto icon = Text(*row, "icon");
      if (auto text = SpaceIcon(icon); !text.empty())
        space.Set("icon", std::move(text));
      else if (!icon.empty())
        Skip(skipped_.get(), "Space icons that Open does not have");
      if (auto theme = Theme(row->FindDict("theme")); !theme.empty())
        space.Set("theme", std::move(theme));
      if (auto container = Container(row->FindInt("containerTabId"));
          !container.empty())
        space.Set("container", std::move(container));
      result_.spaces.Append(std::move(space));
    }
    if (!spaces_.contains(active_))
      active_ = first;
    return true;
  }

  bool ReadFolders() {
    const auto* rows = source_->FindList("folders");
    if (!rows)
      return !source_->contains("folders") ||
             source_->Find("folders")->is_none();
    for (const auto& value : *rows) {
      const auto* row = value.GetIfDict();
      const auto source = row ? Text(*row, "id") : std::string();
      if (source.empty())
        return false;
      if (folders_.contains(source))
        continue;
      if (folders_.size() == kMaxFolders)
        return false;
      auto name = Clean(Text(*row, "name"), kMaxName);
      folders_.emplace(
          source,
          SourceFolder{StableId("folder", source), Text(*row, "workspaceId"),
                       name.empty() ? "Folder" : std::move(name),
                       Text(*row, "parentId"),
                       row->FindBool("collapsed").value_or(false),
                       row->FindBool("splitViewGroup").value_or(false)});
      if (row->FindBool("isLiveFolder").value_or(false))
        Skip(skipped_.get(),
             "Live Folders that become normal folders and stop updating");
    }
    // The hidden first tab of a folder also knows its Space.
    for (const auto& value : *source_->FindList("tabs")) {
      const auto* tab = value.GetIfDict();
      auto it = tab ? folders_.find(Text(*tab, "groupId")) : folders_.end();
      if (it != folders_.end() && !spaces_.contains(it->second.space))
        it->second.space = Text(*tab, "zenWorkspace");
    }
    std::map<std::string, std::vector<std::string>> lines;
    for (auto& [id, folder] : folders_) {
      // A parent that is missing, a split or part of a loop is no parent.
      std::vector<std::string> line;
      std::set<std::string> seen{id};
      for (auto parent = folder.parent; !parent.empty();) {
        auto it = folders_.find(parent);
        if (it == folders_.end() || it->second.split ||
            !seen.insert(parent).second) {
          line.clear();
          break;
        }
        line.push_back(parent);
        parent = it->second.parent;
      }
      lines[id] = std::move(line);
    }
    int deep = 0;
    for (auto& [id, folder] : folders_) {
      auto& line = lines[id];
      // The Space of a nested folder is the Space of its top folder.
      const auto& top = line.empty() ? folder : folders_.at(line.back());
      folder.space = spaces_.contains(top.space) ? top.space : active_;
      // A split counts as an item, not as a level.
      const size_t limit = kMaxFolderDepth - (folder.split ? 0 : 1);
      if (line.size() > limit) {
        deep += !folder.split;
        line.erase(line.begin(), line.end() - limit);
      }
      folder.parent = line.empty() ? std::string() : line.front();
    }
    Skip(skipped_.get(), "Folders that move up because they are nested too deep",
         deep);
    return true;
  }

  bool ReadTab(const Dict& tab) {
    const auto group = Text(tab, "groupId");
    auto folder = folders_.find(group);
    if (tab.FindBool("zenIsEmpty").value_or(false)) {
      // Zen puts a hidden tab at the top of each folder.
      if (folder != folders_.end() && !folder->second.split)
        PlaceFolder(group);
      return true;
    }
    if (tab.FindBool("zenIsGlance").value_or(false)) {
      Skip(skipped_.get(), "Pages in a preview over another tab");
      return true;
    }
    const auto* entries = tab.FindList("entries");
    const Dict* entry = nullptr;
    if (entries && !entries->empty()) {
      // `index` counts from 1.
      const int index = std::clamp(tab.FindInt("index").value_or(1), 1,
                                   static_cast<int>(entries->size()));
      entry = (*entries)[index - 1].GetIfDict();
      if (!entry)
        return false;
    }
    const bool essential = tab.FindBool("zenEssential").value_or(false);
    const bool pinned = essential || tab.FindBool("pinned").value_or(false);
    // A pin opens its saved page, not the page that it shows now.
    if (pinned) {
      if (const auto* saved =
              tab.FindDictByDottedPath("_zenPinnedInitialState.entry");
          saved && !Blank(Text(*saved, "url")))
        entry = saved;
    }
    const auto address = entry ? Text(*entry, "url") : std::string();
    if (Blank(address))
      return true;
    const auto url = Openable(address);
    if (!url.is_valid()) {
      Skip(skipped_.get(), "Tabs with a page that only the other browser has");
      return true;
    }

    std::string split;
    if (folder == folders_.end() ? !group.empty() : folder->second.split)
      split = group;
    std::string home;
    if (folder != folders_.end())
      home = folder->second.split ? folder->second.parent : group;
    if (!pinned || essential)
      home.clear();
    auto space = home.empty() ? Text(tab, "zenWorkspace")
                              : folders_.at(home).space;
    if (!spaces_.contains(space))
      space = active_;

    // Without an ID, the place of a page among its copies identifies it.
    auto source = Text(tab, "zenSyncId");
    if (source.empty()) {
      const auto key = base::StrCat({space, home, url.spec()});
      source = key + base::NumberToString(copies_[key]++);
    }
    const auto id = StableId("tab", source);
    if (tabs_.contains(id))
      return true;
    if (tabs_.size() == kMaxTabs)
      return false;
    tabs_.insert(id);

    const auto title = Clean(Text(*entry, "title"), kMaxTitle);
    auto row = Dict()
                   .Set("id", id)
                   .Set("space", essential ? "" : spaces_.at(space))
                   .Set("url", url.spec())
                   .Set("title", title);
    if (pinned)
      row.Set("pin", url.spec());
    if (auto name = Clean(Text(tab, "zenStaticLabel"), kMaxName); !name.empty())
      row.Set("custom_title", std::move(name));
    if (auto container = Container(tab.FindInt("userContextId"));
        !container.empty())
      row.Set("container", std::move(container));
    if (!home.empty()) {
      PlaceFolder(home);
      row.Set("folder", folders_.at(home).id);
    }
    if (!split.empty())
      sources_.emplace(Text(tab, "zenSyncId"), items_.size());
    items_.push_back({id, std::move(row), std::move(split)});
    return true;
  }

  // A folder is where its first item is. Parents come first.
  void PlaceFolder(const std::string& source) {
    auto& folder = folders_.at(source);
    if (std::exchange(folder.placed, true))
      return;
    if (!folder.parent.empty())
      PlaceFolder(folder.parent);
    auto row = Dict()
                   .Set("id", folder.id)
                   .Set("space", spaces_.at(folder.space))
                   .Set("name", folder.name)
                   .Set("collapsed", folder.collapsed);
    if (!folder.parent.empty())
      row.Set("parent", folders_.at(folder.parent).id);
    result_.folders.Append(std::move(row));
    items_.push_back({source, std::nullopt, ""});
  }

  static void Leaves(const Dict* node, std::vector<std::string>& ids, int depth) {
    if (!node || depth > 32 || ids.size() > kMaxPanes)
      return;
    if (Text(*node, "type") == "leaf") {
      ids.push_back(Text(*node, "tabId"));
      return;
    }
    if (const auto* children = node->FindList("children")) {
      for (const auto& child : *children)
        Leaves(child.GetIfDict(), ids, depth + 1);
    }
  }

  void PlaceSplits() {
    // The panes of each split, from left to right.
    std::map<std::string, std::vector<size_t>> panes;
    const auto* rows = source_->FindList("splitViewData");
    std::set<std::string> known;
    for (size_t i = 0; rows && i < rows->size(); ++i) {
      const auto* row = (*rows)[i].GetIfDict();
      const auto group = row ? Text(*row, "groupId") : std::string();
      if (group.empty() || !known.insert(group).second)
        continue;
      std::vector<std::string> ids;
      Leaves(row->FindDict("layoutTree"), ids, 0);
      std::vector<size_t> members;
      for (const auto& id : ids) {
        auto it = sources_.find(id);
        if (it != sources_.end() && items_[it->second].split == group &&
            !std::ranges::contains(members, it->second))
          members.push_back(it->second);
      }
      const auto same = [&](std::string_view key) {
        return std::ranges::all_of(members, [&](size_t member) {
          return Text(*items_[member].row, key) ==
                 Text(*items_[members.front()].row, key);
        });
      };
      const bool pinned =
          !members.empty() && items_[members.front()].row->contains("pin");
      if (members.size() < 2 || members.size() > kMaxPanes ||
          members.size() != static_cast<size_t>(std::ranges::count(
                                items_, group, &Item::split)) ||
          !same("space") || !same("folder") ||
          Text(*items_[members.front()].row, "space").empty() ||
          !std::ranges::all_of(members, [&](size_t member) {
            return items_[member].row->contains("pin") == pinned;
          })) {
        Skip(skipped_.get(), "Split views that become separate tabs");
        continue;
      }
      auto layout = Text(*row, "gridType");
      if (layout != "hsep" && layout != "grid")
        layout = "vsep";
      auto token = StableId("split", group);
      std::erase(token, '-');
      for (size_t member : members) {
        items_[member].row->Set("split", base::ToUpperASCII(token));
        items_[member].row->Set("layout", layout);
      }
      ++result_.splits;
      panes[group] = std::move(members);
    }
    // Panes are neighbors at the place of the first one.
    std::vector<Item> ordered;
    std::set<std::string> done;
    for (auto& item : items_) {
      auto it = panes.find(item.split);
      if (it == panes.end()) {
        ordered.push_back(std::move(item));
      } else if (done.insert(it->first).second) {
        // Copy the ID list: `item` can be one of the panes.
        for (size_t member : std::vector<size_t>(it->second)) {
          Item pane = std::move(items_[member]);
          items_[member].split = it->first;
          ordered.push_back(std::move(pane));
        }
      }
    }
    items_ = std::move(ordered);
  }

  // Empty for no container.
  std::string Container(std::optional<int> number) {
    if (!number || *number == 0)
      return {};
    const auto id = base::NumberToString(*number);
    if (std::ranges::contains(result_.containers, id, &ZenContainer::id))
      return id;
    Skip(skipped_.get(), "Items whose Container no longer exists");
    return {};
  }

  const raw_ref<const Dict> source_;
  // A source ID, like the keys below.
  std::string active_;
  const raw_ref<std::vector<ZenSkipped>> skipped_;
  ZenSidebar result_;
  std::map<std::string, std::string> spaces_;
  std::map<std::string, SourceFolder> folders_;
  std::map<std::string, int> copies_;
  std::set<std::string> tabs_;
  // The panes of all splits, by source tab ID.
  std::map<std::string, size_t> sources_;
  std::vector<Item> items_;
};

std::optional<Dict> ReadSession(const Path& file) {
  auto bytes = base::ReadFileToBytesWithMaxSize(file, kMaxSessionFile);
  if (!bytes)
    return std::nullopt;
  auto json = DecodeMozLz4(*bytes);
  if (!json)
    return std::nullopt;
  auto document = base::JSONReader::ReadDict(*json, base::JSON_PARSE_RFC);
  if (!document)
    return std::nullopt;
  const auto* windows = document->FindList("windows");
  if (!windows)
    return document;

  // The browser's own session has one record for each window.
  const auto* version = document->FindList("version");
  if (!version || version->size() != 2 || !(*version)[1].is_int() ||
      (*version)[1].GetInt() != 1)
    return std::nullopt;
  Dict merged;
  for (const auto& value : *windows) {
    const auto* window = value.GetIfDict();
    if (!window)
      return std::nullopt;
    if (std::ranges::any_of(
            std::to_array<std::string_view>(
                {"isPrivate", "isPopup", "isTaskbarTab"}),
            [&](auto key) { return window->FindBool(key).value_or(false); }))
      continue;
    for (std::string_view key : {"spaces", "folders", "splitViewData", "tabs"}) {
      if (const auto* rows = window->FindList(key)) {
        auto* all = merged.EnsureList(key);
        for (const auto& row : *rows)
          all->Append(row.Clone());
      }
    }
  }
  return merged;
}

bool Exists(const Path& directory, std::string_view name) {
  return base::PathExists(directory.AppendASCII(name));
}

// Copies a database that the other browser may be writing. A copy is good when
// neither file changed while it was made.
bool CopyDatabase(const Path& from, const Path& to) {
  const Path from_log(from.value() + FILE_PATH_LITERAL("-wal"));
  const Path to_log(to.value() + FILE_PATH_LITERAL("-wal"));
  auto state = [](const Path& path) {
    base::File::Info info;
    return base::GetFileInfo(path, &info)
               ? std::pair(info.size, info.last_modified)
               : std::pair(int64_t{-1}, base::Time());
  };
  for (int attempt = 0; attempt < 3; ++attempt) {
    const auto file = state(from);
    const auto log = state(from_log);
    if (file.first < 0 || file.first + log.first > kMaxDatabase)
      return false;
    base::DeleteFile(to_log);
    if (base::CopyFile(from, to) &&
        (log.first <= 0 || base::CopyFile(from_log, to_log)) &&
        state(from) == file && state(from_log) == log)
      return true;
  }
  return false;
}

// Opens a private copy. The default exclusive mode reads the log of a running
// browser without a shared memory file.
class CopiedDatabase {
 public:
  explicit CopiedDatabase(const Path& path)
      : database_(sql::DatabaseOptions(), "FirefoxImporter") {
    // The schema and the contents belong to another browser. Any error fails
    // this part of the import.
    database_.set_error_callback(base::BindRepeating(
        [](bool* failed, int, sql::Statement*) { *failed = true; }, &failed_));
    open_ = database_.Open(path);
  }
  bool ok() const { return open_ && !failed_; }
  sql::Database* operator->() { return &database_; }

 private:
  bool open_ = false;
  bool failed_ = false;
  sql::Database database_;
};

void ReadBookmarks(CopiedDatabase& places, ZenProfile& profile) {
  struct Entry {
    int64_t id;
    bool folder;
    std::string title;
    std::string url;
    std::string guid;
  };
  std::map<int64_t, std::vector<Entry>> children;
  std::vector<ZenSkipped> skipped;
  sql::Statement rows(places->GetReadonlyStatement(
      "SELECT b.id,b.parent,b.type,b.title,p.url,b.guid FROM moz_bookmarks b "
      "LEFT JOIN moz_places p ON p.id=b.fk WHERE b.type IN (1,2) "
      "ORDER BY b.parent,b.position"));
  int count = 0;
  while (rows.Step()) {
    if (++count > kMaxBookmarks)
      return;
    children[rows.ColumnInt64(1)].push_back(
        {rows.ColumnInt64(0), rows.ColumnInt(2) == 2, rows.ColumnString(3),
         rows.ColumnString(4), rows.ColumnString(5)});
  }
  if (!rows.Succeeded() || !places.ok())
    return;

  int total = 0;
  std::set<int64_t> seen;
  auto collect = [&](auto& self, int64_t parent, int depth) -> List {
    List items;
    if (depth > 32 || !seen.insert(parent).second)
      return items;
    for (const auto& entry : children[parent]) {
      auto node = Dict().Set("title", Clean(entry.title, kMaxTitle));
      if (entry.folder) {
        node.Set("children", self(self, entry.id, depth + 1));
      } else {
        const auto url = Openable(entry.url);
        if (!url.is_valid()) {
          Skip(skipped, "Bookmarks that are scripts or saved searches");
          continue;
        }
        node.Set("url", url.spec());
        ++total;
      }
      items.Append(std::move(node));
    }
    return items;
  };
  List bar, other;
  // The tags folder is an index, not bookmarks.
  for (const auto& [parent, entries] : std::map(children)) {
    for (const auto& root : entries) {
      if (root.guid == "toolbar_____") {
        bar = collect(collect, root.id, 0);
      } else if (root.guid == "menu________" || root.guid == "unfiled_____" ||
                 root.guid == "mobile______") {
        for (auto& item : collect(collect, root.id, 0))
          other.Append(std::move(item));
      }
    }
  }
  profile.bookmark_bar = std::move(bar);
  profile.other_bookmarks = std::move(other);
  profile.bookmark_count = total;
  profile.skipped_bookmarks = std::move(skipped);
}

void ReadHistory(CopiedDatabase& places, ZenProfile& profile) {
  const auto start = base::Time::Now() - kHistoryAge;
  std::vector<ZenVisit> visits;
  sql::Statement rows(places->GetReadonlyStatement(
      "SELECT url,title,visit_count,typed,last_visit_date FROM moz_places "
      "WHERE hidden=0 AND visit_count>0 AND last_visit_date IS NOT NULL "
      "ORDER BY last_visit_date DESC"));
  int old = 0, other = 0, limit = 0;
  while (rows.Step()) {
    const auto last = base::Time::UnixEpoch() +
                      base::Microseconds(rows.ColumnInt64(4));
    if (last < start) {
      ++old;
      continue;
    }
    if (visits.size() == kMaxHistory) {
      ++limit;
      continue;
    }
    const auto url = Openable(rows.ColumnString(0));
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS() ||
        last > base::Time::Now()) {
      ++other;
      continue;
    }
    visits.push_back({url, Clean(rows.ColumnString(1), kMaxTitle),
                      std::clamp(rows.ColumnInt(2), 1, 100000),
                      rows.ColumnInt(3) != 0, last});
  }
  if (!rows.Succeeded() || !places.ok())
    return;
  Skip(profile.skipped_history,
       "Pages last visited more than 90 days ago, which Open does not keep",
       old);
  Skip(profile.skipped_history, "Pages over the limit of 200,000", limit);
  Skip(profile.skipped_history, "Visits that are not web pages", other);
  profile.history = std::move(visits);
}

// Icons only for the imported tabs. A tab without one gets it when it loads.
void ReadIcons(const Path& path, ZenProfile& profile) {
  std::map<std::string, GURL> wanted;
  for (const auto* rows : {&profile.sidebar->pins, &profile.sidebar->tabs}) {
    for (const auto& row : *rows) {
      GURL url(Text(row.GetDict(), "url"));
      wanted.emplace(url.spec(), url);
    }
  }
  CopiedDatabase icons(path);
  if (!icons.ok())
    return;
  // The file can repeat a page or an icon any number of times. Each address
  // gets one page, and each page a few candidates.
  std::map<int64_t, GURL> pages;
  sql::Statement page_rows(icons->GetReadonlyStatement(
      "SELECT id,page_url FROM moz_pages_w_icons WHERE length(page_url)<=?"));
  page_rows.BindInt64(0, kMaxUrl);
  while (!wanted.empty() && page_rows.Step()) {
    if (auto it = wanted.find(page_rows.ColumnString(1)); it != wanted.end()) {
      pages.emplace(page_rows.ColumnInt64(0), std::move(it->second));
      wanted.erase(it);
    }
  }
  size_t total = 0;
  sql::Statement rows(icons->GetReadonlyStatement(
      "SELECT i.icon_url,i.data FROM (SELECT icon_id FROM moz_icons_to_pages "
      "WHERE page_id=? LIMIT 32) m JOIN moz_icons i ON i.id=m.icon_id "
      "WHERE length(i.data) BETWEEN 8 AND ? AND length(i.icon_url)<=? "
      "ORDER BY abs(i.width-32),i.id"));
  constexpr auto kPng =
      std::to_array<uint8_t>({0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'});
  for (const auto& [id, page] : pages) {
    rows.Reset(/*clear_bound_vars=*/true);
    rows.BindInt64(0, id);
    rows.BindInt64(1, kMaxIcon);
    rows.BindInt64(2, kMaxUrl);
    while (rows.Step()) {
      auto png = rows.ColumnBlobAsVector(1);
      GURL icon(rows.ColumnString(0));
      if (icon.is_valid() && icon.SchemeIsHTTPOrHTTPS() &&
          png.size() > kPng.size() &&
          std::ranges::equal(base::span(png).first(kPng.size()), kPng)) {
        total += png.size() + icon.spec().size();
        if (total > kMaxIcons)
          return;
        profile.icons.push_back({page, std::move(icon), std::move(png)});
        break;
      }
    }
  }
}

// The newest usable copy, in the order in which Zen itself recovers.
void ReadSidebar(const Path& directory, const Path& copies, ZenProfile& profile) {
  std::string prefs;
  base::ReadFileToStringWithMaxSize(directory.AppendASCII("prefs.js"), &prefs,
                                    16 * 1024 * 1024);
  auto active = ReadPref(prefs, "zen.workspaces.active");
  base::TrimString(active, "\"", &active);

  std::vector<Path> files{directory.AppendASCII("zen-sessions.jsonlz4")};
  const auto backups = directory.AppendASCII("zen-sessions-backup");
  files.push_back(backups.AppendASCII("clean.jsonlz4"));
  files.push_back(backups.AppendASCII("recovery.baklz4"));
  std::vector<Path> dated;
  base::FileEnumerator found(backups, false, base::FileEnumerator::FILES,
                             FILE_PATH_LITERAL("zen-sessions-*.jsonlz4"));
  for (auto file = found.Next(); !file.empty(); file = found.Next())
    dated.push_back(std::move(file));
  std::ranges::sort(dated, std::greater<>());
  files.insert(files.end(), dated.begin(), dated.end());
  const auto session = directory.AppendASCII("sessionstore-backups");
  std::vector<Path> windows{directory.AppendASCII("sessionstore.jsonlz4"),
                            session.AppendASCII("recovery.jsonlz4"),
                            session.AppendASCII("recovery.baklz4"),
                            session.AppendASCII("previous.jsonlz4")};
  // With window sync off, only the session has the current tabs.
  const bool synced = ReadPref(prefs, "zen.window-sync.enabled") != "false";
  files.insert(synced ? files.end() : files.begin(), windows.begin(),
               windows.end());

  const auto containers = ReadContainers(directory.AppendASCII("containers.json"));
  const auto copy = copies.AppendASCII("session");
  for (const auto& file : files) {
    base::File::Info info;
    if (!base::GetFileInfo(file, &info) || info.is_directory)
      continue;
    std::optional<Dict> source;
    if (info.size <= kMaxSessionFile && base::CopyFile(file, copy))
      source = ReadSession(copy);
    if (source) {
      std::vector<ZenSkipped> skipped;
      profile.sidebar =
          SidebarReader(*source, containers, active, skipped).Read();
      if (profile.sidebar) {
        profile.skipped_tabs = std::move(skipped);
        return;
      }
    }
    profile.older_sidebar = true;
  }
}

}  // namespace

bool IsZenProfile(const base::FilePath& directory) {
  return Exists(directory, "zen-sessions.jsonlz4") ||
         Exists(directory, "places.sqlite");
}

std::optional<ZenProfile> ReadZenProfile(const base::FilePath& directory) {
  // Only this user can read the folder. It is deleted on every return.
  base::ScopedTempDir copies;
  if (!copies.CreateUniqueTempDir())
    return std::nullopt;
  ZenProfile profile;
  ReadSidebar(directory, copies.GetPath(), profile);
  const auto places = copies.GetPath().AppendASCII("places.sqlite");
  if (CopyDatabase(directory.AppendASCII("places.sqlite"), places)) {
    CopiedDatabase database(places);
    if (database.ok()) {
      ReadBookmarks(database, profile);
      ReadHistory(database, profile);
    }
  }
  const auto icons = copies.GetPath().AppendASCII("favicons.sqlite");
  if (profile.sidebar &&
      CopyDatabase(directory.AppendASCII("favicons.sqlite"), icons))
    ReadIcons(icons, profile);
  if (!profile.sidebar && !profile.bookmark_bar && !profile.history)
    return std::nullopt;
  return profile;
}

}  // namespace open_desktop
