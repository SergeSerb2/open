#ifndef OPEN_MOZ_LZ4_H_
#define OPEN_MOZ_LZ4_H_

#include <cstdint>
#include <optional>
#include <string>

#include "base/containers/span.h"

namespace open_desktop {

inline constexpr size_t kMaxMozLz4Output = 128 * 1024 * 1024;

// Decodes a .jsonlz4 file: "mozLz40\0", the decoded size as 32 bits little
// endian, then one LZ4 block (lz4_Block_format.md). Returns nullopt unless the
// whole block is well formed and has exactly the size it claims.
std::optional<std::string> DecodeMozLz4(base::span<const uint8_t> file);

}  // namespace open_desktop

#endif  // OPEN_MOZ_LZ4_H_
