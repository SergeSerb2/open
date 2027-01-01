// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef OPEN_ADBLOCK_URL_LOADER_FACTORY_H_
#define OPEN_ADBLOCK_URL_LOADER_FACTORY_H_

#include <memory>
#include <set>
#include <string>

#include "base/containers/unique_ptr_adapters.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "content/public/browser/global_routing_id.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/adblock/matcher.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace open_desktop::adblock {

class URLLoader;

// Context of one wrapped factory, captured on the UI thread (adblock-fork
// §7.2) and immutable afterwards.
struct AdBlockFactoryContext {
  AdBlockFactoryContext();
  AdBlockFactoryContext(AdBlockFactoryContext&&);
  AdBlockFactoryContext& operator=(AdBlockFactoryContext&&);
  ~AdBlockFactoryContext();

  scoped_refptr<Matcher> matcher;
  url::Origin initiator;
  // The party source of |initiator|, parsed once per factory. Requests whose
  // own initiator names no site use it too. Empty: every request is a third
  // party.
  GURL initiator_url;
  // The top frame's host (§7.2's top site). The full host, not only its
  // registrable domain, so an exclusion of a subdomain matches (§6.7).
  std::string top_host;
  bool subframe_navigation = false;
  // The page that counts this factory's stops: its outermost main frame and
  // the source id it has there. A frame can hold several pages in turn.
  // Frameless factories (shared and service workers) do not count (§7.5).
  content::GlobalRenderFrameHostId main_frame_id;
  ukm::SourceId page_source_id = ukm::kInvalidSourceId;
};

// The proxy of one URLLoaderFactory (§7.4, §7.5). Lives on the matcher
// sequence, owns its loaders, and deletes itself when its receivers are gone
// (or the target is) and no loader is left.
class URLLoaderFactory : public network::mojom::URLLoaderFactory {
 public:
  // Matcher sequence.
  static void Bind(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> target,
      AdBlockFactoryContext context);

  URLLoaderFactory(const URLLoaderFactory&) = delete;
  URLLoaderFactory& operator=(const URLLoaderFactory&) = delete;

  // network::mojom::URLLoaderFactory:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> receiver,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& annotation) override;
  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
      override;

  // For its loaders.
  const AdBlockFactoryContext& context() const { return context_; }
  network::mojom::URLLoaderFactory* target() { return target_.get(); }
  void AddStop();
  // Destroys |loader|; it must not be used afterwards.
  void RemoveLoader(URLLoader* loader);

 private:
  URLLoaderFactory(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> target,
      AdBlockFactoryContext context);
  ~URLLoaderFactory() override;

  void OnReceiverDisconnect();
  void OnTargetDisconnect();
  void MaybeDeleteSelf();
  void FlushStops();
  struct ColdRequest;
  void ResumeColdRequest(std::unique_ptr<ColdRequest> request, bool fail_open);
  void StartRequest(mojo::PendingReceiver<network::mojom::URLLoader> receiver,
                    int32_t request_id,
                    uint32_t options,
                    const network::ResourceRequest& request,
                    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
                    const net::MutableNetworkTrafficAnnotationTag& annotation,
                    bool fail_open);
  SEQUENCE_CHECKER(sequence_checker_);
  mojo::ReceiverSet<network::mojom::URLLoaderFactory> receivers_;
  mojo::Remote<network::mojom::URLLoaderFactory> target_;
  const AdBlockFactoryContext context_;
  std::set<std::unique_ptr<URLLoader>, base::UniquePtrComparator> loaders_;
  int pending_blocked_ = 0;
  // Runs only while counts wait (no timer while idle).
  base::OneShotTimer flush_timer_;
  size_t cold_pending_ = 0;
  base::WeakPtrFactory<URLLoaderFactory> weak_ptr_factory_{this};
};

}  // namespace open_desktop::adblock

#endif  // OPEN_ADBLOCK_URL_LOADER_FACTORY_H_
