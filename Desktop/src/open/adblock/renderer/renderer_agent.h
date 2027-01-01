// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef OPEN_ADBLOCK_RENDERER_RENDERER_AGENT_H_
#define OPEN_ADBLOCK_RENDERER_RENDERER_AGENT_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "content/public/renderer/render_frame_observer.h"
#include "open/adblock/mojom/adblock.mojom.h"
#include "url/origin.h"
#include "v8/include/v8.h"

namespace gin {
class Arguments;
}

namespace open_desktop::adblock {

// Self-owned by the RenderFrame. Replies are scoped to a document epoch.
class RendererAgent final : public content::RenderFrameObserver {
 public:
  explicit RendererAgent(content::RenderFrame* frame);
  ~RendererAgent() override;

  void DidCreateNewDocument() override;
  void DidCreateDocumentElement() override;
  void DidDispatchDOMContentLoadedEvent() override;
  void WillReleaseScriptContext(v8::Local<v8::Context> context,
                                int32_t world_id) override;
  void OnDestruct() override;

 private:
  void QueueObserverAfterDOMContentLoaded();
  void StartObserver(uint64_t document_epoch, base::TimeTicks deadline);
  void InstallBinding(v8::Local<v8::Context> context, const char* reason);
  void Exceptions(gin::Arguments* args);
  void Report(gin::Arguments* args);
  void ApplyCosmetics(uint64_t epoch,
                      mojom::AdBlockDocumentCosmeticsPtr cosmetics);
  void OnGenericSelectors(uint64_t document_epoch,
                          const std::vector<std::string>& selectors);
  void InsertSelectors(const std::vector<std::string>& selectors, bool initial);

  mojom::AdBlockDocumentCosmeticsPtr cosmetics_;
  url::Origin top_origin_;
  uint64_t document_epoch_ = 0;
  uint32_t generic_sheets_ = 0;
  uint32_t generic_pending_ = 0;
  bool document_queried_ = false;
  bool dom_content_loaded_ = false;
  bool observer_pending_ = false;
  bool observer_started_ = false;
  bool binding_installed_ = false;
  bool generic_limit_logged_ = false;
  v8::Global<v8::Context> binding_context_;
  // Survives new documents if Blink retains the context. Callbacks always
  // read cosmetics_ lazily, and async replies carry document_epoch_.
  base::WeakPtrFactory<RendererAgent> weak_ptr_factory_{this};
};

}  // namespace open_desktop::adblock

#endif  // OPEN_ADBLOCK_RENDERER_RENDERER_AGENT_H_
