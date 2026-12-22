#include "open/agents/guard.h"

#include <memory>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/self_deleting.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/service_worker_running_info.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/net_errors.h"
#include "net/http/http_util.h"
#include "net/url_request/redirect_info.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "open/agents/agents.h"
#include "open/agents/control.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/self_deleting_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace open_desktop::agents {
namespace {

using LoaderReceiver = mojo::PendingReceiver<network::mojom::URLLoader>;
using ClientRemote = mojo::PendingRemote<network::mojom::URLLoaderClient>;

// Null for a request that only reads.
std::optional<Kind> KindOf(const network::ResourceRequest& request) {
  std::string method = request.method;
  // Many servers do what these headers say.
  for (const char* header : {"X-HTTP-Method-Override", "X-Method-Override",
                             "X-HTTP-Method"}) {
    const auto other = request.headers.GetHeader(header);
    if (other && !net::HttpUtil::IsMethodSafe(*other)) {
      method = *other;
    }
  }
  if (base::EqualsCaseInsensitiveASCII(method, "DELETE")) {
    return Kind::kDelete;
  }
  if (net::HttpUtil::IsMethodSafe(method)) {
    return std::nullopt;
  }
  return Kind::kSend;
}

bool IsType(const network::ResourceRequest& request,
            blink::mojom::ResourceType type) {
  return request.resource_type == static_cast<int>(type);
}

void Block(ClientRemote client) {
  mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
      ->OnComplete(
          network::URLLoaderCompletionStatus(net::ERR_BLOCKED_BY_CLIENT));
}

// Follows a request that can change something while its action runs. A redirect
// to another site is a new request: 307 and 308 send the same data there.
class Redirects : public network::mojom::URLLoaderClient {
 public:
  static ClientRemote Watch(Control& control,
                            Change change,
                            ClientRemote client) {
    ClientRemote remote;
    auto* self = new Redirects(control, std::move(change), std::move(client));
    self->receiver_.Bind(remote.InitWithNewPipeAndPassReceiver());
    self->receiver_.set_disconnect_handler(
        base::BindOnce(&Redirects::Delete, base::Unretained(self)));
    return remote;
  }

 private:
  Redirects(Control& control, Change change, ClientRemote client)
      : control_(control.GetWeakPtr()),
        change_(std::move(change)),
        client_(std::move(client)) {
    change_.caused = true;
    client_.set_disconnect_handler(
        base::BindOnce(&Redirects::Delete, base::Unretained(this)));
  }
  ~Redirects() override {
    weak_.InvalidateWeakPtrs();
    Control::Sweep();
  }

  void Delete() { delete this; }

  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr hints) override {
    client_->OnReceiveEarlyHints(std::move(hints));
  }
  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {
    client_->OnReceiveResponse(std::move(head), std::move(body),
                               std::move(cached_metadata));
  }
  void OnReceiveRedirect(const net::RedirectInfo& info,
                         network::mojom::URLResponseHeadPtr head) override {
    const auto from = url::Origin::Create(change_.url);
    change_.url = info.new_url;
    if (net::HttpUtil::IsMethodSafe(info.new_method) ||
        from == url::Origin::Create(info.new_url)) {
      return client_->OnReceiveRedirect(info, std::move(head));
    }
    const Verdict verdict =
        control_ ? control_->Check(change_) : Verdict::kBlock;
    auto next = base::BindOnce(&Redirects::OnAnswer, weak_.GetWeakPtr(), info,
                               std::move(head));
    if (verdict == Verdict::kAsk) {
      return control_->Ask(change_, std::move(next));
    }
    std::move(next).Run(verdict == Verdict::kPass);
  }
  void OnUploadProgress(int64_t position,
                        int64_t size,
                        OnUploadProgressCallback done) override {
    client_->OnUploadProgress(position, size, std::move(done));
  }
  void OnTransferSizeUpdated(int32_t size) override {
    client_->OnTransferSizeUpdated(size);
  }
  void OnComplete(const network::URLLoaderCompletionStatus& status) override {
    client_->OnComplete(status);
    Delete();
  }

  // The network waits until the page follows the redirect.
  void OnAnswer(const net::RedirectInfo& info,
                network::mojom::URLResponseHeadPtr head,
                bool allowed) {
    if (allowed) {
      return client_->OnReceiveRedirect(info, std::move(head));
    }
    OnComplete(network::URLLoaderCompletionStatus(net::ERR_BLOCKED_BY_CLIENT));
  }

  const base::WeakPtr<Control> control_;
  Change change_;
  mojo::Receiver<network::mojom::URLLoaderClient> receiver_{this};
  mojo::Remote<network::mojom::URLLoaderClient> client_;
  base::WeakPtrFactory<Redirects> weak_{this};
};

