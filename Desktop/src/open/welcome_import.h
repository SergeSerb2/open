#ifndef OPEN_WELCOME_IMPORT_H_
#define OPEN_WELCOME_IMPORT_H_

#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"

namespace open_desktop {
inline constexpr size_t kMaxBookmarkNodes = 2500;

// kZen has its own reader and importer, see zen_import.h. Only the index of a detected source crosses the renderer boundary.
struct ImportSource {
  enum Format { kChrome, kPlaces, kSafari, kSidebar, kZen };
  Format format;
  std::string label;
  std::string profile;
  base::FilePath file;
  base::Time modified;
};

std::vector<ImportSource> FindImportSources();
std::optional<base::DictValue> ReadImportSource(const ImportSource& source);
#if BUILDFLAG(IS_MAC)
std::optional<base::ListValue> ReadSafariBookmarks(const base::FilePath& path);
#endif
}  // namespace open_desktop
#endif
