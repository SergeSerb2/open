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
constexpr int kVersion = 2;
// Version 3 has a split in Essentials. A build that does not know such a split
// must leave the file alone, so only a document with one gets this number.
constexpr int kEssentialSplitVersion = 3;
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

// Session windows and the file use the same Space and folder schema.
using SpaceIds = std::set<std::string>;
using Rows = std::map<std::string, const base::DictValue*>;

bool ValidLayout(const base::DictValue& document,
                 SpaceIds& space_ids,
                 Rows& by_id) {
  const auto* spaces = document.FindList("spaces");
  const auto* folders = document.FindList("folders");
  const auto* order = document.FindList("order");
  const auto* active = document.FindString("active");
  if (!spaces || spaces->empty() || !folders || !active || !order ||
      !std::ranges::all_of(*order, &base::Value::is_string))
    return false;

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

  return true;
}

bool KnownVersion(const base::DictValue& document) {
  const auto version = document.FindInt("version");
  return version == kVersion || version == kEssentialSplitVersion;
}

// An Essential has no Space.
bool HasEssentialSplit(const base::DictValue& document) {
  const auto* tabs = document.FindList("tabs");
  const auto* splits = document.FindList("splits");
  if (!tabs || !splits) {
    return false;
  }
  std::set<std::string> essentials;
  for (const auto& value : *tabs) {
    const auto* tab = value.GetIfDict();
    const auto* id = tab ? tab->FindString("id") : nullptr;
    const auto* space = tab ? tab->FindString("space") : nullptr;
    if (id && space && space->empty()) {
      essentials.insert(*id);
    }
  }
  return std::ranges::any_of(*splits, [&](const base::Value& value) {
    const auto* split = value.GetIfDict();
    const auto* panes = split ? split->FindList("tabs") : nullptr;
    return panes && std::ranges::any_of(*panes, [&](const base::Value& pane) {
             return pane.is_string() && essentials.contains(pane.GetString());
           });
  });
}

bool Valid(const base::DictValue& document) {
  const auto* tabs = document.FindList("tabs");
  const auto* splits = document.FindList("splits");
  SpaceIds space_ids;
  Rows by_id, tabs_by_id;
  if (!KnownVersion(document) || !tabs || !splits ||
      !Uuid(document, "id") || !ValidLayout(document, space_ids, by_id))
    return false;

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
      // All panes share one Space (or all are Essential) and one folder.
      if (*tab->FindString("space") != *first->FindString("space") ||
          tab->contains("folder") != first->contains("folder") ||
          (tab->contains("folder") &&
           *tab->FindString("folder") != *first->FindString("folder")))
        return false;
    }
  }
  return true;
}

enum class Copy { kAbsent, kUnreadable, kUnknown, kDamaged, kGood };

Copy ReadCopy(const base::FilePath& path,
              std::string& text,
              std::optional<base::DictValue>& result,
              bool validate_schema = true) {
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
  if (document->contains("version") && !KnownVersion(*document))
    return Copy::kUnknown;
  if (!validate_schema)
    return Copy::kGood;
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

// A crash after the renames must not hide the loss notice on the next start.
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

// static
bool SidebarFile::ValidWindow(const base::DictValue& state) {
  const auto synced = state.FindBool("synced");
  const auto* last = state.FindDict("last");
  if (!synced || !last || !state.FindString("active"))
    return false;
  for (const auto [id, tab] : *last) {
    if (!tab.is_string())
      return false;
  }
  if (*synced && !state.contains("spaces") && !state.contains("folders") &&
      !state.contains("order"))
    return true;
  SpaceIds spaces;
  Rows folders;
  return ValidLayout(state, spaces, folders);
}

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
    // Look at both files before one of them moves; when primary is good we
    // only need to know whether the backup is unreadable or an unknown version.
    std::optional<base::DictValue> previous;
    const Copy second = ReadCopy(LastGood(path_), backup, previous,
                                 /*validate_schema=*/first != Copy::kGood);
    for (Copy copy : {first, second}) {
      if (copy == Copy::kUnknown)
        return {Found::kUnknownVersion};
      if (copy == Copy::kUnreadable)
        return {Found::kUnreadable};
    }
    if (first == Copy::kGood) {
      good_ = std::move(text);
      return {Found::kDocument, std::move(document)};
    }
    if ((first == Copy::kDamaged && !KeepDamaged(path_)) ||
        (second == Copy::kDamaged && !KeepDamaged(LastGood(path_))))
      return {Found::kUnreadable};
    if (second == Copy::kGood) {
      LOG(ERROR) << "Restored the last good sidebar";
      return {Found::kDocument, std::move(previous), /*restored=*/true};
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
  id_ = document_ ? *document_->FindString("id")
                  : base::Uuid::GenerateRandomV4().AsLowercaseString();
  if (result.restored) {
    ++dirty_;
    Submit();
  }
  for (auto& callback : std::exchange(when_loaded_, {}))
    std::move(callback).Run();
}

bool SidebarFile::Write(base::DictValue document) {
  if (!loaded_ || found_ == Found::kUnknownVersion ||
      found_ == Found::kUnreadable)
    return false;
  document.Set("version",
               HasEssentialSplit(document) ? kEssentialSplitVersion : kVersion);
  document.Set("id", id_);
  // An unchanged document is on disk, on its way, or has a retry waiting.
  const bool unchanged = document_ && *document_ == document;
  if (!unchanged && !Valid(document)) {
    LOG(ERROR) << "Invalid sidebar document";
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
