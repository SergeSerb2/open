#include "open/agents/guard.h"

#include <memory>
#include <tuple>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/self_deleting.h"
#include "base/memory/weak_ptr.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/net_errors.h"
#include "net/http/http_util.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "open/agents/agents.h"
#include "open/agents/control.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/self_deleting_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom-shared.h"
#include "url/origin.h"

namespace open_desktop::agents {
namespace {

using LoaderReceiver = mojo::PendingReceiver<network::mojom::URLLoader>;
using ClientRemote = mojo::PendingRemote<network::mojom::URLLoaderClient>;

bool Changes(const std::string& method) {
  return !net::HttpUtil::IsMethodSafe(method);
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
  ~HoldingFactory() override = default;

  Control* FindControl() const {
    if (in_tab_) {
      return contents_ ? Control::FromWebContents(contents_.get()) : nullptr;
    }
    return context_ ? Control::ForWorker(context_.get(), origin_) : nullptr;
  }

  void CreateLoaderAndStart(
      LoaderReceiver loader,
      int32_t id,
      uint32_t options,
      const network::ResourceRequest& request,
      ClientRemote client,
      const net::MutableNetworkTrafficAnnotationTag& annotation) override {
    using Type = blink::mojom::ResourceType;
    Control* control = Changes(request.method) && !IsType(request, Type::kPing)
                           ? FindControl()
                           : nullptr;
    Change change{request.method, request.url,
                  request.request_initiator.value_or(origin_)};
    if (!control || !control->MustAsk(change)) {
      return target_->CreateLoaderAndStart(std::move(loader), id, options,
                                           request, std::move(client),
                                           annotation);
    }
    if (IsType(request, Type::kCspReport)) {
      return Block(std::move(client));  // Not worth a question.
    }
    control->Ask(std::move(change),
                 base::BindOnce(&HoldingFactory::OnAnswer, weak_.GetWeakPtr(),
                                std::move(loader), id, options, request,
                                std::move(client), annotation));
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

  ThrottleCheckResult WillStartRequest() override { return Check(); }
  ThrottleCheckResult WillRedirectRequest() override { return Check(); }
  const char* GetNameForLogging() override { return "OpenAgentGuard"; }

 private:
  ThrottleCheckResult Check() {
    auto* handle = navigation_handle();
    if (!handle->IsPost()) {
      return PROCEED;  // A redirect can turn it into a GET.
    }
    if (!control_) {
      return CANCEL_AND_IGNORE;
    }
    Change change{"POST", handle->GetURL(),
                  handle->GetInitiatorOrigin().value_or(
                      url::Origin::Create(handle->GetURL()))};
    if (!control_->MustAsk(change)) {
      return PROCEED;
    }
    // The answer can come inside Ask().
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(&Control::Ask, control_, std::move(change),
                       base::BindOnce(&HoldingThrottle::OnAnswer,
                                      weak_.GetWeakPtr())));
    return DEFER;
  }

  void OnAnswer(bool allowed) {
    if (allowed) {
      Resume();
    } else {
      CancelDeferredNavigation(CANCEL_AND_IGNORE);
    }
  }

  const base::WeakPtr<Control> control_;
  base::WeakPtrFactory<HoldingThrottle> weak_{this};
};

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

}  // namespace open_desktop::agents
