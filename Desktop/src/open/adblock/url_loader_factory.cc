// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "open/adblock/url_loader_factory.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "net/url_request/redirect_info.h"
#include "open/adblock/tab_helper.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

namespace open_desktop::adblock {

namespace {

using network::mojom::RequestDestination;
using open_adblock::OpenRequestType;

// The longest list CSP added to one response. Real $csp values are well
// under 1 KiB; the joined value of every matching rule is still far below
// this.
constexpr size_t kMaxListCspBytes = 8 * 1024;

// --- Request mapping (§7.3) ----------------------------------------------

OpenRequestType RequestTypeOf(const network::ResourceRequest& request) {
  if (request.is_fetch_like_api) {
    return OpenRequestType::Xmlhttprequest;
  }
  if (request.keepalive && request.destination == RequestDestination::kEmpty) {
    return OpenRequestType::Ping;
  }
  switch (request.destination) {
    case RequestDestination::kIframe:
    case RequestDestination::kFrame:
    case RequestDestination::kFencedframe:
      return OpenRequestType::Subdocument;
    case RequestDestination::kScript:
    case RequestDestination::kJson:
    case RequestDestination::kWorker:
    case RequestDestination::kSharedWorker:
    case RequestDestination::kServiceWorker:
    case RequestDestination::kAudioWorklet:
    case RequestDestination::kPaintWorklet:
      return OpenRequestType::Script;
    case RequestDestination::kImage:
      return OpenRequestType::Image;
    case RequestDestination::kStyle:
    case RequestDestination::kXslt:
      return OpenRequestType::Stylesheet;
    case RequestDestination::kFont:
      return OpenRequestType::Font;
    case RequestDestination::kAudio:
    case RequestDestination::kVideo:
    case RequestDestination::kTrack:
      return OpenRequestType::Media;
    case RequestDestination::kEmbed:
    case RequestDestination::kObject:
      return OpenRequestType::Object;
    case RequestDestination::kReport:
      return OpenRequestType::CspReport;
    default:
      return OpenRequestType::Other;
  }
}

// The party source: the site of the request's initiator, else the factory's.
const GURL& SourceOf(const network::ResourceRequest& request,
                     const AdBlockFactoryContext& context,
                     GURL& other_initiator_url) {
  if (request.request_initiator &&
      *request.request_initiator != context.initiator) {
    other_initiator_url = SiteOf(*request.request_initiator);
    if (other_initiator_url.is_valid()) {
      return other_initiator_url;
    }
  }
  return context.initiator_url;
}

// The list's CSP directives for one subframe response (§7.4), or "" when
// there are none or they are unusable: longer than kMaxListCspBytes or not
// a valid header value. Dropped, never cut: a cut directive can mean
// something else.
std::string ListCspOf(const open_adblock::OpenBlockerResult& result) {
  const std::string_view csp(result.csp_directives.data(),
                             result.csp_directives.size());
  if (csp.size() > kMaxListCspBytes ||
      !net::HttpUtil::IsValidHeaderValue(csp)) {
    VLOG(1) << "AdBlock: dropped a list CSP of " << csp.size() << " bytes";
    return std::string();
  }
  return std::string(csp);
}

// A blocked frame or image leaves no error box: its element collapses.
network::URLLoaderCompletionStatus BlockedStatus(OpenRequestType type) {
  network::URLLoaderCompletionStatus status(net::ERR_BLOCKED_BY_CLIENT);
  status.should_collapse_initiator =
      type == OpenRequestType::Subdocument || type == OpenRequestType::Image;
  return status;
}

}  // namespace

AdBlockFactoryContext::AdBlockFactoryContext() = default;
AdBlockFactoryContext::AdBlockFactoryContext(AdBlockFactoryContext&&) = default;
AdBlockFactoryContext& AdBlockFactoryContext::operator=(
    AdBlockFactoryContext&&) = default;
AdBlockFactoryContext::~AdBlockFactoryContext() = default;

// One allowed request between the client and the target
// (§7.5). Matcher sequence. Owned by its factory.
class URLLoader : public network::mojom::URLLoader,
                  public network::mojom::URLLoaderClient {
 public:
  URLLoader(URLLoaderFactory* factory,
            mojo::PendingReceiver<network::mojom::URLLoader> receiver,
            int32_t request_id,
            uint32_t options,
            mojo::PendingRemote<network::mojom::URLLoaderClient> client,
            const net::MutableNetworkTrafficAnnotationTag& annotation,
            OpenRequestType type,
            GURL source,
            std::string csp_directives)
      : factory_(factory),
        receiver_(this, std::move(receiver)),
        client_(std::move(client)),
        request_id_(request_id),
        options_(options),
        annotation_(annotation),
        type_(type),
        source_(std::move(source)),
        csp_directives_(std::move(csp_directives)) {
    receiver_.set_disconnect_with_reason_handler(
        base::BindOnce(&URLLoader::OnClientReset, base::Unretained(this)));
    client_.set_disconnect_handler(
        base::BindOnce(&URLLoader::Finish, base::Unretained(this)));
  }

  URLLoader(const URLLoader&) = delete;
  URLLoader& operator=(const URLLoader&) = delete;
  ~URLLoader() override = default;

  // §7.4 rule 5: start the request on the target now.
  void StartTarget(const network::ResourceRequest& request) {
    target_client_receiver_.reset();
    target_loader_.reset();
    factory_->target()->CreateLoaderAndStart(
        target_loader_.BindNewPipeAndPassReceiver(), request_id_, options_,
        request, target_client_receiver_.BindNewPipeAndPassRemote(),
        annotation_);
    target_client_receiver_.set_disconnect_handler(
        base::BindOnce(&URLLoader::OnTargetDisconnect, base::Unretained(this)));
  }

  // network::mojom::URLLoader:
  void FollowRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params,
      const std::optional<GURL>& new_url) override {
    if (target_loader_) {
      target_loader_->FollowRedirect(std::move(headers_update_params), new_url);
    }
  }
  void SetPriority(net::RequestPriority priority,
                   int32_t intra_priority_value) override {
    if (target_loader_) {
      target_loader_->SetPriority(priority, intra_priority_value);
    }
  }

