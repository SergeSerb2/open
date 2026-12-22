#include "open/sidebar_file.h"

#include <algorithm>
#include <atomic>
#include <initializer_list>
#include <map>
#include <set>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/file_enumerator.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/process/process.h"
#include "base/system/sys_info.h"
#include "base/task/thread_pool.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/token.h"
#include "base/uuid.h"

namespace open_desktop {
namespace {

constexpr char kKey[] = "open.sidebar_file";
// Version 1 named the split in the row of each pane.
constexpr int kVersion = 2;
constexpr base::TimeDelta kFirstRetry = base::Seconds(1);
constexpr base::TimeDelta kLastRetry = base::Minutes(1);

std::atomic<SidebarFile::Fault> fault_step = SidebarFile::Fault::kNone;
std::atomic<int> fault_count = 0;

const std::string* Uuid(const base::DictValue& item, std::string_view key) {
  const auto* id = item.FindString(key);
  return id && base::Uuid::ParseLowercase(*id).is_valid() ? id : nullptr;
}

bool OptionalStrings(const base::DictValue& item,
                     std::initializer_list<std::string_view> keys) {
  for (auto key : keys) {
    if (item.contains(key) && !item.FindString(key))
      return false;
  }
  return true;
}

// Gives a file of version 1 the rows of version 2. Valid() judges the result.
void Upgrade(base::DictValue& document) {
  auto* tabs = document.FindList("tabs");
  if (document.FindInt("version") != 1 || !tabs)
    return;
  std::map<std::string, base::DictValue> splits;
  for (auto& value : *tabs) {
    auto* row = value.GetIfDict();
    const auto split = row ? row->Extract("split") : std::nullopt;
    if (!split)
      continue;
    auto layout = row->Extract("layout");
    const auto id = split->is_string() ? split->GetString() : std::string();
    auto& item = splits[id];
    item.Set("id", id);
    item.Set("layout", layout ? std::move(*layout) : base::Value("vsep"));
    const auto* tab = row->FindString("id");
    item.EnsureList("tabs")->Append(tab ? *tab : std::string());
  }
  base::ListValue rows;
  for (auto& [id, item] : splits) {
    // An import could name a split whose other pane was a normal tab.
    if (item.FindList("tabs")->size() > 1)
      rows.Append(std::move(item));
  }
  document.Set("splits", std::move(rows));
  document.Set("version", kVersion);
}

// Readers use every field without a check, so a file is good only as a whole.
bool Valid(const base::DictValue& document) {
  const auto* spaces = document.FindList("spaces");
  const auto* folders = document.FindList("folders");
  const auto* tabs = document.FindList("tabs");
  const auto* splits = document.FindList("splits");
  const auto* order = document.FindList("order");
  const auto* active = document.FindString("active");
  if (document.FindInt("version") != kVersion || !spaces || spaces->empty() ||
      !folders || !tabs || !splits || !order || !active ||
      !OptionalStrings(document, {"id"}))
    return false;

  std::set<std::string> space_ids;
  for (const auto& value : *spaces) {
    const auto* item = value.GetIfDict();
    const auto* id = item ? item->FindString("id") : nullptr;
    if (!id || id->empty() || !item->FindString("name") ||
        !OptionalStrings(*item, {"icon", "theme", "container"}) ||
        !space_ids.insert(*id).second)
      return false;
    const auto* theme = item->FindString("theme");
    if (theme && !base::JSONReader::ReadDict(*theme, base::JSON_PARSE_RFC))
      return false;
  }
  if (!space_ids.contains(*active))
    return false;

  std::map<std::string, const base::DictValue*> by_id;
  for (const auto& value : *folders) {
    const auto* item = value.GetIfDict();
    const auto* id = item ? Uuid(*item, "id") : nullptr;
    const auto* space = item ? item->FindString("space") : nullptr;
    if (!id || !space || !space_ids.contains(*space) ||
        !item->FindString("name") || !item->FindBool("collapsed") ||
        !OptionalStrings(*item, {"parent"}) || !by_id.emplace(*id, item).second)
      return false;
  }
  for (const auto& [id, folder] : by_id) {
    size_t depth = 1;
    for (const auto* parent = folder->FindString("parent"); parent; ++depth) {
      auto it = by_id.find(*parent);
      if (it == by_id.end() || depth == kMaxFolderDepth ||
          *it->second->FindString("space") != *folder->FindString("space"))
        return false;
      parent = it->second->FindString("parent");
    }
  }

  std::map<std::string, const base::DictValue*> tabs_by_id;
  for (const auto& value : *tabs) {
    const auto* item = value.GetIfDict();
    const auto* id = item ? Uuid(*item, "id") : nullptr;
    const auto* space = item ? item->FindString("space") : nullptr;
    // An Essential belongs to no Space. Tabs and folders share one order, so
    // they cannot share an ID.
    if (!id || !space || (!space->empty() && !space_ids.contains(*space)) ||
        !item->FindString("pin") || !item->FindString("title") ||
        !OptionalStrings(*item, {"container", "icon", "custom_title", "folder",
                                 "live_item"}) ||
        by_id.contains(*id) || !tabs_by_id.emplace(*id, item).second)
      return false;
    if (const auto* folder = item->FindString("folder")) {
      auto it = by_id.find(*folder);
      if (it == by_id.end() || *it->second->FindString("space") != *space)
        return false;
    }
  }
  std::set<std::string> split_ids, panes;
  for (const auto& value : *splits) {
    const auto* item = value.GetIfDict();
    const auto* id = item ? item->FindString("id") : nullptr;
    const auto* layout = item ? item->FindString("layout") : nullptr;
    const auto* members = item ? item->FindList("tabs") : nullptr;
    const auto token = id ? base::Token::FromString(*id) : std::nullopt;
    if (!token || token->is_zero() || token->ToString() != *id ||
        !split_ids.insert(*id).second || !layout ||
        (*layout != "vsep" && *layout != "hsep" && *layout != "grid") ||
        !members || members->size() < 2 || members->size() > kMaxSplitPanes)
      return false;
    const base::DictValue* first = nullptr;
    for (const auto& member : *members) {
      const auto it = member.is_string() ? tabs_by_id.find(member.GetString())
                                         : tabs_by_id.end();
      if (it == tabs_by_id.end() || !panes.insert(it->first).second)
        return false;
      const auto* tab = it->second;
      if (!first)
        first = tab;
      // An Essential is in no split. The other panes share one place.
      if (tab->FindString("space")->empty() ||
          *tab->FindString("space") != *first->FindString("space") ||
          tab->contains("folder") != first->contains("folder") ||
          (tab->contains("folder") &&
           *tab->FindString("folder") != *first->FindString("folder")))
        return false;
    }
  }
  for (const auto& value : *order) {
    if (!value.is_string())
      return false;
  }
  return true;
}

// Both documents are valid. True if `next` has every pin, split and pane of
// `last`, except those in `released`.
bool Keeps(const base::DictValue& last,
           const base::DictValue& next,
           const std::set<std::string>& released) {
  std::set<std::string> tabs;
  for (const auto& row : *next.FindList("tabs"))
    tabs.insert(*row.GetDict().FindString("id"));
  std::map<std::string, std::string> splits;
  for (const auto& row : *next.FindList("splits")) {
    for (const auto& tab : *row.GetDict().FindList("tabs"))
      splits[tab.GetString()] = *row.GetDict().FindString("id");
  }
  for (const auto& row : *last.FindList("tabs")) {
    const auto& id = *row.GetDict().FindString("id");
    if (!released.contains(id) && !tabs.contains(id))
      return false;
  }
  for (const auto& row : *last.FindList("splits")) {
    const auto& id = *row.GetDict().FindString("id");
    if (released.contains(id))
      continue;
    for (const auto& tab : *row.GetDict().FindList("tabs")) {
      const auto it = splits.find(tab.GetString());
      if (!released.contains(tab.GetString()) &&
          (it == splits.end() || it->second != id))
        return false;
    }
  }
  return true;
}

enum class Copy { kAbsent, kUnreadable, kNewer, kDamaged, kGood };

Copy ReadCopy(const base::FilePath& path,
              std::string& text,
              std::optional<base::DictValue>& result) {
  base::File file(path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  if (!file.IsValid()) {
    return file.error_details() == base::File::FILE_ERROR_NOT_FOUND
               ? Copy::kAbsent
               : Copy::kUnreadable;
  }
  if (!base::ReadFileToString(path, &text))
    return Copy::kUnreadable;
  auto document = base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  if (!document)
    return Copy::kDamaged;
  // This version cannot judge the rest of a newer file.
  if (document->FindInt("version").value_or(0) > kVersion)
    return Copy::kNewer;
  Upgrade(*document);
  if (!Valid(*document))
    return Copy::kDamaged;
  result = std::move(document);
  return Copy::kGood;
}

bool KeepDamaged(const base::FilePath& path) {
  const auto kept = path.AddExtensionASCII(
      "damaged-" + base::NumberToString(
                       base::Time::Now().InMillisecondsSinceUnixEpoch()));
  LOG(ERROR) << "The sidebar file is damaged. Kept as " << kept.BaseName();
  return base::Move(path, kept);
}

// A crash can follow each rename. The kept files prove that this profile had a
// store, so the next start does not take the old session for its first one.
bool HasDamaged(const base::FilePath& path) {
  const auto pattern =
      path.BaseName().value() + FILE_PATH_LITERAL("*.damaged-*");
  return !base::FileEnumerator(path.DirName(), /*recursive=*/false,
                               base::FileEnumerator::FILES, pattern)
              .Next()
              .empty();
}

base::FilePath LastGood(const base::FilePath& path) {
  return path.AddExtensionASCII("bak");
}

}  // namespace

// Lives on the background sequence.
class SidebarFile::Disk {
 public:
  explicit Disk(base::FilePath path) : path_(std::move(path)) {}

