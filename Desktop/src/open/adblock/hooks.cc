// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "open/adblock/hooks.h"

#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/task/bind_post_task.h"
#include "base/task/task_runner.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/isolation_info.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_request_headers.h"
#include "open/adblock/matcher.h"
#include "open/adblock/service.h"
#include "open/adblock/tab_helper.h"
#include "open/adblock/url_loader_factory.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "services/network/public/mojom/websocket.mojom.h"
#include "url/origin.h"

namespace open_desktop::adblock {

namespace {

using FactoryType = content::ContentBrowserClient::URLLoaderFactoryType;

constexpr char kBlockedMessage[] = "Blocked by Open's ad blocker";

// The top site of a frame-bearing hook.
GURL TopSiteOf(content::RenderFrameHost* frame) {
  return SiteOf(frame->GetOutermostMainFrame()->GetLastCommittedOrigin());
}

// The party source: the site of |origin|, else |top_site|. Both can be empty;
// then every request is a third party.
GURL SourceFor(const url::Origin& origin, const GURL& top_site) {
  GURL site = SiteOf(origin);
  return site.is_valid() ? site : top_site;
}

// |service| when it blocks ads on |frame|'s top site, else null. The frame's
// URL does not count: about:blank, srcdoc and blob frames act for their site.
Service* ActiveServiceFor(Service* service, content::RenderFrameHost* frame) {
  if (!service || !service->IsEnabled() || !frame) {
    return nullptr;
  }
  const GURL top_site = TopSiteOf(frame);
  if (!SourceFor(frame->GetLastCommittedOrigin(), top_site)
           .SchemeIsHTTPOrHTTPS() ||
      service->IsExcludedOnUi(top_site.host())) {
    return nullptr;
  }
  return service;
}

// Matcher sequence, including the bounded first-load wait. The reply retains
// the existing UI/frame-liveness path; holding adds no UI work per request.
void CheckSocket(scoped_refptr<Matcher> matcher,
                 GURL url,
                 GURL source,
                 std::string top_host,
                 open_adblock::OpenRequestType type,
                 base::TimeTicks request_start,
                 base::OnceCallback<void(bool)> reply) {
  auto check = base::BindOnce(
      [](scoped_refptr<Matcher> matcher, GURL url, GURL source,
         std::string top_host, open_adblock::OpenRequestType type,
         base::OnceCallback<void(bool)> reply, bool fail_open) {
        const bool blocked =
            !fail_open && matcher->IsActiveFor(top_host) &&
            matcher->Check(url, source, type, kMatchCapBytes).matched;
        std::move(reply).Run(blocked);
      },
      matcher, std::move(url), std::move(source), top_host, type,
      std::move(reply));
  if (matcher->NeedsFirstEngineHold(top_host)) {
    matcher->HoldForFirstEngine(std::move(top_host), request_start,
                                std::move(check));
  } else {
    std::move(check).Run(false);
  }
}

void CountSocketBlock(content::RenderFrameHost* frame, const char* kind) {
  VLOG(1) << "AdBlock: blocked a " << kind;
  TabHelper::AddStops(frame, 1);
}

void OnWebSocketChecked(
    content::WeakDocumentPtr document,
    content::ContentBrowserClient::WebSocketFactory factory,
    GURL url,
    net::SiteForCookies site_for_cookies,
    std::optional<std::string> user_agent,
    mojo::PendingRemote<network::mojom::WebSocketHandshakeClient>
        handshake_client,
    content::ContentBrowserClient::WebSocketOptions options,
    AdBlockChromeWebSocket chrome,
    bool blocked) {
  content::RenderFrameHost* frame = document.AsRenderFrameHostIfValid();
  if (!frame) {
    // The document that asked is gone: no socket may start for it.
    return;
  }
  if (blocked) {
    mojo::Remote<network::mojom::WebSocketHandshakeClient> client(
        std::move(handshake_client));
    client->OnFailure(kBlockedMessage, net::ERR_BLOCKED_BY_CLIENT, 0);
    CountSocketBlock(frame, "WebSocket");
    return;
  }
  std::move(chrome).Run(frame, std::move(factory), url, site_for_cookies,
                        user_agent, std::move(handshake_client),
                        std::move(options));
}

void OnWebTransportChecked(
    content::WeakDocumentPtr document,
    int process_id,
    int frame_routing_id,
    GURL url,
    url::Origin initiator_origin,
    mojo::PendingRemote<network::mojom::WebTransportHandshakeClient>
        handshake_client,
    content::ContentBrowserClient::WillCreateWebTransportCallback callback,
    AdBlockChromeWebTransport chrome,
    bool blocked) {
  content::RenderFrameHost* frame = document.AsRenderFrameHostIfValid();
  if (!frame) {
    return;
  }
  if (blocked) {
    CountSocketBlock(frame, "WebTransport");
    std::move(callback).Run(
        std::move(handshake_client),
        network::mojom::WebTransportError::New(net::ERR_BLOCKED_BY_CLIENT, 0,
                                               kBlockedMessage, false));
    return;
  }
  std::move(chrome).Run(process_id, frame_routing_id, url, initiator_origin,
                        std::move(handshake_client), std::move(callback));
}

}  // namespace

void MaybeProxyURLLoaderFactoryForAdBlock(
    Service* service,
    content::RenderFrameHost* frame,
    content::ContentBrowserClient::URLLoaderFactoryType type,
    const url::Origin& request_initiator,
    const net::IsolationInfo& isolation_info,
    ukm::SourceIdObj page_source_id,
    network::URLLoaderFactoryBuilder& factory_builder) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!service || !service->IsEnabled()) {
    return;
  }
  // The tab's helper exists before the page commits, so that it can record
  // whether the page started with blocking on (§7.5).
  if (frame) {
    if (auto* web_contents = content::WebContents::FromRenderFrameHost(frame)) {
      TabHelper::GetOrCreate(web_contents);
    }
  }
  // §7.2 rule 3: the factory types that are proxied.
  bool subframe_navigation = false;
  switch (type) {
    case FactoryType::kDocumentSubResource:
    case FactoryType::kWorkerSubResource:
    case FactoryType::kServiceWorkerSubResource:
    case FactoryType::kWorkerMainResource:
    case FactoryType::kServiceWorkerScript:
      break;
    case FactoryType::kNavigation:
      // The two bundled lists never block a main-frame navigation.
      if (!frame || !frame->GetParentOrOuterDocument()) {
        return;
      }
      subframe_navigation = true;
      break;
    default:
      return;
  }
  // §7.2 rule 4: an extension's, WebUI's or DevTools' own traffic.
  const GURL initiator_site = SiteOf(request_initiator);
  if (initiator_site.is_valid() && !initiator_site.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  // §7.2: the top site, from the first source that exists. A document's own
  // factory is made before its commit: |frame| can still hold the previous
  // page then, but the isolation info is already the new page's.
  GURL top_site;
  if (isolation_info.top_frame_origin()) {
    top_site = SiteOf(*isolation_info.top_frame_origin());
  } else if (frame) {
    top_site = TopSiteOf(frame);
  } else {
    top_site = initiator_site;
  }
  std::string top_host(top_site.host());
  if (service->IsExcludedOnUi(top_host)) {
    return;
  }

  AdBlockFactoryContext context;
  context.matcher = service->matcher();
  context.initiator = request_initiator;
  context.initiator_url = SourceFor(request_initiator, top_site);
  context.top_host = std::move(top_host);
  context.subframe_navigation = subframe_navigation;
  if (frame) {
    // Only a document's own factory can be older than its page. The others
    // come from a committed document.
    content::RenderFrameHost* main = frame->GetOutermostMainFrame();
    context.main_frame_id = main->GetGlobalId();
    if (type == FactoryType::kDocumentSubResource) {
      context.page_source_id = page_source_id.ToInt64();
    } else if (!main->IsInLifecycleState(
                   content::RenderFrameHost::LifecycleState::kPrerendering)) {
      context.page_source_id = main->GetPageUkmSourceId();
    }
  }
  VLOG(1) << "AdBlock: attached factory for type " << static_cast<int>(type);
  auto [receiver, remote] = factory_builder.Append();
  // Requests sent before the bind wait in the pipe.
  AdBlockMatcherTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce(&URLLoaderFactory::Bind, std::move(receiver),
                                std::move(remote), std::move(context)));
}

