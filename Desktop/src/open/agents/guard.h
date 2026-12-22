#ifndef OPEN_AGENTS_GUARD_H_
#define OPEN_AGENTS_GUARD_H_

#include "content/public/browser/content_browser_client.h"

namespace content {
class BrowserContext;
class NavigationThrottleRegistry;
class RenderFrameHost;
}  // namespace content
namespace network {
class URLLoaderFactoryBuilder;
}
namespace url {
class Origin;
}

// Chromium calls these for every page and worker. A changing request in an
// agent's tab waits here, before it leaves the browser. A request that gets no
// answer never leaves, also if its page, frame or tab is gone.
namespace open_desktop::agents {

void MaybeHoldRequests(content::BrowserContext* context,
                       content::RenderFrameHost* frame,
                       content::ContentBrowserClient::URLLoaderFactoryType type,
                       const url::Origin& origin,
                       network::URLLoaderFactoryBuilder& builder);

void MaybeHoldNavigation(content::NavigationThrottleRegistry& registry);

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_GUARD_H_
