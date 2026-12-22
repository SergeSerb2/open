#include "open/archive_database.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/i18n/case_conversion.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "components/url_formatter/url_formatter.h"
#include "sql/recovery.h"
#include "sql/statement.h"
#include "sql/transaction.h"
#include "ui/gfx/codec/png_codec.h"
#include "url/gurl.h"

namespace open_desktop {
namespace {

constexpr int kVersion = 1;

// `seq` keeps the sidebar order of tabs that were archived together.
constexpr char kSchema[] =
    "CREATE TABLE IF NOT EXISTS entries("
    "seq INTEGER PRIMARY KEY AUTOINCREMENT,"
    "id TEXT NOT NULL UNIQUE,"
    "time INTEGER NOT NULL,"
    "reason INTEGER NOT NULL,"
    "space TEXT NOT NULL,"
    "space_name TEXT NOT NULL,"
    "container TEXT NOT NULL,"
    "url TEXT NOT NULL,"
    "title TEXT NOT NULL,"
    "search TEXT NOT NULL,"
    "record TEXT NOT NULL,"
    "previous TEXT NOT NULL,"
    "next TEXT NOT NULL,"
    "position INTEGER NOT NULL,"
    "icon INTEGER,"
    "page INTEGER NOT NULL);"
    "CREATE INDEX IF NOT EXISTS entries_time ON entries(time, seq);"
    "CREATE TABLE IF NOT EXISTS pages("
    "id TEXT NOT NULL,"
    "n INTEGER NOT NULL,"
    "url TEXT NOT NULL,"
    "time INTEGER NOT NULL,"
    "state BLOB NOT NULL,"
    "PRIMARY KEY(id, n));"
    "CREATE INDEX IF NOT EXISTS pages_url ON pages(url);"
    "CREATE TABLE IF NOT EXISTS icons("
    "id INTEGER PRIMARY KEY,"
    "png BLOB NOT NULL UNIQUE)";

std::string Fold(std::u16string_view text) {
  return base::UTF16ToUTF8(base::i18n::FoldCase(text));
}

// The text that a search looks at: what a person reads in the row.
std::string SearchText(const ArchiveEntry& entry) {
  return base::StrCat(
      {Fold(entry.title), "\n",
       Fold(url_formatter::FormatUrl(
           GURL(entry.url),
           url_formatter::kFormatUrlOmitDefaults |
               url_formatter::kFormatUrlOmitHTTPS,
           base::UnescapeRule::SPACES, nullptr, nullptr, nullptr))});
}

std::string Marks(size_t count) {
  std::vector<std::string> marks(count, "?");
  return base::JoinString(marks, ",");
}

struct Filter {
  std::string where = "1";
  std::vector<std::string> texts;

