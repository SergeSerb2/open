// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/library/nsZenLibraryFiles.cpp (commit a9b6d24f)
//   src/zen/library/sections/ZenLibraryMediaSection.mjs (commit a9b6d24f)

#include "open/library_media.h"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/path_service.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/common/chrome_paths.h"
#include "skia/ext/image_operations.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/codec/png_codec.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif

namespace open_desktop {
namespace {

constexpr uint32_t kMaxDepth = 2;
constexpr uint32_t kMaxFolders = 60;
constexpr size_t kMaxItems = 300;
constexpr size_t kMaxPreviewBytes = 10 * 1024 * 1024;

constexpr std::array<std::string_view, 11> kImageExts = {
    "png", "jpg", "jpeg", "gif", "webp", "avif",
    "svg", "bmp", "ico",  "heic", "tiff"};
constexpr std::array<std::string_view, 8> kThumbImageExts = {
    "png", "jpg", "jpeg", "gif", "webp", "avif", "svg", "bmp"};
constexpr std::array<std::string_view, 6> kVideoExts = {
    "mp4", "webm", "mov", "mkv", "avi", "m4v"};

bool IsCloudPlaceholder(const base::FilePath& path) {
#if BUILDFLAG(IS_WIN)
  DWORD attributes = ::GetFileAttributesW(path.value().c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    return false;
  }
  return (attributes &
          (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN |
           FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) != 0;
#else
  return false;
#endif
}

std::string ExtensionOf(const base::FilePath& path) {
  auto ext = path.Extension();
  if (ext.size() <= 1) {
    return {};
  }
  return base::ToLowerASCII(base::FilePath(ext.substr(1)).AsUTF8Unsafe());
}

std::string MediaKindOf(std::string_view ext) {
  if (std::ranges::contains(kVideoExts, ext)) {
    return "video";
  }
  if (std::ranges::contains(kThumbImageExts, ext)) {
    return "image";
  }
  if (std::ranges::contains(kImageExts, ext)) {
    return "file";
  }
  return {};
}

std::string MimeForExtension(std::string_view ext) {
  if (ext == "png") return "image/png";
  if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
  if (ext == "gif") return "image/gif";
  if (ext == "webp") return "image/webp";
  if (ext == "avif") return "image/avif";
  if (ext == "svg") return "image/svg+xml";
  if (ext == "bmp") return "image/bmp";
  if (ext == "ico") return "image/x-icon";
  if (ext == "mp4" || ext == "m4v") return "video/mp4";
  if (ext == "webm") return "video/webm";
  if (ext == "mov") return "video/quicktime";
  return {};
}

void WalkFolder(const base::FilePath& folder,
                const std::string& root,
                uint32_t depth,
                uint32_t& folders_left,
                std::vector<MediaFileItem>& out) {
  if (depth > kMaxDepth || folders_left == 0) {
    return;
  }
  --folders_left;

  int file_types =
      base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES;
#if !BUILDFLAG(IS_WIN)
  file_types |= base::FileEnumerator::SHOW_SYM_LINKS;
#endif
  base::FileEnumerator enumerator(folder, /*recursive=*/false, file_types);
  std::vector<base::FilePath> subdirs;
  for (base::FilePath entry = enumerator.Next(); !entry.empty();
       entry = enumerator.Next()) {
    const std::string leaf = entry.BaseName().AsUTF8Unsafe();
    if (leaf.empty() || leaf.front() == '.') {
      continue;
    }
    const base::FileEnumerator::FileInfo info = enumerator.GetInfo();
    if (base::IsLink(entry)) {
      continue;
    }
    if (info.IsDirectory()) {
      // Skip macOS bundle-like directories (names containing a dot).
      if (leaf.find('.') == std::string::npos) {
        subdirs.push_back(entry);
      }
      continue;
    }
    const std::string ext = ExtensionOf(entry);
    const std::string kind = MediaKindOf(ext);
    if (kind.empty()) {
      continue;
    }
    MediaFileItem item;
    item.path = entry.AsUTF8Unsafe();
    item.root = root;
    item.name = leaf;
    item.extension = ext;
    item.kind = kind;
    item.last_modified_ms =
        info.GetLastModifiedTime().InMillisecondsSinceUnixEpoch();
    item.size = info.GetSize();
    item.cloud_placeholder = IsCloudPlaceholder(entry);
    out.push_back(std::move(item));
  }
  for (const auto& subdir : subdirs) {
    WalkFolder(subdir, root, depth + 1, folders_left, out);
  }
}

MediaScanResult RunScan(std::vector<base::FilePath> roots) {
  MediaScanResult result;
  uint32_t folders_left = kMaxFolders;
  for (const auto& root : roots) {
    if (!base::DirectoryExists(root)) {
      continue;
    }
    const std::string root_str = root.AsUTF8Unsafe();
    result.roots.push_back(root_str);
    WalkFolder(root, root_str, 0, folders_left, result.items);
  }
  std::sort(result.items.begin(), result.items.end(),
            [](const MediaFileItem& a, const MediaFileItem& b) {
              if (a.last_modified_ms != b.last_modified_ms) {
                return a.last_modified_ms > b.last_modified_ms;
              }
              return a.name < b.name;
            });
  if (result.items.size() > kMaxItems) {
    result.items.resize(kMaxItems);
  }
  return result;
}

std::optional<std::string> ReadFileDataUrl(base::FilePath path,
                                           uint32_t max_dim) {
  const std::string ext = ExtensionOf(path);
  const std::string mime = MimeForExtension(ext);
  if (mime.empty()) {
    return std::nullopt;
  }
  constexpr size_t kMaxRawThumbBytes = 512 * 1024;
  std::string bytes;
  if (!base::ReadFileToStringWithMaxSize(path, &bytes, kMaxPreviewBytes)) {
    return std::nullopt;
  }
  if (max_dim > 0) {
    auto raw_span = base::as_byte_span(bytes);
    SkBitmap bitmap;
    if (ext == "png") {
      bitmap = gfx::PNGCodec::Decode(raw_span);
    } else if (ext == "jpg" || ext == "jpeg") {
      bitmap = gfx::JPEGCodec::Decode(raw_span);
    }
    if (!bitmap.isNull() && bitmap.width() > 0 && bitmap.height() > 0) {
      const int max_side = std::max(bitmap.width(), bitmap.height());
      const int target_max = static_cast<int>(max_dim);
      if (max_side > target_max || bytes.size() > kMaxRawThumbBytes) {
        int dst_w = bitmap.width();
        int dst_h = bitmap.height();
        if (max_side > target_max) {
          const double scale =
              static_cast<double>(target_max) / static_cast<double>(max_side);
          dst_w = std::max(1, static_cast<int>(bitmap.width() * scale));
          dst_h = std::max(1, static_cast<int>(bitmap.height() * scale));
        }
        SkBitmap resized = skia::ImageOperations::Resize(
            bitmap, skia::ImageOperations::RESIZE_GOOD, dst_w, dst_h);
        if (ext == "png") {
          if (auto encoded = gfx::PNGCodec::EncodeBGRASkBitmap(
                  resized, /*discard_transparency=*/false)) {
            return "data:image/png;base64," + base::Base64Encode(*encoded);
          }
        } else {
          if (auto encoded = gfx::JPEGCodec::Encode(resized, 82)) {
            return "data:image/jpeg;base64," + base::Base64Encode(*encoded);
          }
        }
      }
    } else if (bytes.size() > kMaxRawThumbBytes) {
      // Do not send multi-megabyte unresized thumbnails for formats without
      // an off-thread decoder here; full preview is loaded on demand.
      return std::nullopt;
    }
  }
  return "data:" + mime + ";base64," + base::Base64Encode(bytes);
}

}  // namespace

std::vector<base::FilePath> ResolveMediaFolders(const std::string& pref_value) {
  base::FilePath home;
  base::PathService::Get(base::DIR_HOME, &home);

  std::vector<base::FilePath> roots;
  std::set<base::FilePath> seen;
  for (const auto& raw :
       base::SplitStringPiece(pref_value, ",", base::TRIM_WHITESPACE,
                              base::SPLIT_WANT_NONEMPTY)) {
    base::FilePath candidate = base::FilePath::FromUTF8Unsafe(raw);
    if (!candidate.IsAbsolute()) {
      const std::string key = base::ToLowerASCII(raw);
      base::FilePath resolved;
      if (key == "downloads") {
        if (!base::PathService::Get(chrome::DIR_DEFAULT_DOWNLOADS, &resolved) ||
            resolved.empty()) {
          resolved = home.AppendASCII("Downloads");
        }
      } else if (key == "documents") {
        if (!base::PathService::Get(chrome::DIR_USER_DOCUMENTS, &resolved) ||
            resolved.empty()) {
          resolved = home.AppendASCII("Documents");
        }
      } else if (key == "desktop") {
        if (!base::PathService::Get(base::DIR_USER_DESKTOP, &resolved) ||
            resolved.empty()) {
          resolved = home.AppendASCII("Desktop");
        }
      } else if (key == "pictures") {
        resolved = home.AppendASCII("Pictures");
      } else if (key == "music") {
        resolved = home.AppendASCII("Music");
      } else if (key == "videos") {
#if BUILDFLAG(IS_MAC)
        resolved = home.AppendASCII("Movies");
#else
        resolved = home.AppendASCII("Videos");
#endif
      } else {
        continue;
      }
      candidate = std::move(resolved);
    }
    if (!candidate.empty() && seen.insert(candidate).second) {
      roots.push_back(std::move(candidate));
    }
  }
  return roots;
}

void ScanMediaFolders(const std::string& pref_value,
                      base::OnceCallback<void(MediaScanResult)> callback) {
  auto roots = ResolveMediaFolders(pref_value);
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&RunScan, std::move(roots)), std::move(callback));
}

void ReadMediaDataUrl(
    const base::FilePath& path,
    uint32_t max_dim,
    base::OnceCallback<void(std::optional<std::string>)> callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ReadFileDataUrl, path, max_dim), std::move(callback));
}

}  // namespace open_desktop
