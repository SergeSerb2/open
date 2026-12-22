// Prints what ReadZenProfile() finds in a folder, as JSON.
#include <iostream>

#include "open/zen_profile.h"

namespace base {
std::string SHA1HashString(std::string_view s) {
  std::string m(s);
  m += char(0x80);
  while (m.size() % 64 != 56)
    m += char(0);
  for (int i = 7; i >= 0; --i)
    m += char(uint64_t{s.size()} * 8 >> (8 * i));
  uint32_t h[] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
  auto rol = [](uint32_t x, int n) { return x << n | x >> (32 - n); };
  for (size_t b = 0; b < m.size(); b += 64) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i)
      w[i] = uint32_t(uint8_t(m[b + 4 * i])) << 24 | uint8_t(m[b + 4 * i + 1]) << 16 |
             uint8_t(m[b + 4 * i + 2]) << 8 | uint8_t(m[b + 4 * i + 3]);
    for (int i = 16; i < 80; ++i)
      w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], c1 = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i) {
      uint32_t f = i < 20 ? (c1 & c) | (~c1 & d) : i < 40 ? c1 ^ c ^ d
                   : i < 60 ? (c1 & c) | (c1 & d) | (c & d) : c1 ^ c ^ d;
      uint32_t k[] = {0x5A827999, 0x6ED9EBA1, 0x8F1BBCDC, 0xCA62C1D6};
      uint32_t t = rol(a, 5) + f + e + k[i / 20] + w[i];
      e = d; d = c; c = rol(c1, 30); c1 = a; a = t;
    }
    h[0] += a; h[1] += c1; h[2] += c; h[3] += d; h[4] += e;
  }
  std::string out;
  for (uint32_t x : h)
    for (int i = 3; i >= 0; --i)
      out += char(x >> (8 * i));
  return out;
}
}  // namespace base

int main(int, char** argv) {
  using namespace open_desktop;
  auto profile = ReadZenProfile(base::FilePath(argv[1]));
  if (!profile) {
    std::cout << "null\n";
    return 0;
  }
  base::DictValue out;
  if (auto& s = profile->sidebar) {
    base::ListValue containers;
    for (auto& c : s->containers)
      containers.Append(base::DictValue().Set("id", c.id).Set("name", c.name)
                            .Set("color", c.color).Set("icon", c.icon));
    out.Set("active", s->active);
    out.Set("containers", std::move(containers));
    out.Set("essentials", s->essentials);
    out.Set("splits", s->splits);
    out.Set("spaces", std::move(s->spaces));
    out.Set("folders", std::move(s->folders));
    out.Set("pins", std::move(s->pins));
    out.Set("tabs", std::move(s->tabs));
    out.Set("order", std::move(s->order));
  }
  out.Set("older", profile->older_sidebar);
  if (profile->bookmark_bar) {
    out.Set("bar", std::move(*profile->bookmark_bar));
    out.Set("other", std::move(*profile->other_bookmarks));
    out.Set("bookmarks", profile->bookmark_count);
  }
  if (profile->history) {
    out.Set("history", int(profile->history->size()));
    base::ListValue first;
    for (auto& v : std::span(*profile->history).first(
             std::min<size_t>(3, profile->history->size())))
      first.Append(v.url.spec() + " | " + v.title);
    out.Set("newest", std::move(first));
  }
  out.Set("icons", int(profile->icons.size()));
  size_t icon_bytes = 0;
  for (auto& icon : profile->icons)
    icon_bytes += icon.png.size() + icon.icon.spec().size();
  out.Set("icon_bytes", int(icon_bytes));
  for (auto& [key, list] : {std::pair("skipped_tabs", &profile->skipped_tabs),
                            {"skipped_bookmarks", &profile->skipped_bookmarks},
                            {"skipped_history", &profile->skipped_history}}) {
    base::DictValue d;
    for (auto& s : *list)
      d.Set(s.what, s.count);
    out.Set(key, std::move(d));
  }
  std::cout << *base::WriteJson(std::move(out)) << "\n";
}
