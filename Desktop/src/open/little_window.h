#ifndef OPEN_LITTLE_WINDOW_H_
#define OPEN_LITTLE_WINDOW_H_

#include <string>
#include <vector>

#include "build/build_config.h"

namespace base {
class FilePath;
}
class BrowserWindowInterface;
class Profile;
class GURL;

namespace open_desktop {
BrowserWindowInterface* RegularWindow(Profile* profile);
// Shows `url`: in the window that has it open already, or in a new Little
// window. An empty `url` opens the search field.
BrowserWindowInterface* OpenLittleWindow(Profile* profile,
                                         const GURL& url,
                                         const std::string& container);
BrowserWindowInterface* OpenExternalLittleWindow(Profile* profile,
                                                 const GURL& url);
void OpenLittleLinkInBrowser(BrowserWindowInterface* source, const GURL& url);
void SwitchLittleContainer(BrowserWindowInterface* window,
                           const std::string& container);
// Opens the page of this Little window with the data of another Profile.
void SwitchLittleProfile(BrowserWindowInterface* window,
                         const base::FilePath& path);
void ResizeLittleField(BrowserWindowInterface* window, int height);
void ExpandLittleWindow(BrowserWindowInterface* window);
void CancelLittleCaller(BrowserWindowInterface* window);
#if BUILDFLAG(IS_MAC)
void ObserveLittleCaller();
#endif
struct Adoption {
  int window;
  std::string space;
  std::vector<std::string> tabs;
};
Adoption AdoptLittleTabs(BrowserWindowInterface* source,
                         const std::string& space);
}  // namespace open_desktop
#endif
