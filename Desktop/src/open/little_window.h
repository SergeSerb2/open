#ifndef OPEN_LITTLE_WINDOW_H_
#define OPEN_LITTLE_WINDOW_H_

#include <string>
#include <vector>

#include "build/build_config.h"

class BrowserWindowInterface;
class Profile;
class GURL;

namespace open_desktop {
BrowserWindowInterface* RegularWindow(Profile* profile);
BrowserWindowInterface* OpenLittleWindow(Profile* profile,
                                         const GURL& url,
                                         const std::string& container);
BrowserWindowInterface* OpenExternalLittleWindow(Profile* profile,
                                                 const GURL& url);
void OpenLittleLinkInBrowser(BrowserWindowInterface* source, const GURL& url);
void SwitchLittleContainer(BrowserWindowInterface* window,
                           const std::string& container);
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