  void NotIn(std::string_view column, const std::vector<std::string>& values) {
    if (values.empty())
      return;
    base::StrAppend(&where,
                    {" AND ", column, " NOT IN (", Marks(values.size()), ")"});
    texts.insert(texts.end(), values.begin(), values.end());
  }
};

void Bind(sql::Statement& statement, const std::vector<std::string>& texts) {
  for (size_t i = 0; i < texts.size(); ++i)
    statement.BindString(static_cast<int>(i), texts[i]);
}

// The record of a tab without its pinned address, if that matches. A record that
// nobody can read may hold one too.
std::optional<std::string> WithoutPin(
    const std::string& record,
    base::FunctionRef<bool(const std::string&)> match) {
  auto row = base::JSONReader::ReadDict(record, base::JSON_PARSE_RFC);
  if (!row)
    return "{}";
  const auto* pin = row->FindString("pin");
  if (!pin || !match(*pin))
    return std::nullopt;
  for (const auto* key : {"pin", "title", "folder", "live_item"})
    row->Remove(key);
  return base::WriteJson(*row);
}

}  // namespace

ArchiveEntry::ArchiveEntry() = default;
ArchiveEntry::ArchiveEntry(ArchiveEntry&&) = default;
ArchiveEntry& ArchiveEntry::operator=(ArchiveEntry&&) = default;
ArchiveEntry::~ArchiveEntry() = default;
ArchiveQuery::ArchiveQuery() = default;
ArchiveQuery::ArchiveQuery(const ArchiveQuery&) = default;
ArchiveQuery::~ArchiveQuery() = default;
ArchiveResult::ArchiveResult() = default;
ArchiveResult::ArchiveResult(ArchiveResult&&) = default;
ArchiveResult& ArchiveResult::operator=(ArchiveResult&&) = default;
ArchiveResult::~ArchiveResult() = default;

ArchiveDatabase::ArchiveDatabase(const base::FilePath& path)
    : path_(path),
      db_(sql::DatabaseOptions().set_flush_to_media(true),
          sql::Database::Tag("OpenArchive")) {}

ArchiveDatabase::~ArchiveDatabase() = default;

bool ArchiveDatabase::Open() {
  if (open_)
    return true;
  db_.Close();
  db_.reset_error_callback();
  db_.set_error_callback(base::BindRepeating(&ArchiveDatabase::OnError,
                                             base::Unretained(this)));
  meta_.Reset();
  if (!db_.Open(path_))
    return false;
  sql::Transaction transaction(&db_);
  // A newer Open wrote this file. Leave it alone.
  if (!transaction.Begin() || !meta_.Init(&db_, kVersion, kVersion) ||
      meta_.GetCompatibleVersionNumber() > kVersion || !db_.Execute(kSchema) ||
      !transaction.Commit()) {
    return false;
  }
  open_ = true;
  return true;
}

void ArchiveDatabase::OnError(int error, sql::Statement*) {
  LOG(ERROR) << "Archive: " << db_.GetErrorMessage();
  // A recovered file must be opened again.
  if (sql::Recovery::RecoverIfPossible(
          &db_, error, sql::Recovery::Strategy::kRecoverWithMetaVersionOrRaze)) {
    open_ = false;
  }
}

bool ArchiveDatabase::Write(base::FunctionRef<bool()> change) {
  // OnError() recovers a damaged file. The change must still reach what is left.
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (!Open())
      continue;
    sql::Transaction transaction(&db_);
    if (transaction.Begin() && change() &&
        db_.Execute("DELETE FROM pages WHERE id NOT IN "
                    "(SELECT id FROM entries)") &&
        db_.Execute("DELETE FROM icons WHERE id NOT IN "
                    "(SELECT icon FROM entries WHERE icon IS NOT NULL)") &&
        transaction.Commit()) {
      return true;
    }
    if (open_)
      return false;
  }
  return false;
}

bool ArchiveDatabase::Add(std::vector<ArchiveEntry> entries) {
  return Write([&] {
    return std::ranges::all_of(
        entries, [&](const auto& entry) { return AddOne(entry); });
  });
}

