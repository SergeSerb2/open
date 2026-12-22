#include "open/moz_lz4.h"

#include <algorithm>
#include <array>

namespace open_desktop {
namespace {

constexpr auto kMagic =
    std::to_array<uint8_t>({'m', 'o', 'z', 'L', 'z', '4', '0', '\0'});
constexpr size_t kHeader = kMagic.size() + 4;
constexpr size_t kMinMatch = 4;
// One input byte can stand for at most 255 output bytes.
constexpr size_t kMaxRatio = 255;

}  // namespace

std::optional<std::string> DecodeMozLz4(base::span<const uint8_t> file) {
  if (file.size() <= kHeader ||
      !std::ranges::equal(file.first(kMagic.size()), kMagic))
    return std::nullopt;
  size_t size = 0;
  for (size_t i = 0; i < 4; ++i)
    size |= size_t{file[kMagic.size() + i]} << (8 * i);
  const auto in = file.subspan(kHeader);
  // Check the claim before the allocation.
  if (size > kMaxMozLz4Output || size / kMaxRatio > in.size())
    return std::nullopt;

  std::string out;
  out.reserve(size);
  size_t at = 0;
  // A length of 15 continues in the next bytes until one is not 255.
  auto length = [&](size_t start) -> std::optional<size_t> {
    size_t total = start;
    if (start < 15)
      return total;
    while (at < in.size()) {
      const uint8_t next = in[at++];
      total += next;
      if (total > size)
        return std::nullopt;
      if (next != 255)
        return total;
    }
    return std::nullopt;
  };
  while (at < in.size()) {
    const uint8_t token = in[at++];
    const auto literals = length(token >> 4);
    if (!literals || *literals > in.size() - at ||
        *literals > size - out.size())
      return std::nullopt;
    const auto run = in.subspan(at, *literals);
    out.append(run.begin(), run.end());
    at += *literals;
    // Only the last sequence has no match.
    if (at == in.size()) {
      if (out.size() != size)
        return std::nullopt;
      return out;
    }
    if (in.size() - at < 2)
      return std::nullopt;
    const size_t offset = in[at] | size_t{in[at + 1]} << 8;
    at += 2;
    const auto match = length(token & 15);
    if (!match || offset == 0 || offset > out.size() ||
        *match + kMinMatch > size - out.size())
      return std::nullopt;
    // The match can overlap the bytes that it writes.
    for (size_t i = 0; i < *match + kMinMatch; ++i)
      out.push_back(out[out.size() - offset]);
  }
  return std::nullopt;
}

}  // namespace open_desktop