bool AdBlockWantsWebSocket(Service* service, content::RenderFrameHost* frame) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  return ActiveServiceFor(service, frame) != nullptr;
}

void AdBlockCreateWebSocket(
    Service* active_service,
    content::RenderFrameHost* frame,
    content::ContentBrowserClient::WebSocketFactory factory,
    const GURL& url,
    const net::SiteForCookies& site_for_cookies,
    const std::optional<std::string>& user_agent,
    mojo::PendingRemote<network::mojom::WebSocketHandshakeClient>
        handshake_client,
    content::ContentBrowserClient::WebSocketOptions options,
    AdBlockChromeWebSocket chrome) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  const auto request_start = base::TimeTicks::Now();
  Service* service = ActiveServiceFor(active_service, frame);
  if (!service) {
    std::move(chrome).Run(frame, std::move(factory), url, site_for_cookies,
                          user_agent, std::move(handshake_client),
                          std::move(options));
    return;
  }
  auto reply = base::BindPostTask(
      content::GetUIThreadTaskRunner({}),
      base::BindOnce(&OnWebSocketChecked, frame->GetWeakDocumentPtr(),
                     std::move(factory), url, site_for_cookies, user_agent,
                     std::move(handshake_client), std::move(options),
                     std::move(chrome)));
  const GURL top_site = TopSiteOf(frame);
  AdBlockMatcherTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(&CheckSocket, service->matcher(), url,
                     SourceFor(frame->GetLastCommittedOrigin(), top_site),
                     std::string(top_site.host()),
                     open_adblock::OpenRequestType::Websocket, request_start,
                     std::move(reply)));
}

void AdBlockWillCreateWebTransport(
    Service* active_service,
    int process_id,
    int frame_routing_id,
    const GURL& url,
    const url::Origin& initiator_origin,
    mojo::PendingRemote<network::mojom::WebTransportHandshakeClient>
        handshake_client,
    content::ContentBrowserClient::WillCreateWebTransportCallback callback,
    AdBlockChromeWebTransport chrome) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  const auto request_start = base::TimeTicks::Now();
  content::RenderFrameHost* frame =
      content::RenderFrameHost::FromID(process_id, frame_routing_id);
  Service* service = ActiveServiceFor(active_service, frame);
  if (!service) {
    std::move(chrome).Run(process_id, frame_routing_id, url, initiator_origin,
                          std::move(handshake_client), std::move(callback));
    return;
  }
  auto reply = base::BindPostTask(
      content::GetUIThreadTaskRunner({}),
      base::BindOnce(&OnWebTransportChecked, frame->GetWeakDocumentPtr(),
                     process_id, frame_routing_id, url, initiator_origin,
                     std::move(handshake_client), std::move(callback),
                     std::move(chrome)));
  const GURL top_site = TopSiteOf(frame);
  AdBlockMatcherTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce(&CheckSocket, service->matcher(), url,
                                SourceFor(initiator_origin, top_site),
                                std::string(top_site.host()),
                                open_adblock::OpenRequestType::Other,
                                request_start, std::move(reply)));
}

}  // namespace open_desktop::adblock
