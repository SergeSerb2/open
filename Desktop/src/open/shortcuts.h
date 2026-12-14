#ifndef OPEN_SHORTCUTS_H_
#define OPEN_SHORTCUTS_H_

#include <string>
#include <string_view>
#include <vector>

class BrowserWindowInterface;
class Profile;

namespace ui {
class Accelerator;
}

namespace open_desktop {

inline constexpr char kShortcutConflictPref[] = "open.shortcuts.conflict";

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

bool HandleOpenShortcut(BrowserWindowInterface* window,
                        const ui::Accelerator& key);

}  // namespace open_desktop

#endif  // OPEN_SHORTCUTS_H_