// Stands between a page or worker and the network. It decides when a request
// comes, because a person can take over between two of them. Each request that
// waits is only the two ends of its pipes. Nothing else can start it.
class HoldingFactory : public network::SelfDeletingURLLoaderFactory {
 public:
  static void Add(content::BrowserContext* context,
                  content::WebContents* contents,
                  const url::Origin& origin,
                  network::URLLoaderFactoryBuilder& builder) {
    auto [receiver, target] = builder.Append();
    base::MakeSelfDeleting<HoldingFactory>(std::move(receiver),
                                           std::move(target), context,
                                           contents, origin);
  }

  HoldingFactory(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> target,
      content::BrowserContext* context,
      content::WebContents* contents,
      const url::Origin& origin,
      base::SelfDeletingPassKey key)
      : network::SelfDeletingURLLoaderFactory(std::move(receiver), key),
        target_(std::move(target)),
        context_(context->GetWeakPtr()),
        contents_(contents ? contents->GetWeakPtr() : nullptr),
        in_tab_(contents),
        origin_(origin) {
    target_.set_disconnect_handler(
        base::BindOnce(&HoldingFactory::DisconnectReceiversAndDestroy,
                       base::Unretained(this)));
  }

 private:
  ~HoldingFactory() override {
    weak_.InvalidateWeakPtrs();
    Control::Sweep();
  }

  std::pair<Control*, Verdict> Judge(const Change& change) const {
    if (!in_tab_) {
      return context_ ? Control::CheckWorker(context_.get(), origin_, change)
                      : std::pair<Control*, Verdict>(nullptr, Verdict::kPass);
    }
    // Only a tab that an agent used has this object. Now the tab is gone.
    auto* control =
        contents_ ? Control::FromWebContents(contents_.get()) : nullptr;
    return {control, control ? control->Check(change) : Verdict::kBlock};
  }

  void CreateLoaderAndStart(
      LoaderReceiver loader,
      int32_t id,
      uint32_t options,
      const network::ResourceRequest& request,
      ClientRemote client,
      const net::MutableNetworkTrafficAnnotationTag& annotation) override {
    using Type = blink::mojom::ResourceType;
    if (const auto kind = KindOf(request)) {
      const Change change{
          .kind = *kind,
          .url = request.url,
          .from = request.request_initiator.value_or(origin_),
          .ping = IsType(request, Type::kPing) ||
                  IsType(request, Type::kCspReport)};
      const auto [control, verdict] = Judge(change);
      if (verdict == Verdict::kBlock) {
        return Block(std::move(client));
      }
      if (control && control->recent()) {
        client = Redirects::Watch(*control, change, std::move(client));
      }
      if (verdict == Verdict::kAsk) {
        return control->Ask(
            change, base::BindOnce(&HoldingFactory::OnAnswer,
                                   weak_.GetWeakPtr(), std::move(loader), id,
                                   options, request, std::move(client),
                                   annotation));
      }
    }
    target_->CreateLoaderAndStart(std::move(loader), id, options, request,
                                  std::move(client), annotation);
  }

  void OnAnswer(LoaderReceiver loader,
                int32_t id,
                uint32_t options,
                network::ResourceRequest request,
                ClientRemote client,
                net::MutableNetworkTrafficAnnotationTag annotation,
                bool allowed) {
    if (!allowed) {
      return Block(std::move(client));
    }
    target_->CreateLoaderAndStart(std::move(loader), id, options, request,
                                  std::move(client), annotation);
  }

  mojo::Remote<network::mojom::URLLoaderFactory> target_;
  const base::WeakPtr<content::BrowserContext> context_;
  const base::WeakPtr<content::WebContents> contents_;
  const bool in_tab_;
  const url::Origin origin_;
  base::WeakPtrFactory<HoldingFactory> weak_{this};
};

content::WebContents* InitiatorOf(content::NavigationHandle& handle) {
  const auto& frame = handle.GetInitiatorFrameToken();
  return frame ? content::WebContents::FromRenderFrameHost(
                     content::RenderFrameHost::FromFrameToken(
                         content::GlobalRenderFrameHostToken(
                             handle.GetInitiatorProcessId(), *frame)))
               : nullptr;
}

// Holds a form or another navigation that is not GET.
class HoldingThrottle : public content::NavigationThrottle {
 public:
  HoldingThrottle(content::NavigationThrottleRegistry& registry,
                  Control& control)
      : content::NavigationThrottle(registry), control_(control.GetWeakPtr()) {}

  ~HoldingThrottle() override {
    weak_.InvalidateWeakPtrs();
    Control::Sweep();
  }

  ThrottleCheckResult WillStartRequest() override {
    return Check(/*redirected=*/false);
  }
  ThrottleCheckResult WillRedirectRequest() override {
    return Check(/*redirected=*/true);
  }
  const char* GetNameForLogging() override { return "OpenAgentGuard"; }

