#ifndef OPEN_NEWS_H_
#define OPEN_NEWS_H_

#include "base/values.h"

namespace content {
class WebContents;
}

// "What's new": the notes of the releases, packed into the app.
namespace open_desktop {

inline constexpr char kNewsUrl[] = "chrome://open-pages/news";
inline constexpr char kReleasesUrl[] =
    "https://github.com/SergeSerb2/open/releases";

// A profile's choice to see the page after an update.
inline constexpr char kNewsPref[] = "open.news.after_update";
// In Local State: the last version whose notes were open, for all profiles.
inline constexpr char kNewsVersionPref[] = "open.news.version";

// The releases up to this version, the newest first.
base::ListValue ReleaseNotes();

// The version that runs has no more news: a person starts with it, or its page
// opens now. The version is on disk before a page can end the browser.
void SkipNews();
// Whether this version brought a feature that nobody has seen here.
bool HasNews();

// A page that opened behind the person's own page. The sidebar marks it until
// it is on screen.
void MarkUnread(content::WebContents* page);
bool IsUnread(content::WebContents* page);

}  // namespace open_desktop

#endif  // OPEN_NEWS_H_
