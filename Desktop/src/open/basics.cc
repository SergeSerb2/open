#include "open/basics.h"

#include <algorithm>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "open/tab_data.h"
#include "url/gurl.h"

namespace open_desktop {

bool IsBasicsPeek(const GURL& from, const GURL& to) {
  return from == GURL(kBasicsUrl) && to == GURL(kBasicsPeekUrl);
}

std::string MoveShortcut(BrowserWindowInterface* window,
                         std::string_view move) {
  if (move == kMoveBar) {
    // The other setting opens a page for a new tab, and no command bar.
    return window->GetProfile()->GetPrefs()->GetBoolean(
               "open.urlbar.replace_newtab")
               ? "new-tab"
               : "focusURLBar";
  }
  if (move == kMoveSpace) {
    const auto& spaces = WindowSpaces::From(window);
    const auto& all = spaces.all();
    const size_t active =
        std::ranges::find(all, spaces.active(), &Space::id) - all.begin();
    // With one Space this is the key of the second one, which does not exist
    // yet.
    const size_t next = all.size() < 2 ? 1 : (active + 1) % all.size();
    return next < 10
               ? base::StrCat({"space-switch-", base::NumberToString(next + 1)})
               : "space-forward";
  }
  if (move == kMoveSplit)
    return "split-view-vertical";
  if (move == kMoveCompact)
    return "compact-mode-toggle";
  return {};
}

void RecordMove(Profile* profile, std::string_view move) {
  auto* prefs = profile->GetPrefs();
  if (!prefs->GetList(kBasicsDonePref).contains(move))
    ScopedListPrefUpdate(prefs, kBasicsDonePref)->Append(move);
}

}  // namespace open_desktop
