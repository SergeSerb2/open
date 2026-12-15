#ifndef OPEN_SHORTCUTS_H_
#define OPEN_SHORTCUTS_H_

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class Profile;

namespace open_desktop {

inline constexpr char kShortcutConflictPref[] = "open.shortcut_conflicts";
inline constexpr char kShortcutOverridesPref[] = "open.shortcut_overrides";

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
std::vector<Binding> EffectiveShortcuts(Profile* profile);
std::optional<Binding> FindEffectiveShortcut(Profile* profile,
                                             std::string_view action);
bool IsShortcutCustomized(Profile* profile, std::string_view action);
std::string SetShortcutBinding(Profile* profile,
                               std::string_view action,
                               int code,
                               int modifiers,
                               bool force = false);
bool ClearShortcutBinding(Profile* profile, std::string_view action);
std::string ResetShortcutBinding(Profile* profile,
                                 std::string_view action,
                                 bool force = false);
void ResetAllShortcuts(Profile* profile);
int ParseShortcutKey(std::string_view key);
int ParseShortcutModifiers(bool ctrl, bool alt, bool shift, bool meta);

}  // namespace open_desktop

#endif  // OPEN_SHORTCUTS_H_