  ReadResult Read() {
    if (TakeFault(Fault::kSlowRead))
      base::PlatformThread::Sleep(base::Seconds(3));
    std::string text, backup;
    std::optional<base::DictValue> document;
    const Copy first = ReadCopy(path_, text, document);
    if (first == Copy::kGood) {
      good_ = std::move(text);
      return {Found::kDocument, std::move(document)};
    }
    // Look at both files before one of them moves.
    const Copy second = ReadCopy(LastGood(path_), backup, document);
    for (Copy copy : {first, second}) {
      if (copy == Copy::kNewer)
        return {Found::kNewerVersion};
      if (copy == Copy::kUnreadable)
        return {Found::kUnreadable};
    }
    if ((first == Copy::kDamaged && !KeepDamaged(path_)) ||
        (second == Copy::kDamaged && !KeepDamaged(LastGood(path_))))
      return {Found::kUnreadable};
    if (second == Copy::kGood) {
      LOG(ERROR) << "Restored the last good sidebar";
      return {Found::kDocument, std::move(document), /*restored=*/true};
    }
    return {HasDamaged(path_) ? Found::kLost : Found::kNothing};
  }

  // Each step leaves a complete file under each name that had one.
  Error Write(std::string json) {
    // Flush() can repeat a write whose reply is not here yet. The last good
    // copy must stay the one before it.
    if (good_ == json)
      return Error::kNone;
    if (good_ && (TakeFault(Fault::kBackup) ||
                  !base::ImportantFileWriter::WriteFileAtomically(
                      LastGood(path_), *good_)))
      return Reason(Error::kBackup);
    if (TakeFault(Fault::kCrashAfterBackup))
      base::Process::TerminateCurrentProcessImmediately(1);
    if (TakeFault(Fault::kWrite) ||
        !base::ImportantFileWriter::WriteFileAtomically(path_, json))
      return Reason(Error::kWrite);
    good_ = std::move(json);
    return Error::kNone;
  }

