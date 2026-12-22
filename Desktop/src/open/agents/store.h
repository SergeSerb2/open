#ifndef OPEN_AGENTS_STORE_H_
#define OPEN_AGENTS_STORE_H_

#include <optional>
#include <string>
#include <string_view>

class Profile;

namespace open_desktop::agents {

enum class Level { kOff, kRead, kInteract, kFull };
std::string_view LevelName(Level level);
std::optional<Level> ParseLevel(std::string_view name);
// The highest level that an agent can have. Read, until the approval of
// actions works in a real build: --enable-features=OpenAgentActions.
Level MostLevel();

struct Entry {
  Level level = Level::kOff;
  std::string key;  // SHA-256 in hex. Empty: ask the person again.
  std::string program;
  double last = 0;  // Milliseconds since the Unix epoch.
  std::string space;
};
std::optional<Entry> Load(Profile* profile, const std::string& name);
void Save(Profile* profile, const std::string& name, const Entry& entry);

std::string NewKey();
std::string HashKey(std::string_view key);

// A name that another program sent, safe to show to the person.
std::string CleanName(std::string_view name);

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_STORE_H_