  // network::mojom::URLLoaderClient:
  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr early_hints) override {
    client_->OnReceiveEarlyHints(std::move(early_hints));
  }
  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {
    // §7.4 CSP, subframe navigations only: the list's directives as one more
    // header; clearing parsed_headers makes the navigation parse them again
    // (F-26).
    if (!csp_directives_.empty() && head->headers) {
      head->headers->AddHeader("Content-Security-Policy", csp_directives_);
      head->parsed_headers.reset();
    }
    client_->OnReceiveResponse(std::move(head), std::move(body),
                               std::move(cached_metadata));
    // Keep forwarding through completion. Mojo pipe fusion requires both
    // endpoints to be unwritten; the response above has already used client_.
    // Fusing here would close the completion path (worker scripts then abort).
  }
  void OnReceiveRedirect(const net::RedirectInfo& redirect_info,
                         network::mojom::URLResponseHeadPtr head) override {
    // §7.5: check the new URL before the client sees it. Covers server
    // redirects and an inner extension proxy's redirects (§7.9).
    const AdBlockFactoryContext& context = factory_->context();
    if (context.matcher->IsActiveFor(context.top_host) &&
        redirect_info.new_url.SchemeIsHTTPOrHTTPS()) {
      const open_adblock::OpenBlockerResult result = context.matcher->Check(
          redirect_info.new_url, source_, type_, kMatchCapBytes);
      if (result.matched) {
        factory_->AddStop();
        CompleteAndFinish(BlockedStatus(type_));
        return;
      }
      if (context.subframe_navigation) {
        csp_directives_ = ListCspOf(result);
      }
    }
    client_->OnReceiveRedirect(redirect_info, std::move(head));
  }
  void OnUploadProgress(int64_t current_position,
                        int64_t total_size,
                        OnUploadProgressCallback callback) override {
    client_->OnUploadProgress(current_position, total_size,
                              std::move(callback));
  }
  void OnTransferSizeUpdated(int32_t transfer_size_diff) override {
    client_->OnTransferSizeUpdated(transfer_size_diff);
  }
  void OnComplete(const network::URLLoaderCompletionStatus& status) override {
    CompleteAndFinish(status);
  }

 private:
  void CompleteAndFinish(const network::URLLoaderCompletionStatus& status) {
    if (client_) {
      client_->OnComplete(status);
    }
    Finish();
  }

  // The client dropped the request. An extension proxy behind the target needs
  // the reason: after some redirects the same request starts again.
  void OnClientReset(uint32_t reason, const std::string& description) {
    if (target_loader_) {
      target_loader_.ResetWithReason(reason, description);
    }
    Finish();
  }

  // The target closed its client pipe: before OnComplete, that is an error.
  void OnTargetDisconnect() {
    CompleteAndFinish(network::URLLoaderCompletionStatus(net::ERR_ABORTED));
  }

  // Destroys this loader (the factory owns it). Nothing may follow.
  void Finish() { factory_->RemoveLoader(this); }

  const raw_ptr<URLLoaderFactory> factory_;
  mojo::Receiver<network::mojom::URLLoader> receiver_;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
  mojo::Remote<network::mojom::URLLoader> target_loader_;
  mojo::Receiver<network::mojom::URLLoaderClient> target_client_receiver_{this};
  const int32_t request_id_;
  const uint32_t options_;
  const net::MutableNetworkTrafficAnnotationTag annotation_;
  const OpenRequestType type_;
  const GURL source_;
  std::string csp_directives_;
};

