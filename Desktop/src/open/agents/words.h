#ifndef OPEN_AGENTS_WORDS_H_
#define OPEN_AGENTS_WORDS_H_

#include <string>
#include <string_view>
#include <vector>

namespace open_desktop::agents {

// What the names of a control say. A later one wins over an earlier one.
enum class Meaning {
  kUnclear,   // No name, only a sign, "OK", or a language without a list.
  kOrdinary,
  kConfirm,
  kSend,
  kDelete,
  kPay,
};

// `languages` are what the page declares and what the browser detects. The
// lists cover English, French, Spanish, German, Portuguese, Italian, Punjabi,
// Hindi, Chinese, Japanese and Korean. All lists apply to every page.
Meaning ReadNames(const std::vector<std::u16string>& names,
                  const std::vector<std::string>& languages);

// The words in an address. Few, because addresses hold words like "order" and
// "post" everywhere.
bool LinkActs(std::u16string_view path);

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_WORDS_H_