 private:
  Error Reason(Error step) const {
    const auto directory = path_.DirName();
    const auto free = base::SysInfo::AmountOfFreeDiskSpace(directory);
    const Error error = free && *free < 1024 * 1024 ? Error::kDiskFull
                        : !base::PathIsWritable(directory) ? Error::kNoAccess
                                                           : step;
    LOG(ERROR) << "Cannot save the sidebar: " << static_cast<int>(error);
    return error;
  }

  const base::FilePath path_;
  // What the primary file holds, if this run read it as good or wrote it. Only
  // then can it replace the last good copy.
  std::optional<std::string> good_;
};

SidebarFile::SidebarFile(base::FilePath path)
    : runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})),
      disk_(new Disk(std::move(path)), base::OnTaskRunnerDeleter(runner_)) {
  runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&Disk::Read, base::Unretained(disk_.get())),
      base::BindOnce(&SidebarFile::OnRead, weak_.GetWeakPtr()));
}

SidebarFile::~SidebarFile() {
  // The last chance on quit, whichever window was the last one. The runner
  // blocks shutdown and deletes `disk_` after this write.
  Flush();
}

// static
void SidebarFile::Attach(base::SupportsUserData* profile,
                         const base::FilePath& directory) {
  profile->SetUserData(kKey, base::WrapUnique(new SidebarFile(
                                 directory.AppendASCII("Open Sidebar"))));
}