 private:
  ThrottleCheckResult Check(bool redirected) {
    auto* handle = navigation_handle();
    const GURL last = std::exchange(url_, handle->GetURL());
    // A redirect can turn it into a GET. On the same site it goes on.
    if (!handle->IsPost() ||
        (redirected &&
         url::Origin::Create(last) == url::Origin::Create(url_))) {
      return PROCEED;
    }
    const Change change{.url = url_,
                        .from = handle->GetInitiatorOrigin().value_or(
                            url::Origin::Create(url_)),
                        .caused = redirected};
    switch (control_ ? control_->Check(change) : Verdict::kBlock) {
      case Verdict::kPass:
        return PROCEED;
      case Verdict::kBlock:
        return CANCEL_AND_IGNORE;
      case Verdict::kAsk:
        control_->Ask(change, base::BindOnce(&HoldingThrottle::OnAnswer,
                                             weak_.GetWeakPtr()));
        return DEFER;
    }
  }

  void OnAnswer(bool allowed) {
    if (allowed) {
      Resume();
    } else {
      CancelDeferredNavigation(CANCEL_AND_IGNORE);
    }
  }

  const base::WeakPtr<Control> control_;
  GURL url_;
  base::WeakPtrFactory<HoldingThrottle> weak_{this};
};

// The browser itself sends a fetchLater(), often after its page is gone.
class LaterThrottle : public blink::URLLoaderThrottle {
 public:
  void WillStartRequest(network::ResourceRequest* request, bool*) override {
    if (request->is_fetch_later_api && KindOf(*request)) {
      delegate_->CancelWithError(net::ERR_BLOCKED_BY_CLIENT);
    }
  }
};

// The control of the tab that wants a new connection for messages. Nobody can
// see what such a connection says, so there is no question about it.
Control* HeldTab(content::RenderFrameHost* frame) {
  auto* contents =
      frame ? content::WebContents::FromRenderFrameHost(frame) : nullptr;
  auto* control = contents ? Control::FromWebContents(contents) : nullptr;
  return control && control->held() ? control : nullptr;
}

}  // namespace

void MaybeHoldRequests(content::BrowserContext* context,
                       content::RenderFrameHost* frame,
                       content::ContentBrowserClient::URLLoaderFactoryType type,
                       const url::Origin& origin,
                       network::URLLoaderFactoryBuilder& builder) {
  using Type = content::ContentBrowserClient::URLLoaderFactoryType;
  if (type == Type::kNavigation || type == Type::kDownload) {
    return;
  }
  auto* contents =
      frame ? content::WebContents::FromRenderFrameHost(frame) : nullptr;
  // A worker can start before the agent acts, and it can serve many tabs.
  if (contents ? !!Control::FromWebContents(contents) : HasActors(context)) {
    HoldingFactory::Add(context, contents, origin, builder);
  }
}

void MaybeHoldNavigation(content::NavigationThrottleRegistry& registry) {
  auto& handle = registry.GetNavigationHandle();
  if (!handle.IsPost()) {
    return;
  }
  // A form can open its result in a new tab.
  for (auto* contents : {handle.GetWebContents(), InitiatorOf(handle)}) {
    auto* control = contents ? Control::FromWebContents(contents) : nullptr;
    if (control && control->held()) {
      registry.AddThrottle(
          std::make_unique<HoldingThrottle>(registry, *control));
      return;
    }
  }
}

void RestartWorkers(content::BrowserContext* context) {
  context->ForEachLoadedStoragePartition(
      [](content::StoragePartition* partition) {
        auto* workers = partition->GetServiceWorkerContext();
        std::set<blink::StorageKey> keys;
        for (const auto& [id, info] : workers->GetRunningServiceWorkerInfos()) {
          if (info.scope.SchemeIsHTTPOrHTTPS()) {
            keys.insert(info.key);
          }
        }
        for (const auto& key : keys) {
          workers->StopAllServiceWorkersForStorageKey(key);
        }
      });
}

std::unique_ptr<blink::URLLoaderThrottle> MaybeStopFetchLater(
    content::BrowserContext* context,
    content::FrameTreeNodeId frame) {
  auto* contents = content::WebContents::FromFrameTreeNodeId(frame);
  auto* control = contents ? Control::FromWebContents(contents) : nullptr;
  // Without a tab, nobody knows any more whose request it is.
  if (contents ? control && control->held() : HasActors(context)) {
    return std::make_unique<LaterThrottle>();
  }
  return nullptr;
}

bool ChecksConnections(content::RenderFrameHost* frame) {
  return HeldTab(frame) != nullptr;
}

bool StopsConnection(content::RenderFrameHost* frame, const GURL& url) {
  auto* control = HeldTab(frame);
  if (!control) {
    return false;
  }
  GURL::Replacements http;
  if (url.SchemeIsWSOrWSS()) {
    http.SetSchemeStr(url.SchemeIs(url::kWssScheme) ? url::kHttpsScheme
                                                    : url::kHttpScheme);
  }
  return control->Check({.url = url.ReplaceComponents(http),
                         .from = frame->GetLastCommittedOrigin()}) !=
         Verdict::kPass;
}

}  // namespace open_desktop::agents
