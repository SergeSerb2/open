#ifndef OPEN_START_PAGE_H_
#define OPEN_START_PAGE_H_

#include <memory>

#include "base/values.h"

class BrowserView;
class BrowserWindowInterface;
class GURL;
class Profile;
namespace content {
class BrowserContext;
class WebContents;
}  // namespace content
namespace views {
class View;
}  // namespace views

// What a window shows when nothing is open: cloth in the color of the Space,
// its seams, and one line. The window draws it itself, so that its first frame
// is right and it costs no renderer. An empty Space and the new tab page look
// the same.
namespace open_desktop {

// A handler for content::BrowserURLHandler. Chromium's new tab pages load
// nothing. A policy and an extension that the person installed come first.
bool RewriteNewTab(GURL* url, content::BrowserContext* context);
// False when a policy or an extension replaces the new tab page.
bool OwnsNewTab(Profile* profile);

// True if `contents` shows the start page in `window`. A locked Space, a
// picture of a tab in another window and Little Open do not.
bool ShowsStartPage(BrowserWindowInterface* window,
                    content::WebContents* contents);
// True if it has the whole page area and not a pane of a split.
bool StartPageFillsWindow(BrowserWindowInterface* window);

// The view for one pane. It must be a child of the pane's WebView.
std::unique_ptr<views::View> CreateStartPage(BrowserView* browser_view);
// Call after the pane's WebView has new contents.
void SetStartPageContents(views::View* page, content::WebContents* contents);

// Focuses the start page that `contents` shows. False if it shows none.
bool FocusStartPage(content::WebContents* contents);
// True if the start page of the active pane has the keyboard.
bool StartPageHasFocus(BrowserView* browser_view);

// The one place for quiet messages, under the line of the active pane. Its
// children stand in a centered column. Null if there is no start page.
views::View* StartPageMessages(BrowserView* browser_view);

// For tests.
void ReadStartPage(BrowserView* browser_view, base::DictValue& state);

}  // namespace open_desktop

#endif  // OPEN_START_PAGE_H_
