#ifndef OPEN_TRANSLATE_BAR_ENTRY_H_
#define OPEN_TRANSLATE_BAR_ENTRY_H_

#include <string>

class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace open_desktop::translate {

// True when the model server URL and manifest signing key are configured.
bool IsBarAvailable();

// True when `contents` can open the translate bar (feature available and
// committed HTTP or HTTPS page).
bool CanShowBar(content::WebContents* contents);

// Display name of the user's preferred target language (for example "English").
std::u16string TargetLanguageDisplayName(Profile* profile);

// Opens the translate bar for `contents`. Pass `focus = true` for keyboard or
// menu commands and `focus = false` for pointer clicks.
void ShowBarForContents(content::WebContents* contents, bool focus);

// True while a translate bar overlay is open for `contents`.
bool IsBarOpenForContents(content::WebContents* contents);

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_BAR_ENTRY_H_
