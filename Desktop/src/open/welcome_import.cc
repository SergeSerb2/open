#include "open/welcome_import.h"

#include <algorithm>
#include <map>
#include <set>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/path_service.h"
#include "base/strings/string_util.h"
#include "open/sidebar_import.h"
#include "open/zen_profile.h"
#include "sql/database.h"
#include "sql/statement.h"

namespace open_desktop {
namespace {
using Path = base::FilePath;
using Dict = base::DictValue;
using List = base::ListValue;

std::optional<List> ReadPlaces(const Path& path) {
  bool failed = false;
  sql::Database places(
      sql::DatabaseOptions().set_read_only(true).set_exclusive_locking(false),
      "FirefoxImporter");
  // The schema and contents belong to another browser. Fail this import on
  // any read error, including errors reported while opening the database.
  places.set_error_callback(base::BindRepeating(
      [](bool* error, int, sql::Statement*) { *error = true; }, &failed));
  if (!places.Open(path) || failed)
    return std::nullopt;
  // Keep folder order, exclude separators and start at the Places root.
  sql::Statement rows(places.GetReadonlyStatement(
      "SELECT b.id,b.parent,b.title,p.url,b.type FROM moz_bookmarks b "
      "LEFT JOIN moz_places p ON p.id=b.fk WHERE b.type != 3 OR b.type IS NULL "
      "ORDER BY b.parent,b.position"));
  if (!rows.is_valid())
    return std::nullopt;
  struct Entry {
    int64_t id;
    std::string title;
    std::string url;
  };
  std::map<int64_t, std::vector<Entry>> children;
  std::set<int64_t> ids;
  size_t remaining = kMaxImportBytes;
  using Type = sql::ColumnType;
  while (rows.Step()) {
    const auto title_type = rows.GetColumnType(2);
    if (ids.size() == kMaxBookmarkNodes ||
        rows.GetColumnType(0) != Type::kInteger ||
        rows.GetColumnType(1) != Type::kInteger ||
        (title_type != Type::kText && title_type != Type::kNull) ||
        rows.GetColumnType(4) != Type::kInteger)
      return std::nullopt;
    const auto id = rows.ColumnInt64(0);
    const auto type = rows.ColumnInt64(4);
    if (id <= 0 || !ids.insert(id).second || (type != 1 && type != 2) ||
        rows.GetColumnType(3) != (type == 1 ? Type::kText : Type::kNull))
      return std::nullopt;
    auto title = rows.ColumnString(2);
    auto url = rows.ColumnString(3);
    if (title.size() + url.size() > remaining || !base::IsStringUTF8(title) ||
        (type == 1 && (!base::IsStringUTF8(url) || !GURL(url).is_valid())))
      return std::nullopt;
    remaining -= title.size() + url.size();
    children[rows.ColumnInt64(1)].push_back(
        {id, std::move(title), std::move(url)});
  }
  if (failed || !rows.Succeeded() || children[0].size() != 1 ||
      !children[0][0].url.empty())
    return std::nullopt;
  auto collect = [&](auto& self, int64_t parent,
                     int depth) -> std::optional<List> {
    ids.erase(parent);
    List items;
    for (const auto& entry : children[parent]) {
      Dict node;
      node.Set("title", entry.title);
      if (!entry.url.empty()) {
        ids.erase(entry.id);
        node.Set("url", entry.url);
      } else {
        if (depth >= 32)
          return std::nullopt;
        auto nested = self(self, entry.id, depth + 1);
        if (!nested)
          return std::nullopt;
        node.Set("children", std::move(*nested));
      }
      items.Append(std::move(node));
    }
    return items;
  };
  auto tree = collect(collect, children[0][0].id, 0);
  // Unreachable records include cycles, orphans and children of URL nodes.
  if (!ids.empty())
    return std::nullopt;
  return tree;
}

bool ValidChromeNode(const Dict& node, int depth) {
  const auto* type = node.FindString("type");
  if (!type || !node.FindString("name"))
    return false;
  if (*type == "url") {
    const auto* url = node.FindString("url");
    return url && GURL(*url).is_valid() && !node.contains("children");
  }
  const auto* children = node.FindList("children");
  return *type == "folder" && depth < 32 && children && !node.contains("url") &&
         std::ranges::all_of(
             *children,
             [depth](const base::Value& child) {
               return child.is_dict() &&
                      ValidChromeNode(child.GetDict(), depth + 1);
             });
}
}  // namespace

std::vector<ImportSource> FindImportSources() {
  std::vector<ImportSource> found;
  auto add = [&](ImportSource::Format format, std::string label,
                 const Path& file) {
    base::File::Info info;
    if (base::GetFileInfo(file, &info) && !info.is_directory) {
      found.push_back({format, std::move(label),
                       file.DirName().BaseName().AsUTF8Unsafe(), file,
                       info.last_modified});
    }
  };
  auto profiles = [&](const Path& root, const char* label,
                      ImportSource::Format format) {
    base::FileEnumerator dirs(root, false, base::FileEnumerator::DIRECTORIES);
    for (auto dir = dirs.Next(); !dir.empty(); dir = dirs.Next()) {
      if (format == ImportSource::kZen) {
        const auto session = dir.AppendASCII("zen-sessions.jsonlz4");
        add(format, label,
            base::PathExists(session) ? session
                                      : dir.AppendASCII("places.sqlite"));
        continue;
      }
      add(format, label,
          dir.AppendASCII(format == ImportSource::kChrome ? "Bookmarks"
                                                          : "places.sqlite"));
    }
  };
  const auto* command = base::CommandLine::ForCurrentProcess();
  if (command->HasSwitch("open-agent")) {
    return {};  // Disposable agent sessions must not discover local profiles.
  }
  if (command->HasSwitch("automation-socket")) {
    // Automated onboarding must never enumerate the host's personal data.
    auto root = command->GetSwitchValuePath("user-data-dir");
    profiles(root.AppendASCII("Chrome"), "Import from Chrome",
             ImportSource::kChrome);
    profiles(root.AppendASCII("Firefox"), "Import from Firefox",
             ImportSource::kPlaces);
    profiles(root.AppendASCII("Zen"), "Import from Zen", ImportSource::kZen);
#if BUILDFLAG(IS_MAC)
    add(ImportSource::kSafari, "Import from Safari",
        root.AppendASCII("Safari/Bookmarks.plist"));
#endif
  } else {
#if BUILDFLAG(IS_WIN)
    auto local = base::PathService::CheckedGet(base::DIR_LOCAL_APP_DATA);
    auto roaming = base::PathService::CheckedGet(base::DIR_ROAMING_APP_DATA);
    auto chrome = local.AppendASCII("Google/Chrome/User Data");
    auto firefox = roaming.AppendASCII("Mozilla/Firefox/Profiles");
    auto zen = roaming.AppendASCII("zen/Profiles");
    auto arc = local.AppendASCII(
        "Packages/TheBrowserCompany.Arc_ttt1ap7aakyb4/LocalCache/Local/Arc");
#elif BUILDFLAG(IS_MAC)
    auto library = base::GetHomeDir().AppendASCII("Library");
    auto apps = library.AppendASCII("Application Support");
    auto chrome = apps.AppendASCII("Google/Chrome");
    auto firefox = apps.AppendASCII("Firefox/Profiles");
    auto zen = apps.AppendASCII("zen/Profiles");
    auto arc = apps.AppendASCII("Arc");
    add(ImportSource::kSafari, "Import from Safari",
        library.AppendASCII("Safari/Bookmarks.plist"));
#else
    auto home = base::GetHomeDir();
    auto chrome = home.AppendASCII(".config/google-chrome");
    auto firefox = home.AppendASCII(".mozilla/firefox");
    auto zen = home.AppendASCII(".zen");
    auto arc = home.AppendASCII(".config/Arc");
    profiles(home.AppendASCII(".var/app/app.zen_browser.zen/.zen"),
             "Import from Zen", ImportSource::kZen);
    profiles(home.AppendASCII("snap/firefox/common/.mozilla/firefox"),
             "Import from Firefox", ImportSource::kPlaces);
#endif
    profiles(chrome, "Import from Chrome", ImportSource::kChrome);
    profiles(firefox, "Import from Firefox", ImportSource::kPlaces);
    profiles(zen, "Import from Zen", ImportSource::kZen);
    add(ImportSource::kSidebar, "Import from Arc",
        arc.AppendASCII("StorableSidebar.json"));
  }
  std::ranges::stable_sort(found, std::greater<>(), &ImportSource::modified);
  return found;
}

std::optional<Dict> ReadImportSource(const ImportSource& source) {
  std::optional<List> bookmarks;
  if (source.format == ImportSource::kPlaces) {
    bookmarks = ReadPlaces(source.file);
#if BUILDFLAG(IS_MAC)
  } else if (source.format == ImportSource::kSafari) {
    bookmarks = ReadSafariBookmarks(source.file);
#endif
  } else {
    std::string json;
    if (!base::ReadFileToStringWithMaxSize(source.file, &json, kMaxImportBytes))
      return std::nullopt;
    auto doc = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
    if (!doc || !FitsImportBudget(*doc))
      return std::nullopt;
    if (source.format == ImportSource::kSidebar)
      return doc;
    auto* roots = doc->FindDict("roots");
    if (!roots)
      return std::nullopt;
    bookmarks.emplace();
    for (auto [key, root] : *roots) {
      if (!root.is_dict() || !root.GetDict().FindList("children") ||
          !ValidChromeNode(root.GetDict(), 0))
        return std::nullopt;
      bookmarks->Append(std::move(root));
    }
  }
  if (!bookmarks || bookmarks->empty())
    return std::nullopt;
  return Dict().Set("bookmarks", std::move(*bookmarks));
}
}  // namespace open_desktop
