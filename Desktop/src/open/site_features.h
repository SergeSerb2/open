#ifndef OPEN_SITE_FEATURES_H_
#define OPEN_SITE_FEATURES_H_

class BrowserWindowInterface;
namespace content {
class NavigationThrottleRegistry;
}

namespace open_desktop {

void InitializeSiteFeatures(BrowserWindowInterface* window);
void MaybeAddSpaceRoutingThrottle(
    content::NavigationThrottleRegistry& registry);

}  // namespace open_desktop

#endif  // OPEN_SITE_FEATURES_H_
