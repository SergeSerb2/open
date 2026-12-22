#ifndef OPEN_BASICS_H_
#define OPEN_BASICS_H_

#include <string>
#include <string_view>

class BrowserWindowInterface;
class GURL;
class Profile;

// "Open basics": the first page after the setup, with five things to try.
namespace open_desktop {

inline constexpr char kBasicsUrl[] = "chrome://open-pages/basics";
// The page that "Open basics" shows in a Peek.
inline constexpr char kBasicsPeekUrl[] = "chrome://open-pages/peek";

// The moves that the person has done.
inline constexpr char kBasicsDonePref[] = "open.basics.done";

// The names of the moves in the pref.
inline constexpr char kMoveBar[] = "bar";
inline constexpr char kMoveSpace[] = "space";
inline constexpr char kMovePeek[] = "peek";
inline constexpr char kMoveSplit[] = "split";
inline constexpr char kMoveCompact[] = "compact";

// The one Peek between two pages of the app. Both addresses must be exactly
// these.
bool IsBasicsPeek(const GURL& from, const GURL& to);

// The shortcut that does `move` in this window now, or empty for a Peek.
std::string MoveShortcut(BrowserWindowInterface* window, std::string_view move);

// Call it where the input of the person arrives. The functions below also run
// for a restore, a sync, an import and the setup.
void RecordMove(Profile* profile, std::string_view move);

}  // namespace open_desktop

#endif  // OPEN_BASICS_H_
