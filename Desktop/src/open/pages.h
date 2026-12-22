#ifndef OPEN_PAGES_H_
#define OPEN_PAGES_H_

#include <string_view>

class BrowserWindowInterface;

namespace content {
class WebContents;
}

// The tabs of chrome://open-pages. Only declarations: //chrome/browser defines
// them, and code below it calls them.
namespace open_desktop {

// The menu commands. They select the page if this window has it already.
void ShowBasics(BrowserWindowInterface* window);
// The releases page on the web, if this build has no notes.
void ShowNews(BrowserWindowInterface* window);

// Before the setup of a new profile: its blank tab becomes "Open basics".
void PrepareBasics(BrowserWindowInterface* window);
// After the setup: puts the page in a folder of its own.
void FileBasics(BrowserWindowInterface* window);

// Opens "What's new" once after an update that brought a feature. It never
// takes the place of a page that the person uses.
void ShowNewsAfterUpdate(BrowserWindowInterface* window);

// Does what the clicked picture on "Open basics" shows. `page` has the
// picture.
void AttemptMove(BrowserWindowInterface* window,
                 std::string_view move,
                 content::WebContents* page);

}  // namespace open_desktop

#endif  // OPEN_PAGES_H_
