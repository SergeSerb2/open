#ifndef OPEN_SHORTCUTS_H_
#define OPEN_SHORTCUTS_H_

#include <span>
#include <string>
#include <string_view>
#include <vector>

class Profile;

namespace open_desktop {

inline constexpr char kShortcutConflictPref[] = "open.shortcut_conflicts";

struct ShortcutInfo {
  std::string_view action;
  std::vector<std::string> chords;
  std::string conflict;
  bool locked = false;
};

enum class ShortcutPrefError { kOk, kInvalidArgs, kLocked };

std::vector<ShortcutInfo> ListShortcuts(Profile* profile);

ShortcutPrefError SetShortcutConflict(Profile* profile,
                                      std::string_view action,
                                      std::string_view policy);

// Each chord dispatches either a native command or an Open action.
// Unbound commands have code zero and remain available to command.run.
struct Binding {
  std::string_view action;
  int code;
  int modifiers;
  const char* title;
  std::string_view policy;
  bool locked;
  int command;
  std::string Chord(bool display = false) const;
};

std::span<const Binding> RegisteredShortcuts();
const Binding* FindShortcut(std::string_view action);

}  // namespace open_desktop

#endif  // OPEN_SHORTCUTS_H_
