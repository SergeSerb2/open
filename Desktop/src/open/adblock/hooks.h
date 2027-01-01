// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef OPEN_ADBLOCK_HOOKS_H_
#define OPEN_ADBLOCK_HOOKS_H_

#include "content/public/browser/content_browser_client.h"
#include "open/adblock/socket_hooks.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace content {
class RenderFrameHost;
}
namespace net {
class IsolationInfo;
}
namespace network {
class URLLoaderFactoryBuilder;
}
namespace url {
class Origin;
}

namespace open_desktop::adblock {

class Service;

// Runs after agent checks and before extension proxies.
void MaybeProxyURLLoaderFactoryForAdBlock(
    Service* service,
    content::RenderFrameHost* frame,
    content::ContentBrowserClient::URLLoaderFactoryType type,
    const url::Origin& request_initiator,
    const net::IsolationInfo& isolation_info,
    ukm::SourceIdObj page_source_id,
    network::URLLoaderFactoryBuilder& factory_builder);

}  // namespace open_desktop::adblock

#endif  // OPEN_ADBLOCK_HOOKS_H_
