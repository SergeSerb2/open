#ifndef OPEN_SIDEBAR_FILE_H_
#define OPEN_SIDEBAR_FILE_H_

#include <optional>
#include <string>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/supports_user_data.h"
#include "base/values.h"

namespace base {
class SequencedTaskRunner;
}

namespace open_desktop {

inline constexpr size_t kMaxFolderDepth = 5;

// The disk copy of a profile's sidebar. It depends on //base only, because
// ProfileImpl reads it before any window can need it.
class SidebarFile : public base::SupportsUserData::Data {
 public:
  // Reads the file. The caller must allow blocking.
  static void Attach(base::SupportsUserData* profile,
                     const base::FilePath& directory);
  // Null for a private profile.
  static SidebarFile* Get(base::SupportsUserData* profile);

  ~SidebarFile() override;

  // False only for a profile that no store was ever written for.
  bool found() const { return found_; }
  const std::optional<base::DictValue>& document() const { return document_; }
  // Replaces the file on a sequence that blocks shutdown. Returns false and
  // keeps the old document if the new one is inconsistent.
  bool Write(base::DictValue document);

 private:
  explicit SidebarFile(base::FilePath path);

  const base::FilePath path_;
  const scoped_refptr<base::SequencedTaskRunner> runner_;
  std::optional<base::DictValue> document_;
  bool found_ = false;
  // The file on disk was read as good or was written in this run. Only then
  // can it replace the last good copy.
  bool good_ = false;
  bool writable_ = true;
};

}  // namespace open_desktop

#endif  // OPEN_SIDEBAR_FILE_H_
