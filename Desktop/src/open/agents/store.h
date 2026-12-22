#ifndef OPEN_AGENTS_STORE_H_
#define OPEN_AGENTS_STORE_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Profile;

namespace open_desktop::agents {

enum class Level { kOff, kRead, kInteract, kFull };
std::string_view LevelName(Level level);
std::optional<Level> ParseLevel(std::string_view name);
// The highest level that an agent can have. Read, until the approval of
// actions works in a real build: --enable-features=OpenAgentActions.
Level MostLevel();

// One agent, or one program that the person refused. The key says who it is.
// A name says nothing, because any program can send any name.
struct Entry {
  std::string id;
  std::string name;  // No two agents have the same.
  Level level = Level::kOff;
  std::string key;    // SHA-256 in hex. Empty for a refused program.
  bool ask = false;   // The person pressed Stop.
  std::string program;
  std::string parent;
  double last = 0;  // Milliseconds since the Unix epoch.
  std::string space;

  bool blocked() const { return key.empty(); }
};
std::vector<Entry> LoadAll(Profile* profile);
std::optional<Entry> Load(Profile* profile, const std::string& id);
void Save(Profile* profile, const Entry& entry);
void Erase(Profile* profile, const std::string& id);

// After two refusals within ten minutes, new programs get no question until the
// person turns the questions on again in Settings.
bool AsksNewPrograms(Profile* profile);
void SetAsksNewPrograms(Profile* profile, bool ask);

std::string NewId();
std::string NewKey();
std::string HashKey(std::string_view key);

// Text from another program or a page, safe to show to the person: no line
// breaks, invisible characters or changes of the text direction.
std::string CleanText(std::string_view text, size_t max);
// True if a person can take one name for the other.
bool LookAlike(const std::string& a, const std::string& b);

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_STORE_H_
