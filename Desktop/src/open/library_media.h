// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/library/nsZenLibraryFiles.h (commit a9b6d24f)
//   src/zen/library/nsZenLibraryFiles.cpp (commit a9b6d24f)
//   src/zen/library/sections/ZenLibraryMediaSection.mjs (commit a9b6d24f)

#ifndef OPEN_LIBRARY_MEDIA_H_
#define OPEN_LIBRARY_MEDIA_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"

namespace open_desktop {

struct MediaFileItem {
  std::string path;
  std::string root;
  std::string name;
  std::string extension;
  std::string kind;  // "image", "video", or "file"
  int64_t last_modified_ms = 0;
  int64_t size = 0;
  bool cloud_placeholder = false;
};

struct MediaScanResult {
  std::vector<std::string> roots;
  std::vector<MediaFileItem> items;
};

std::vector<base::FilePath> ResolveMediaFolders(const std::string& pref_value);

void ScanMediaFolders(const std::string& pref_value,
                      base::OnceCallback<void(MediaScanResult)> callback);

void ReadMediaDataUrl(
    const base::FilePath& path,
    uint32_t max_dim,
    base::OnceCallback<void(std::optional<std::string>)> callback);

}  // namespace open_desktop

#endif  // OPEN_LIBRARY_MEDIA_H_