// static
void URLLoaderFactory::Bind(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
    mojo::PendingRemote<network::mojom::URLLoaderFactory> target,
    AdBlockFactoryContext context) {
  // Owns itself; see MaybeDeleteSelf().
  new URLLoaderFactory(std::move(receiver), std::move(target),
                       std::move(context));
}

URLLoaderFactory::URLLoaderFactory(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
    mojo::PendingRemote<network::mojom::URLLoaderFactory> target,
    AdBlockFactoryContext context)
    : target_(std::move(target)), context_(std::move(context)) {
  receivers_.Add(this, std::move(receiver));
  receivers_.set_disconnect_handler(base::BindRepeating(
      &URLLoaderFactory::OnReceiverDisconnect, base::Unretained(this)));
  target_.set_disconnect_handler(base::BindOnce(
      &URLLoaderFactory::OnTargetDisconnect, base::Unretained(this)));
}

URLLoaderFactory::~URLLoaderFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  FlushStops();
}

// Only cold-held requests need a copy. Warm requests keep the existing path
// and serialize the incoming ResourceRequest directly. At most 128 copies
// (including sockets' continuations) are retained across the whole process.
struct URLLoaderFactory::ColdRequest {
  mojo::PendingReceiver<network::mojom::URLLoader> receiver;
  int32_t request_id;
  uint32_t options;
  network::ResourceRequest request;
  mojo::PendingRemote<network::mojom::URLLoaderClient> client;
  net::MutableNetworkTrafficAnnotationTag annotation;
};

void URLLoaderFactory::CreateLoaderAndStart(
    mojo::PendingReceiver<network::mojom::URLLoader> receiver,
    int32_t request_id,
    uint32_t options,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    const net::MutableNetworkTrafficAnnotationTag& annotation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (request.url.SchemeIsHTTPOrHTTPS() &&
      (!request.request_initiator ||
       request.request_initiator->scheme() != "chrome-extension") &&
      request.destination != RequestDestination::kDocument &&
      context_.matcher->NeedsFirstEngineHold(context_.top_host)) {
    auto held = std::make_unique<ColdRequest>(
        ColdRequest{std::move(receiver), request_id, options, request,
                    std::move(client), annotation});
    ++cold_pending_;
    context_.matcher->HoldForFirstEngine(
        context_.top_host, base::TimeTicks::Now(),
        base::BindOnce(&URLLoaderFactory::ResumeColdRequest,
                       weak_ptr_factory_.GetWeakPtr(), std::move(held)));
    return;
  }
  StartRequest(std::move(receiver), request_id, options, request,
               std::move(client), annotation, false);
}

