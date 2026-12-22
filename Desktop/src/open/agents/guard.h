#ifndef OPEN_AGENTS_GUARD_H_
#define OPEN_AGENTS_GUARD_H_

#include <memory>

#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/frame_tree_node_id.h"

class GURL;
namespace blink {
class URLLoaderThrottle;
}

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

// Ends the service workers of web sites that started without a guard. They start
// again when their site needs them. Chromium has no such way for shared workers.
void RestartWorkers(content::BrowserContext* context);

// A changing fetchLater() never leaves an agent's tab. Null: not such a tab.
std::unique_ptr<blink::URLLoaderThrottle> MaybeStopFetchLater(
    content::BrowserContext* context,
    content::FrameTreeNodeId frame);

// True if StopsConnection() must see the new WebSockets of this frame.
bool ChecksConnections(content::RenderFrameHost* frame);
// True for a new WebSocket or WebTransport connection that would need a
// question. It ends in silence, and most pages try again later.
bool StopsConnection(content::RenderFrameHost* frame, const GURL& url);

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_GUARD_H_
