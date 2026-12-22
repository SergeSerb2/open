#ifndef OPEN_ARCHIVE_DATABASE_H_
#define OPEN_ARCHIVE_DATABASE_H_

#include <stdint.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/function_ref.h"
#include "base/time/time.h"
#include "sql/database.h"
#include "sql/meta_table.h"
#include "third_party/skia/include/core/SkBitmap.h"

namespace sql {
class Statement;
}

namespace open_desktop {

// Stored in the database. Do not renumber.
enum class ArchiveReason { kUnused = 0, kClosed = 1, kCleared = 2 };

struct ArchivePage {
  std::string url;
  base::Time time;
  // A pickled SerializedNavigationEntry, with the scroll position.
  std::string state;
};

struct ArchiveEntry {
  ArchiveEntry();
  ArchiveEntry(ArchiveEntry&&);
  ArchiveEntry& operator=(ArchiveEntry&&);
  ~ArchiveEntry();

  // The ID of the tab. A restored tab keeps it.
  std::string id;
  base::Time time;
  ArchiveReason reason = ArchiveReason::kClosed;
  // Empty for an Essential.
  std::string space;
  std::string space_name;
  std::string container;
  std::string url;
  std::u16string title;
  // An OpenTabData::Record().
  std::string record;
  // The tabs beside it in the same place, and how many were above it.
  std::string previous;
  std::string next;
  int position = 0;
  SkBitmap icon;
  // The navigation history, and which page of it was open.
  std::vector<ArchivePage> pages;
  int page = 0;
};

struct ArchiveQuery {
  ArchiveQuery();
  ArchiveQuery(const ArchiveQuery&);
  ~ArchiveQuery();

  std::u16string text;
  // Empty for every Space.
  std::string space;
  // -1 for every reason.
  int reason = -1;
  int offset = 0;
  int limit = 100;
  // Never shown: locked Spaces, and tabs that are open again.
  std::vector<std::string> hidden_spaces;
  std::vector<std::string> hidden_ids;
};

struct ArchiveRow {
  std::string id;
  base::Time time;
  ArchiveReason reason;
  std::string space;
  std::string space_name;
  std::string container;
  std::string url;
  std::u16string title;
  // Encoded PNG, or empty.
  std::string icon;
};

struct ArchiveResult {
  ArchiveResult();
  ArchiveResult(ArchiveResult&&);
  ArchiveResult& operator=(ArchiveResult&&);
  ~ArchiveResult();

  struct Day {
    base::Time start;
    int count;
  };
  struct SpaceCount {
    std::string id;
    std::string name;
    int count;
  };
  // Entries that match, and entries in the Archive.
  int total = 0;
  int all = 0;
  // Newest first. Together the days hold `total` entries.
  std::vector<Day> days;
  std::vector<SpaceCount> spaces;
  std::vector<ArchiveRow> rows;
};

// The archived tabs of one profile. Lives on a sequence that may block.
class ArchiveDatabase {
 public:
  explicit ArchiveDatabase(const base::FilePath& path);
  ArchiveDatabase(const ArchiveDatabase&) = delete;
  ArchiveDatabase& operator=(const ArchiveDatabase&) = delete;
  ~ArchiveDatabase();

  // Adds every entry, or none. True once they are on disk.
  bool Add(std::vector<ArchiveEntry> entries);
  ArchiveResult Query(const ArchiveQuery& query);
  // Newest first. The IDs that are not in the Archive are left out.
  std::vector<ArchiveEntry> Load(const std::vector<std::string>& ids);
  std::map<std::string, ArchiveReason> Reasons(
      const std::vector<std::string>& ids);

  // These return the IDs that they removed.
  std::vector<std::string> Remove(const std::vector<std::string>& ids);
  std::vector<std::string> Clear(base::Time begin,
                                 base::Time end,
                                 const std::vector<std::string>& keep_spaces);
  std::vector<std::string> ForgetSite(const std::string& domain);
  // Drops the pages that were visited in [begin, end), and the entries that
  // were showing one. Without `urls`, every address matches. With them, a pinned
  // address goes too. It has no time.
  std::vector<std::string> Forget(
      base::Time begin,
      base::Time end,
      const std::optional<std::vector<std::string>>& urls);

 private:
  bool Open();
  void OnError(int error, sql::Statement* statement);
  bool AddOne(const ArchiveEntry& entry);
  // Runs `change` in one transaction, and drops the pages and icons that belong
  // to no entry then.
  bool Write(base::FunctionRef<bool()> change);
  // Adds the IDs that were there to `removed`.
  bool Erase(const std::vector<std::string>& ids,
             std::vector<std::string>* removed);
  std::vector<std::string> ForgetWhere(
      base::Time begin,
      base::Time end,
      bool pins,
      base::FunctionRef<bool(const std::string&)> match);

  const base::FilePath path_;
  sql::Database db_;
  sql::MetaTable meta_;
  bool open_ = false;
};

}  // namespace open_desktop

#endif  // OPEN_ARCHIVE_DATABASE_H_
