#include "open/agents/guard.h"

#include <memory>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "base/containers/unique_ptr_adapters.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/memory/self_deleting.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/service_worker_running_info.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/child_process_id.h"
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

// `from` answered with a redirect to `change.url`. On the same site this belongs
// to the request that went there, and only a No stops it. To another site it is
// a new request, and `from` sends it.
Verdict CheckRedirect(Control* control,
                      const url::Origin& from,
                      Change& change) {
  if (from != url::Origin::Create(change.url)) {
    change.from = from;
    return control ? control->Check(change) : Verdict::kBlock;
  }
  return control && control->Refuses(change) ? Verdict::kBlock : Verdict::kPass;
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
    if (net::HttpUtil::IsMethodSafe(info.new_method)) {
      return client_->OnReceiveRedirect(info, std::move(head));
    }
    const Verdict verdict = CheckRedirect(control_.get(), from, change_);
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
// comes, because a person can take over between two of them.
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
  // A request that waits: the two ends of its pipes. Nothing else can start it.
  // It goes when its page gives up, or with the factory. A frame can share the
  // factory of its parent.
  class Held {
   public:
    Held(HoldingFactory& factory,
         LoaderReceiver loader,
         int32_t id,
         uint32_t options,
         const network::ResourceRequest& request,
         ClientRemote client,
         const net::MutableNetworkTrafficAnnotationTag& annotation)
        : factory_(factory),
          loader_(std::move(loader)),
          id_(id),
          options_(options),
          request_(request),
          client_(std::move(client)),
          annotation_(annotation) {
      client_.set_disconnect_handler(
          base::BindOnce(&HoldingFactory::Drop, base::Unretained(&factory),
                         base::Unretained(this)));
    }

    base::WeakPtr<Held> GetWeakPtr() { return weak_.GetWeakPtr(); }

    void OnAnswer(bool allowed) {
      if (allowed) {
        factory_->target_->CreateLoaderAndStart(std::move(loader_), id_,
                                                options_, request_,
                                                client_.Unbind(), annotation_);
      } else {
        Block(client_.Unbind());
      }
      factory_->held_.erase(factory_->held_.find(this));  // Deletes this.
    }

   private:
    const raw_ref<HoldingFactory> factory_;
    LoaderReceiver loader_;
    const int32_t id_;
    const uint32_t options_;
    const network::ResourceRequest request_;
    mojo::Remote<network::mojom::URLLoaderClient> client_;
    const net::MutableNetworkTrafficAnnotationTag annotation_;
    base::WeakPtrFactory<Held> weak_{this};
  };

  ~HoldingFactory() override {
    held_.clear();
    Control::Sweep();
  }

  void Drop(Held* held) {
    held_.erase(held_.find(held));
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
                  IsType(request, Type::kCspReport) ||
                  request.is_fetch_later_api};
      const auto [control, verdict] = Judge(change);
      if (verdict == Verdict::kBlock) {
        return Block(std::move(client));
      }
      if (control && control->recent()) {
        client = Redirects::Watch(*control, change, std::move(client));
      }
      if (verdict == Verdict::kAsk) {
        auto held = std::make_unique<Held>(*this, std::move(loader), id, options,
                                           request, std::move(client),
                                           annotation);
        auto answer = base::BindOnce(&Held::OnAnswer, held->GetWeakPtr());
        held_.insert(std::move(held));
        return control->Ask(change, std::move(answer));
      }
    }
    target_->CreateLoaderAndStart(std::move(loader), id, options, request,
                                  std::move(client), annotation);
  }

  mojo::Remote<network::mojom::URLLoaderFactory> target_;
  const base::WeakPtr<content::BrowserContext> context_;
  const base::WeakPtr<content::WebContents> contents_;
  const bool in_tab_;
  const url::Origin origin_;
  std::set<std::unique_ptr<Held>, base::UniquePtrComparator> held_;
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
    const auto last = url::Origin::Create(change_.url);
    change_.url = handle->GetURL();
    change_.caused = redirected;
    if (!handle->IsPost()) {
      return PROCEED;  // A redirect can turn it into a GET.
    }
    Verdict verdict = Verdict::kBlock;
    if (redirected) {
      verdict = CheckRedirect(control_.get(), last, change_);
    } else if (control_) {
      change_.from = handle->GetInitiatorOrigin().value_or(
          url::Origin::Create(change_.url));
      verdict = control_->Check(change_);
    }
    switch (verdict) {
      case Verdict::kPass:
        return PROCEED;
      case Verdict::kBlock:
        return CANCEL_AND_IGNORE;
      case Verdict::kAsk:
        control_->Ask(change_, base::BindOnce(&HoldingThrottle::OnAnswer,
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
  Change change_;
  base::WeakPtrFactory<HoldingThrottle> weak_{this};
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