// static
SidebarFile* SidebarFile::Get(base::SupportsUserData* profile) {
  return static_cast<SidebarFile*>(profile->GetUserData(kKey));
}

// static
bool SidebarFile::TakeFault(Fault fault) {
  return fault_step == fault && fault_count.fetch_sub(1) > 0;
}

// static
void SidebarFile::SetFaultForAutomation(Fault fault, int count) {
  fault_count = 0;
  fault_step = fault;
  fault_count = count;
}

void SidebarFile::WhenLoaded(base::OnceClosure callback) {
  if (loaded_)
    std::move(callback).Run();
  else
    when_loaded_.push_back(std::move(callback));
}

void SidebarFile::OnRead(ReadResult result) {
  loaded_ = true;
  found_ = result.found;
  document_ = std::move(result.document);
  durable_ = document_.has_value();
  const auto* id = document_ ? Uuid(*document_, "id") : nullptr;
  id_ = id ? *id : base::Uuid::GenerateRandomV4().AsLowercaseString();
  if (result.restored) {
    ++dirty_;
    Submit();
  }
  for (auto& callback : std::exchange(when_loaded_, {}))
    std::move(callback).Run();
}

bool SidebarFile::Write(base::DictValue document,
                        const std::set<std::string>& released) {
  if (!loaded_ || found_ == Found::kNewerVersion ||
      found_ == Found::kUnreadable)
    return false;
  document.Set("version", kVersion);
  document.Set("id", id_);
  // An unchanged document is on disk, on its way, or has a retry waiting.
  const bool unchanged = document_ && *document_ == document;
  if (!unchanged &&
      (!Valid(document) ||
       (document_ && !Keeps(*document_, document, released)))) {
    LOG(ERROR) << "Refused to replace the sidebar with an incomplete one";
    SetRejected(true);
    return false;
  }
  SetRejected(false);
  if (!unchanged) {
    document_ = std::move(document);
    ++dirty_;
    Submit();
  }
  return true;
}

void SidebarFile::SetRejected(bool rejected) {
  if (std::exchange(rejected_, rejected) != rejected && observer_)
    observer_.Run();
}

void SidebarFile::Flush() {
  // Also when a write is on its way. It can fail after the last reply.
  if (committed_ < dirty_)
    Submit();
}

void SidebarFile::Submit() {
  retry_.Stop();
  // Post at once, even behind another write. No reply arrives on shutdown.
  runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&Disk::Write, base::Unretained(disk_.get()),
                     base::WriteJson(*document_).value()),
      base::BindOnce(&SidebarFile::OnWritten, weak_.GetWeakPtr(), dirty_));
}

void SidebarFile::OnWritten(uint64_t generation, Error error) {
  bool changed = false;
  if (error == Error::kNone) {
    committed_ = std::max(committed_, generation);
    changed = !std::exchange(durable_, true);
  }
  // A newer document is already on its way. Its result is the one that counts.
  if (generation == dirty_) {
    if (error == Error::kNone) {
      retry_delay_ = base::TimeDelta();
    } else {
      retry_delay_ = std::clamp(retry_delay_ * 2, kFirstRetry, kLastRetry);
      retry_.Start(FROM_HERE, retry_delay_,
                   base::BindOnce(&SidebarFile::Submit,
                                  base::Unretained(this)));
    }
    changed |= std::exchange(error_, error) != error;
  }
  if (changed && observer_)
    observer_.Run();
}

}  // namespace open_desktop