bool ArchiveDatabase::AddOne(const ArchiveEntry& entry) {
  std::optional<int64_t> icon;
  if (!entry.icon.drawsNothing()) {
    if (auto png = gfx::PNGCodec::EncodeBGRASkBitmap(
            entry.icon, /*discard_transparency=*/false)) {
      sql::Statement add(
          db_.GetUniqueStatement("INSERT OR IGNORE INTO icons(png) VALUES(?)"));
      add.BindBlob(0, base::span<const uint8_t>(*png));
      if (!add.Run())
        return false;
      sql::Statement find(
          db_.GetUniqueStatement("SELECT id FROM icons WHERE png=?"));
      find.BindBlob(0, base::span<const uint8_t>(*png));
      if (!find.Step())
        return false;
      icon = find.ColumnInt64(0);
    }
  }
  sql::Statement row(db_.GetUniqueStatement(
      "INSERT OR REPLACE INTO entries(id,time,reason,space,space_name,"
      "container,url,title,search,record,previous,next,position,icon,page) "
      "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
  row.BindString(0, entry.id);
  row.BindTime(1, entry.time);
  row.BindInt(2, static_cast<int>(entry.reason));
  row.BindString(3, entry.space);
  row.BindString(4, entry.space_name);
  row.BindString(5, entry.container);
  row.BindString(6, entry.url);
  row.BindString16(7, entry.title);
  row.BindString(8, SearchText(entry));
  row.BindString(9, entry.record);
  row.BindString(10, entry.previous);
  row.BindString(11, entry.next);
  row.BindInt(12, entry.position);
  if (icon)
    row.BindInt64(13, *icon);
  else
    row.BindNull(13);
  row.BindInt(14, entry.page);
  if (!row.Run())
    return false;
  sql::Statement old(db_.GetUniqueStatement("DELETE FROM pages WHERE id=?"));
  old.BindString(0, entry.id);
  if (!old.Run())
    return false;
  for (size_t i = 0; i < entry.pages.size(); ++i) {
    const auto& page = entry.pages[i];
    sql::Statement add(db_.GetUniqueStatement(
        "INSERT INTO pages(id,n,url,time,state) VALUES(?,?,?,?,?)"));
    add.BindString(0, entry.id);
    add.BindInt(1, static_cast<int>(i));
    add.BindString(2, page.url);
    add.BindTime(3, page.time);
    add.BindBlob(4, base::as_byte_span(page.state));
    if (!add.Run())
      return false;
  }
  return true;
}

ArchiveResult ArchiveDatabase::Query(const ArchiveQuery& query) {
  ArchiveResult result;
  if (!Open())
    return result;
  Filter shown;
  shown.NotIn("space", query.hidden_spaces);
  shown.NotIn("entries.id", query.hidden_ids);

  sql::Statement spaces(db_.GetUniqueStatement(base::StrCat(
      {"SELECT space, space_name, COUNT(*), MAX(seq) FROM entries WHERE ",
       shown.where, " GROUP BY space ORDER BY 4 DESC"})));
  Bind(spaces, shown.texts);
  while (spaces.Step()) {
    result.spaces.push_back({spaces.ColumnString(0), spaces.ColumnString(1),
                             spaces.ColumnInt(2)});
    result.all += spaces.ColumnInt(2);
  }

  Filter match = shown;
  for (const auto& word :
       base::SplitString(base::i18n::FoldCase(query.text),
                         base::kWhitespaceUTF16, base::TRIM_WHITESPACE,
                         base::SPLIT_WANT_NONEMPTY)) {
    match.where += " AND instr(search, ?) > 0";
    match.texts.push_back(base::UTF16ToUTF8(word));
  }
  if (!query.space.empty()) {
    match.where += " AND space = ?";
    match.texts.push_back(query.space);
  }
  if (query.reason >= 0)
    match.where += " AND reason = " + base::NumberToString(query.reason);

  sql::Statement times(db_.GetUniqueStatement(
      base::StrCat({"SELECT time FROM entries WHERE ", match.where,
                    " ORDER BY time DESC, seq DESC"})));
  Bind(times, match.texts);
  while (times.Step()) {
    const base::Time time = times.ColumnTime(0);
    if (result.days.empty() || time < result.days.back().start)
      result.days.push_back({time.LocalMidnight(), 0});
    ++result.days.back().count;
    ++result.total;
  }

  sql::Statement rows(db_.GetUniqueStatement(base::StrCat(
      {"SELECT entries.id,time,reason,space,space_name,container,url,title,png "
       "FROM entries LEFT JOIN icons ON icons.id=entries.icon WHERE ",
       match.where, " ORDER BY time DESC, seq DESC LIMIT ",
       base::NumberToString(query.limit), " OFFSET ",
       base::NumberToString(query.offset)})));
  Bind(rows, match.texts);
  while (rows.Step()) {
    result.rows.push_back({rows.ColumnString(0), rows.ColumnTime(1),
                           static_cast<ArchiveReason>(rows.ColumnInt(2)),
                           rows.ColumnString(3), rows.ColumnString(4),
                           rows.ColumnString(5), rows.ColumnString(6),
                           rows.ColumnString16(7), rows.ColumnBlobAsString(8)});
  }
  return result;
}

std::vector<ArchiveEntry> ArchiveDatabase::Load(
    const std::vector<std::string>& ids) {
  std::vector<ArchiveEntry> entries;
  if (!Open())
    return entries;
  std::vector<std::pair<int64_t, ArchiveEntry>> found;
  for (const auto& id : ids) {
    sql::Statement row(db_.GetUniqueStatement(
        "SELECT seq,time,reason,space,space_name,container,url,title,record,"
        "previous,next,position,page FROM entries WHERE id=?"));
    row.BindString(0, id);
    if (!row.Step())
      continue;
    ArchiveEntry entry;
    entry.id = id;
    entry.time = row.ColumnTime(1);
    entry.reason = static_cast<ArchiveReason>(row.ColumnInt(2));
    entry.space = row.ColumnString(3);
    entry.space_name = row.ColumnString(4);
    entry.container = row.ColumnString(5);
    entry.url = row.ColumnString(6);
    entry.title = row.ColumnString16(7);
    entry.record = row.ColumnString(8);
    entry.previous = row.ColumnString(9);
    entry.next = row.ColumnString(10);
    entry.position = row.ColumnInt(11);
    const int current = row.ColumnInt(12);
    sql::Statement pages(db_.GetUniqueStatement(
        "SELECT n,url,time,state FROM pages WHERE id=? ORDER BY n"));
    pages.BindString(0, id);
    // History can lose pages, so the number is not the index. A damaged file
    // can lose the page that was open. The entry still has its address.
    bool shown = false;
    auto show = [&](bool stored) {
      entry.page = static_cast<int>(entry.pages.size());
      if (!stored)
        entry.pages.push_back({entry.url, entry.time, std::string()});
      shown = true;
    };
    while (pages.Step()) {
      if (!shown && pages.ColumnInt(0) >= current)
        show(pages.ColumnInt(0) == current);
      entry.pages.push_back({pages.ColumnString(1), pages.ColumnTime(2),
                             pages.ColumnBlobAsString(3)});
    }
    if (!shown)
      show(false);
    found.emplace_back(row.ColumnInt64(0), std::move(entry));
  }
  std::ranges::sort(found, [](const auto& a, const auto& b) {
    return std::tie(a.second.time, a.first) > std::tie(b.second.time, b.first);
  });
  for (auto& [seq, entry] : found)
    entries.push_back(std::move(entry));
  return entries;
}

std::map<std::string, ArchiveReason> ArchiveDatabase::Reasons(
    const std::vector<std::string>& ids) {
  std::map<std::string, ArchiveReason> reasons;
  if (!Open())
    return reasons;
  for (const auto& id : ids) {
    sql::Statement row(
        db_.GetUniqueStatement("SELECT reason FROM entries WHERE id=?"));
    row.BindString(0, id);
    if (row.Step())
      reasons.emplace(id, static_cast<ArchiveReason>(row.ColumnInt(0)));
  }
  return reasons;
}

bool ArchiveDatabase::Erase(const std::vector<std::string>& ids,
                            std::vector<std::string>* removed) {
  for (const auto& id : ids) {
    sql::Statement remove(
        db_.GetUniqueStatement("DELETE FROM entries WHERE id=?"));
    remove.BindString(0, id);
    if (!remove.Run())
      return false;
    if (db_.GetLastChangeCount() > 0)
      removed->push_back(id);
  }
  return true;
}

std::vector<std::string> ArchiveDatabase::Remove(
    const std::vector<std::string>& ids) {
  std::vector<std::string> removed;
  const bool done = Write([&] {
    removed.clear();
    return Erase(ids, &removed);
  });
  return done ? removed : std::vector<std::string>();
}

std::vector<std::string> ArchiveDatabase::Clear(
    base::Time begin,
    base::Time end,
    const std::vector<std::string>& keep_spaces) {
  Filter filter{.where = "time>=? AND time<?"};
  filter.NotIn("space", keep_spaces);
  std::vector<std::string> removed;
  const bool done = Write([&] {
    removed.clear();
    std::vector<std::string> ids;
    sql::Statement find(db_.GetUniqueStatement(
        base::StrCat({"SELECT id FROM entries WHERE ", filter.where})));
    find.BindTime(0, begin);
    find.BindTime(1, end);
    for (size_t i = 0; i < filter.texts.size(); ++i)
      find.BindString(static_cast<int>(i) + 2, filter.texts[i]);
    while (find.Step())
      ids.push_back(find.ColumnString(0));
    return find.Succeeded() && Erase(ids, &removed);
  });
  // Nothing of what is gone stays in the free pages of the file.
  if (done && !removed.empty())
    std::ignore = db_.Vacuum();
  return done ? removed : std::vector<std::string>();
}

std::vector<std::string> ArchiveDatabase::Forget(
    base::Time begin,
    base::Time end,
    const std::optional<std::vector<std::string>>& urls) {
  std::set<std::string> wanted;
  if (urls)
    wanted.insert(urls->begin(), urls->end());
  return ForgetWhere(begin, end, urls.has_value(), [&](const std::string& url) {
    return !urls || wanted.contains(url);
  });
}

std::vector<std::string> ArchiveDatabase::ForgetSite(
    const std::string& domain) {
  return ForgetWhere(
      base::Time::Min(), base::Time::Max(), /*pins=*/true,
      [&](const std::string& url) { return GURL(url).DomainIs(domain); });
}

std::vector<std::string> ArchiveDatabase::ForgetWhere(
    base::Time begin,
    base::Time end,
    bool pins,
    base::FunctionRef<bool(const std::string&)> match) {
  auto goes = [&](const std::string& url, base::Time time) {
    return time >= begin && time < end && match(url);
  };
  std::vector<std::string> removed;
  bool changed = false;
  const bool done = Write([&] {
    removed.clear();
    // The page that a tab showed makes the entry. Without it, nothing is left.
    std::set<std::string> gone;
    std::map<std::string, base::Time> shown;
    std::vector<int64_t> rows;
    sql::Statement pages(db_.GetUniqueStatement(
        "SELECT p.rowid,p.id,p.url,p.time,p.n=e.page "
        "FROM pages p JOIN entries e ON e.id=p.id"));
    while (pages.Step()) {
      const std::string id = pages.ColumnString(1);
      const base::Time time = pages.ColumnTime(3);
      if (pages.ColumnBool(4))
        shown.emplace(id, time);
      if (!goes(pages.ColumnString(2), time))
        continue;
      if (pages.ColumnBool(4))
        gone.insert(id);
      else
        rows.push_back(pages.ColumnInt64(0));
    }
    // The entry has the address too. Its time counts if that page is lost.
    std::vector<std::pair<std::string, std::string>> records;
    sql::Statement entries(
        db_.GetUniqueStatement("SELECT id,url,time,record FROM entries"));
    while (entries.Step()) {
      const std::string id = entries.ColumnString(0);
      const auto page = shown.find(id);
      if (goes(entries.ColumnString(1),
               page == shown.end() ? entries.ColumnTime(2) : page->second)) {
        gone.insert(id);
      } else if (pins) {
        if (auto record = WithoutPin(entries.ColumnString(3), match))
          records.emplace_back(id, *std::move(record));
      }
    }
    if (!pages.Succeeded() || !entries.Succeeded())
      return false;
    for (int64_t row : rows) {
      sql::Statement remove(
          db_.GetUniqueStatement("DELETE FROM pages WHERE rowid=?"));
      remove.BindInt64(0, row);
      if (!remove.Run())
        return false;
    }
    for (const auto& [id, record] : records) {
      sql::Statement update(
          db_.GetUniqueStatement("UPDATE entries SET record=? WHERE id=?"));
      update.BindString(0, record);
      update.BindString(1, id);
      if (!update.Run())
        return false;
    }
    changed = !gone.empty() || !rows.empty() || !records.empty();
    return Erase({gone.begin(), gone.end()}, &removed);
  });
  if (done && changed)
    std::ignore = db_.Vacuum();
  return done ? removed : std::vector<std::string>();
}

}  // namespace open_desktop
