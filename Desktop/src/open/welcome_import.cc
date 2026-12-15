#include "open/welcome_import.h"

#include <algorithm>
#include <map>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "open/sidebar_import.h"
#include "sql/database.h"
#include "sql/statement.h"

namespace open_desktop {
namespace {
using Path = base::FilePath;
using Dict = base::DictValue;
using List = base::ListValue;

std::optional<List> ReadPlaces(const Path& path) {
  sql::Database places(
      sql::DatabaseOptions().set_read_only(true).set_exclusive_locking(false),
      "FirefoxImporter");
  if (!places.Open(path))
    return std::nullopt;
  // Keep folder order, exclude separators and start at the Places root.
  sql::Statement rows(places.GetUniqueStatement(
      "SELECT b.id,b.parent,b.title,p.url FROM moz_bookmarks b "
      "LEFT JOIN moz_places p ON p.id=b.fk WHERE b.type IN (1,2) "
      "ORDER BY b.parent,b.position"));
  struct Entry {
    int64_t id;
    std::string title;
    std::string url;
  };
  std::map<int64_t, std::vector<Entry>> children;
  size_t count = 0;
  while (rows.Step()) {
    if (++count > 2500)
      return std::nullopt;
    children[rows.ColumnInt64(1)].push_back(
        {rows.ColumnInt64(0), rows.ColumnString(2), rows.ColumnString(3)});
  }
  if (!rows.Succeeded() || children[0].size() != 1)
    return std::nullopt;
  auto collect = [&](auto& self, int64_t parent, int depth) -> List {
    List items;
    for (const auto& entry : children[parent]) {
      Dict node;
      node.Set("title", entry.title);
      if (!entry.url.empty())
        node.Set("url", entry.url);
      else if (depth < 32)
        node.Set("children", self(self, entry.id, depth + 1));
      items.Append(std::move(node));
    }
    return items;
  };
  return collect(collect, children[0][0].id, 0);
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
      add(format, label,
          dir.AppendASCII(format == ImportSource::kChrome ? "Bookmarks"
                                                          : "places.sqlite"));
    }
  };
  const auto* command = base::CommandLine::ForCurrentProcess();
  if (command->HasSwitch("automation-socket")) {
    // Automated onboarding must never enumerate the host's personal data.
    profiles(command->GetSwitchValuePath("user-data-dir").AppendASCII("Chrome"),
             "Import from Chrome", ImportSource::kChrome);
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
             "Import from Zen", ImportSource::kPlaces);
    profiles(home.AppendASCII("snap/firefox/common/.mozilla/firefox"),
             "Import from Firefox", ImportSource::kPlaces);
#endif
    profiles(chrome, "Import from Chrome", ImportSource::kChrome);
    profiles(firefox, "Import from Firefox", ImportSource::kPlaces);
    profiles(zen, "Import from Zen", ImportSource::kPlaces);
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
      if (root.is_dict() && root.GetDict().FindList("children"))
        bookmarks->Append(std::move(root));
    }
  }
  if (!bookmarks || bookmarks->empty())
    return std::nullopt;
  return Dict().Set("bookmarks", std::move(*bookmarks));
}
}  // namespace open_desktop
