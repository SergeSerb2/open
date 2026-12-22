#ifndef OPEN_SIDEBAR_FILE_H_
#define OPEN_SIDEBAR_FILE_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "base/values.h"

namespace open_desktop {

inline constexpr size_t kMaxFolderDepth = 5;
inline constexpr size_t kMaxSplitPanes = 4;

// The disk copy of a profile's sidebar. It depends on //base only, because
// ProfileImpl starts to read it before any window can need it. All file work is
// on one background sequence that blocks shutdown.
class SidebarFile : public base::SupportsUserData::Data {
 public:
  enum class Found {
    // No store was ever written for this profile.
    kNothing,
    kDocument,
    // Written by a newer version. It is never touched.
    kNewerVersion,
    // The file exists, but this run cannot read it. It is never touched.
    kUnreadable,
    // Both copies were damaged, now or in an earlier run. They are kept.
    kLost,
  };
  enum class Error {
    kNone,
    kDiskFull,
    kNoAccess,
    kBackup,
    kWrite,
    // Open's own mistake. The last good file stays.
    kInconsistent,
  };
  // Set by the automation socket only.
  enum class Fault {
    kNone,
    kBackup,
    kWrite,
    kCrashAfterBackup,
    kSlowRead,
    kSlowAdd,
  };

  // Starts to read the file.
  static void Attach(base::SupportsUserData* profile,
                     const base::FilePath& directory);
  // Null for a private profile.
  static SidebarFile* Get(base::SupportsUserData* profile);
  // The next `count` steps of this kind fail, in every profile.
  static void SetFaultForAutomation(Fault fault, int count);
  // Uses up one of those steps.
  static bool TakeFault(Fault fault);

  ~SidebarFile() override;

  bool loaded() const { return loaded_; }
  // Runs `callback` at once if the file was already read.
  void WhenLoaded(base::OnceClosure callback);
  // Call the rest only after that.
  Found found() const { return found_; }
  // The newest document. It can be ahead of the disk.
  const std::optional<base::DictValue>& document() const { return document_; }
  // Identifies this sidebar in every run, until its file is lost.
  const std::string& id() const { return id_; }

  // Replaces the document and writes it. A failed write is tried again until
  // it succeeds, at the latest when the profile goes away. Returns false and
  // keeps the old document if the file on disk must not be replaced, if the new
  // document is inconsistent, or if it lacks a stored pin, split or pane whose
  // ID is not in `released`. The last two are Open's own mistakes, so error()
  // reports them until a later document is good.
  bool Write(base::DictValue document,
             const std::set<std::string>& released = {});
  // Writes the newest document now if it is not known to be on disk.
  void Flush();
  // True once a good file is on disk.
  bool durable() const { return durable_; }
  uint64_t dirty_generation() const { return dirty_; }
  uint64_t committed_generation() const { return committed_; }
  // Why the newest document is not on disk.
  Error error() const { return rejected_ ? Error::kInconsistent : error_; }
  // Runs when durable() or error() changes.
  void set_observer(base::RepeatingClosure observer) {
    observer_ = std::move(observer);
  }

 private:
  class Disk;
  struct ReadResult {
    Found found = Found::kNothing;
    std::optional<base::DictValue> document;
    // The document is the last good copy. The primary file needs it back.
    bool restored = false;
  };

  explicit SidebarFile(base::FilePath path);
  void OnRead(ReadResult result);
  void SetRejected(bool rejected);
  void Submit();
  void OnWritten(uint64_t generation, Error error);

  const scoped_refptr<base::SequencedTaskRunner> runner_;
  const std::unique_ptr<Disk, base::OnTaskRunnerDeleter> disk_;
  std::vector<base::OnceClosure> when_loaded_;
  base::RepeatingClosure observer_;
  bool loaded_ = false;
  bool durable_ = false;
  Found found_ = Found::kNothing;
  std::string id_;
  std::optional<base::DictValue> document_;
  uint64_t dirty_ = 0;
  uint64_t committed_ = 0;
  // The result of the newest finished write.
  Error error_ = Error::kNone;
  // The windows show something that must not replace the document.
  bool rejected_ = false;
  base::OneShotTimer retry_;
  base::TimeDelta retry_delay_;
  base::WeakPtrFactory<SidebarFile> weak_{this};
};

}  // namespace open_desktop

#endif  // OPEN_SIDEBAR_FILE_H_