void URLLoaderFactory::ResumeColdRequest(std::unique_ptr<ColdRequest> held,
                                         bool fail_open) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_GT(cold_pending_, 0u);
  --cold_pending_;
  if (target_.is_connected()) {
    StartRequest(std::move(held->receiver), held->request_id, held->options,
                 held->request, std::move(held->client), held->annotation,
                 fail_open);
  }
  // This can delete the factory. The held pipes are dropped on cancellation.
  MaybeDeleteSelf();
}

void URLLoaderFactory::StartRequest(
    mojo::PendingReceiver<network::mojom::URLLoader> receiver,
    int32_t request_id,
    uint32_t options,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    const net::MutableNetworkTrafficAnnotationTag& annotation,
    bool fail_open) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto pass_through = [&] {
    target_->CreateLoaderAndStart(std::move(receiver), request_id, options,
                                  request, std::move(client), annotation);
  };

  if ((request.request_initiator &&
       request.request_initiator->scheme() == "chrome-extension") ||
      fail_open || !context_.matcher->IsActiveFor(context_.top_host) ||
      !request.url.SchemeIsHTTPOrHTTPS() ||
      request.destination == RequestDestination::kDocument) {
    pass_through();
    return;
  }
  const OpenRequestType type = RequestTypeOf(request);
  GURL other_initiator_url;
  const auto& source = SourceOf(request, context_, other_initiator_url);
  auto result =
      context_.matcher->Check(request.url, source, type, kMatchCapBytes);
  if (result.matched) {
    // §7.4 rule 2: block. The page, DevTools and CDP see
    // net::ERR_BLOCKED_BY_CLIENT.
    if (client) {
      mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
          ->OnComplete(BlockedStatus(type));
    }
    AddStop();
    return;
  }

  auto loader = std::make_unique<URLLoader>(
      this, std::move(receiver), request_id, options, std::move(client),
      annotation, type, source,
      context_.subframe_navigation ? ListCspOf(result) : std::string());
  URLLoader* raw = loader.get();
  loaders_.insert(std::move(loader));

  raw->StartTarget(request);
}

void URLLoaderFactory::Clone(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  receivers_.Add(this, std::move(receiver));
}

void URLLoaderFactory::AddStop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Frameless factories (shared and service workers) do not count (§7.5).
  if (!context_.main_frame_id) {
    return;
  }
  ++pending_blocked_;
  // At most one flush per 100 ms per factory.
  if (!flush_timer_.IsRunning()) {
    flush_timer_.Start(
        FROM_HERE, base::Milliseconds(100),
        base::BindOnce(&URLLoaderFactory::FlushStops, base::Unretained(this)));
  }
}

void URLLoaderFactory::FlushStops() {
  if (!pending_blocked_) {
    return;
  }
  // One task with the page and the count; the UI thread drops them when the
  // page is gone (§7.5).
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(&TabHelper::AddStopsForPage, context_.main_frame_id,
                     context_.page_source_id, pending_blocked_));
  pending_blocked_ = 0;
}

void URLLoaderFactory::RemoveLoader(URLLoader* loader) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = loaders_.find(loader);
  CHECK(it != loaders_.end());
  loaders_.erase(it);
  MaybeDeleteSelf();
}

void URLLoaderFactory::OnReceiverDisconnect() {
  MaybeDeleteSelf();
}

void URLLoaderFactory::OnTargetDisconnect() {
  // Nothing can be served any more; open loaders keep their own pipes.
  receivers_.Clear();
  MaybeDeleteSelf();
}

void URLLoaderFactory::MaybeDeleteSelf() {
  if (receivers_.empty() && loaders_.empty() && cold_pending_ == 0) {
    delete this;
  }
}

}  // namespace open_desktop::adblock
