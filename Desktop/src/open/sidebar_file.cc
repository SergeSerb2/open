#include "open/sidebar_file.h"

#include <initializer_list>
#include <map>
#include <set>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/uuid.h"

namespace open_desktop {
namespace {

constexpr char kKey[] = "open.sidebar_file";
constexpr int kVersion = 1;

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

// Readers use every field without a check, so a file is good only as a whole.
bool Valid(const base::DictValue& document) {
  const auto* spaces = document.FindList("spaces");
  const auto* folders = document.FindList("folders");
  const auto* tabs = document.FindList("tabs");
  const auto* order = document.FindList("order");
  const auto* active = document.FindString("active");
  if (document.FindInt("version") != kVersion || !spaces || spaces->empty() ||
      !folders || !tabs || !order || !active)
    return false;

  std::set<std::string> space_ids;
  for (const auto& value : *spaces) {
    const auto* item = value.GetIfDict();
    const auto* id = item ? item->FindString("id") : nullptr;
    if (!id || id->empty() || !item->FindString("name") ||
        !OptionalStrings(*item, {"icon", "theme", "container"}) ||
        !space_ids.insert(*id).second)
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

  std::set<std::string> tab_ids;
  for (const auto& value : *tabs) {
    const auto* item = value.GetIfDict();
    const auto* id = item ? Uuid(*item, "id") : nullptr;
    const auto* space = item ? item->FindString("space") : nullptr;
    // An Essential belongs to no Space.
    if (!id || !space || (!space->empty() && !space_ids.contains(*space)) ||
        !item->FindString("pin") || !item->FindString("title") ||
        !OptionalStrings(*item, {"container", "icon", "custom_title", "folder",
                                 "live_item", "split", "layout"}) ||
        !tab_ids.insert(*id).second)
      return false;
    if (const auto* folder = item->FindString("folder")) {
      auto it = by_id.find(*folder);
      if (it == by_id.end() || *it->second->FindString("space") != *space)
        return false;
    }
  }
  for (const auto& value : *order) {
    if (!value.is_string())
      return false;
  }
  return true;
}

std::optional<base::DictValue> ReadCopy(const base::FilePath& path) {
  std::string text;
  if (!base::ReadFileToString(path, &text))
    return std::nullopt;
  auto document = base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  return document && Valid(*document) ? std::move(document) : std::nullopt;
}

// Returns false if the damaged file is still in the way of the next write.
bool KeepDamaged(const base::FilePath& path) {
  const auto kept = path.AddExtensionASCII(
      "damaged-" + base::NumberToString(
                       base::Time::Now().InMillisecondsSinceUnixEpoch()));
  LOG(ERROR) << "The sidebar file is damaged. Kept as " << kept.BaseName();
  return base::Move(path, kept);
}

base::FilePath LastGood(const base::FilePath& path) {
  return path.AddExtensionASCII("bak");
}

void WriteCopies(const base::FilePath& path,
                 const std::string& json,
                 bool rotate) {
  if (rotate) {
    // Build the copy beside the last good one. A crash here must leave a
    // complete file under each name.
    const auto staged = path.AddExtensionASCII("bak-new");
    base::File::Error error = base::File::FILE_OK;
    if (!base::CopyFile(path, staged) ||
        !base::ReplaceFile(staged, LastGood(path), &error))
      LOG(ERROR) << "Cannot keep the last good sidebar: " << error;
  }
  if (!base::ImportantFileWriter::WriteFileAtomically(path, json))
    LOG(ERROR) << "Cannot write the sidebar";
}

}  // namespace

SidebarFile::SidebarFile(base::FilePath path)
    : path_(std::move(path)),
      runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {
  const auto last_good = LastGood(path_);
  const bool primary = base::PathExists(path_);
  const bool backup = base::PathExists(last_good);
  found_ = primary || backup;
  if (primary) {
    document_ = ReadCopy(path_);
    good_ = document_.has_value();
    if (!good_)
      writable_ = KeepDamaged(path_);
  }
  if (document_ || !backup)
    return;
  document_ = ReadCopy(last_good);
  if (document_) {
    LOG(ERROR) << "Restored the last good sidebar";
    if (writable_) {
      auto json = base::WriteJson(*document_).value();
      runner_->PostTask(FROM_HERE, base::BindOnce(&WriteCopies, path_,
                                                  std::move(json), false));
      good_ = true;
    }
  } else {
    KeepDamaged(last_good);
  }
}

SidebarFile::~SidebarFile() = default;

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

bool SidebarFile::Write(base::DictValue document) {
  document.Set("version", kVersion);
  if (document_ && *document_ == document)
    return true;
  if (!Valid(document)) {
    // Never replace a good file with one that the next start would reject.
    LOG(ERROR) << "Refused to save an inconsistent sidebar";
    return false;
  }
  auto json = base::WriteJson(document).value();
  document_ = std::move(document);
  if (!writable_) {
    LOG(ERROR) << "Cannot save the sidebar over a damaged file";
    return true;
  }
  runner_->PostTask(FROM_HERE,
                    base::BindOnce(&WriteCopies, path_, std::move(json),
                                   std::exchange(good_, true)));
  return true;
}

}  // namespace open_desktop
