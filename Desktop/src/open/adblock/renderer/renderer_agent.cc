// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "open/adblock/renderer/renderer_agent.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/timer/elapsed_timer.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/renderer/render_thread.h"
#include "gin/arguments.h"
#include "gin/converter.h"
#include "gin/function_template.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/adblock/renderer/isolated_world.h"
#include "open/adblock/renderer/page_script.h"
#include "third_party/blink/public/platform/scheduler/web_agent_group_scheduler.h"
#include "third_party/blink/public/platform/web_security_origin.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_frame.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "url/gurl.h"

namespace open_desktop::adblock {
namespace {

constexpr uint32_t kMaxGenericSheets = 64;
constexpr uint32_t kMaxTokens = 500;
// What the browser takes in one call, classes and ids together.
constexpr size_t kMaxTokenBytes = 256 * 1024;

struct CosmeticsPipe {
  CosmeticsPipe() {
    content::RenderThread::Get()->BindHostReceiver(
        remote.BindNewPipeAndPassReceiver());
  }
  mojo::Remote<mojom::AdBlockCosmetics> remote;
};

CosmeticsPipe& Pipe() {
  static base::NoDestructor<CosmeticsPipe> pipe;
  return *pipe;
}

// Avoid converting an unbounded JavaScript array before applying the cap.
// Stops at the first token over |bytes_left| and sets |count| to the number
// of tokens before it.
std::vector<std::string> ReadTokens(v8::Isolate* isolate,
                                    v8::Local<v8::Context> context,
                                    v8::Local<v8::Array> array,
                                    uint32_t& count,
                                    size_t& bytes_left) {
  std::vector<std::string> tokens;
  for (uint32_t i = 0; i < count; ++i) {
    v8::Local<v8::Value> value;
    if (!array->Get(context, i).ToLocal(&value) || !value->IsString() ||
        value.As<v8::String>()->Length() > 2048) {
      continue;
    }
    std::string token;
    if (gin::ConvertFromV8(isolate, value, &token) && !token.empty() &&
        token.size() <= 2048) {
      if (token.size() > bytes_left) {
        count = i;
        break;
      }
      bytes_left -= token.size();
      tokens.push_back(std::move(token));
    }
  }
  return tokens;
}

}  // namespace

RendererAgent::RendererAgent(content::RenderFrame* frame)
    : content::RenderFrameObserver(frame) {
  // Bind Pipe() lazily in DidCreateDocumentElement() for HTTP(S) documents
  // only, so chrome://, about:blank and other non-HTTP(S) frames never bind
  // a host cosmetics receiver.
}

RendererAgent::~RendererAgent() = default;

void RendererAgent::OnDestruct() {
  delete this;
}

void RendererAgent::DidCreateNewDocument() {
  ++document_epoch_;
  cosmetics_.reset();
  top_origin_ = url::Origin();
  generic_sheets_ = 0;
  generic_pending_ = 0;
  generic_limit_logged_ = false;
  document_queried_ = false;
  dom_content_loaded_ = false;
  observer_pending_ = false;
  observer_started_ = false;
  // Do not reset binding_context_: it follows WillReleaseScriptContext.
}

void RendererAgent::DidCreateDocumentElement() {
  if (document_queried_) {
    return;
  }
  document_queried_ = true;
  auto* frame = render_frame()->GetWebFrame();
  const GURL document_url = frame->GetDocument().Url();
  if (!document_url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  top_origin_ = frame->Top()->GetSecurityOrigin();
  auto& pipe = Pipe();
  pipe.remote->GetDocumentCosmetics(
      document_url, top_origin_,
      base::BindOnce(&RendererAgent::ApplyCosmetics,
                     weak_ptr_factory_.GetWeakPtr(), document_epoch_));
}

void RendererAgent::ApplyCosmetics(
    uint64_t epoch,
    mojom::AdBlockDocumentCosmeticsPtr cosmetics) {
  if (epoch != document_epoch_ || !cosmetics) {
    return;
  }
  cosmetics_ = std::move(cosmetics);
  InsertSelectors(cosmetics_->hide_selectors, /*initial=*/true);
  if (cosmetics_->generichide) {
    return;
  }
  // Apply specific CSS on receipt. Generic filtering waits for DCL,
  // including world creation, native binding and the existing-token scan.
  QueueObserverAfterDOMContentLoaded();
}

void RendererAgent::DidDispatchDOMContentLoadedEvent() {
  dom_content_loaded_ = true;
  QueueObserverAfterDOMContentLoaded();
}

void RendererAgent::QueueObserverAfterDOMContentLoaded() {
  if (!dom_content_loaded_ || observer_pending_ || observer_started_ ||
      !cosmetics_ || cosmetics_->generichide) {
    return;
  }
  observer_pending_ = true;
  // Blink also dispatches its DCL callback inside ScriptForbiddenScope.
  // Use the first main-thread idle task after the event, rather than delaying
  // parsing or load handlers. WeakPtr/epoch reject detachment or navigation.
  render_frame()->GetWebFrame()->PostIdleTask(
      FROM_HERE,
      base::BindOnce(&RendererAgent::StartObserver,
                     weak_ptr_factory_.GetWeakPtr(), document_epoch_));
}

void RendererAgent::StartObserver(uint64_t document_epoch,
                                  base::TimeTicks /*deadline*/) {
  if (document_epoch != document_epoch_) {
    return;
  }
  observer_pending_ = false;
  if (!dom_content_loaded_ || observer_started_ || !cosmetics_ ||
      cosmetics_->generichide) {
    return;
  }
  auto* frame = render_frame()->GetWebFrame();
  auto* isolate = frame->GetAgentGroupScheduler()->Isolate();
  v8::Isolate::Scope isolate_scope(isolate);
  v8::HandleScope scope(isolate);
  const auto alive = weak_ptr_factory_.GetWeakPtr();
  v8::Local<v8::Context> context;
  {
    context = frame->GetScriptContextFromWorldId(isolate, kAdBlockWorldId);
    if (context.IsEmpty()) {
      // The Blink getter can return an empty context. Enter the normal world
      // creation path. Install the binding below before running the observer.
      frame->ExecuteScriptInIsolatedWorld(
          kAdBlockWorldId,
          blink::WebScriptSource(blink::WebString::FromUtf8("void 0")),
          blink::BackForwardCacheAware::kAllow);
      if (!alive || document_epoch != document_epoch_) {
        return;
      }
      context = frame->GetScriptContextFromWorldId(isolate, kAdBlockWorldId);
    }
  }
  if (context.IsEmpty()) {
    return;
  }
  InstallBinding(context, "idle");
  if (!binding_installed_) {
    return;
  }
  observer_started_ = true;
  VLOG(1) << "AdBlock: observer started document=" << document_epoch_
          << " frame=" << frame->GetLocalFrameToken().ToString()
          << " world=" << frame->GetScriptContextWorldId(context);
  frame->ExecuteScriptInIsolatedWorld(
      kAdBlockWorldId,
      blink::WebScriptSource(
          blink::WebString::FromUtf8(AdBlockClassIdObserverScript())),
      blink::BackForwardCacheAware::kAllow);
}

void RendererAgent::WillReleaseScriptContext(v8::Local<v8::Context> context,
                                             int32_t world_id) {
  if (world_id == kAdBlockWorldId && binding_installed_ &&
      binding_context_.Get(v8::Isolate::GetCurrent()) == context) {
    binding_context_.Reset();
    binding_installed_ = false;
  }
}

void RendererAgent::InstallBinding(v8::Local<v8::Context> context,
                                   const char* reason) {
  if (binding_installed_ || context.IsEmpty()) {
    return;
  }
  auto* isolate = v8::Isolate::GetCurrent();
  v8::Context::Scope scope(context);
  auto binding = v8::Object::New(isolate);
  v8::Local<v8::Function> exceptions;
  v8::Local<v8::Function> report;
  if (!gin::CreateFunctionTemplate(
           isolate,
           base::BindRepeating(
               [](base::WeakPtr<RendererAgent> agent, gin::Arguments* args) {
                 if (agent) {
                   agent->Exceptions(args);
                 } else {
                   args->Return(std::vector<std::string>());
                 }
               },
               weak_ptr_factory_.GetWeakPtr()))
           ->GetFunction(context)
           .ToLocal(&exceptions) ||
      !gin::CreateFunctionTemplate(
           isolate,
           base::BindRepeating(
               [](base::WeakPtr<RendererAgent> agent, gin::Arguments* args) {
                 if (agent) {
                   agent->Report(args);
                 } else {
                   args->Return(-1);
                 }
               },
               weak_ptr_factory_.GetWeakPtr()))
           ->GetFunction(context)
           .ToLocal(&report) ||
      !binding
           ->CreateDataProperty(context, gin::StringToV8(isolate, "exceptions"),
                                exceptions)
           .FromMaybe(false) ||
      !binding
           ->CreateDataProperty(context, gin::StringToV8(isolate, "report"),
                                report)
           .FromMaybe(false) ||
      !context->Global()
           ->CreateDataProperty(
               context, gin::StringToV8(isolate, "__openAdBlock"), binding)
           .FromMaybe(false)) {
    return;
  }
  binding_context_.Reset(isolate, context);
  binding_installed_ = true;
  VLOG(1) << "AdBlock: binding installed (" << reason
          << ") document=" << document_epoch_ << " frame="
          << render_frame()->GetWebFrame()->GetLocalFrameToken().ToString()
          << " world="
          << render_frame()->GetWebFrame()->GetScriptContextWorldId(context);
}

void RendererAgent::Exceptions(gin::Arguments* args) {
  if (!cosmetics_) {
    args->Return(std::vector<std::string>());
    return;
  }
  args->Return(cosmetics_->exceptions);
}

void RendererAgent::Report(gin::Arguments* args) {
  if (!cosmetics_ || cosmetics_->generichide || !observer_started_ ||
      !Pipe().remote.is_connected()) {
    args->Return(-1);
    return;
  }
  if (generic_sheets_ >= kMaxGenericSheets) {
    if (!std::exchange(generic_limit_logged_, true)) {
      VLOG(1) << "AdBlock: generic sheet limit document=" << document_epoch_;
    }
    args->Return(-1);
    return;
  }
  if (generic_sheets_ + generic_pending_ >= kMaxGenericSheets) {
    // Reserve one possible sheet per in-flight call. Retry these unsent
    // tokens after replies arrive; empty replies consume no sheet budget.
    args->Return(0);
    return;
  }
  v8::Local<v8::Value> class_value;
  v8::Local<v8::Value> id_value;
  if (!args->GetNext(&class_value) || !class_value->IsArray() ||
      !args->GetNext(&id_value) || !id_value->IsArray()) {
    args->Return(-1);
    return;
  }
  const auto class_array = class_value.As<v8::Array>();
  const auto id_array = id_value.As<v8::Array>();
  auto context = args->isolate()->GetCurrentContext();
  const uint32_t all_classes = std::min(class_array->Length(), kMaxTokens);
  uint32_t class_count = all_classes;
  uint32_t id_count = std::min(id_array->Length(), kMaxTokens - class_count);
  size_t bytes_left = kMaxTokenBytes;
  // Array getters can execute script and detach the frame. Do not read
  // another member after either conversion unless this document survived.
  const auto alive = weak_ptr_factory_.GetWeakPtr();
  const auto epoch = document_epoch_;
  auto classes = ReadTokens(args->isolate(), context, class_array, class_count,
                            bytes_left);
  if (!alive || epoch != document_epoch_) {
    args->Return(-1);
    return;
  }
  if (class_count < all_classes) {
    id_count = 0;  // Classes go first; the script counts on it.
  }
  auto ids =
      ReadTokens(args->isolate(), context, id_array, id_count, bytes_left);
  if (!alive || epoch != document_epoch_) {
    args->Return(-1);
    return;
  }
  if (classes.empty() && ids.empty()) {
    VLOG(1) << "AdBlock: report empty after token filter classes="
            << class_count << " ids=" << id_count;
    args->Return(static_cast<int>(class_count + id_count));
    return;
  }
  // A getter can also report recursively and reserve the remaining slots.
  if (generic_sheets_ + generic_pending_ >= kMaxGenericSheets) {
    args->Return(generic_sheets_ >= kMaxGenericSheets ? -1 : 0);
    return;
  }
  ++generic_pending_;
  VLOG(1) << "AdBlock: report send document=" << document_epoch_
          << " classes=" << classes.size() << " ids=" << ids.size()
          << " pending=" << generic_pending_;
  Pipe().remote->GetGenericSelectors(
      top_origin_, classes, ids, cosmetics_->exceptions,
      base::BindOnce(&RendererAgent::OnGenericSelectors,
                     weak_ptr_factory_.GetWeakPtr(), document_epoch_));
  args->Return(static_cast<int>(class_count + id_count));
}

void RendererAgent::OnGenericSelectors(
    uint64_t document_epoch,
    const std::vector<std::string>& selectors) {
  if (document_epoch == document_epoch_ && cosmetics_ &&
      !cosmetics_->generichide) {
    --generic_pending_;
    if (!selectors.empty()) {
      ++generic_sheets_;
      if (generic_sheets_ == kMaxGenericSheets) {
        generic_limit_logged_ = true;
        VLOG(1) << "AdBlock: generic sheet limit document=" << document_epoch_;
      }
    }
    InsertSelectors(selectors, /*initial=*/false);
  }
}

void RendererAgent::InsertSelectors(const std::vector<std::string>& selectors,
                                    bool initial) {
  if (selectors.empty()) {
    return;
  }
  constexpr char kHideDeclaration[] = "{display:none!important}\n";
  // The shim rejects empty selectors. Its 256 KiB selector-byte cap
  // therefore bounds initial CSS by 256 KiB * 26 = 6,815,744 bytes.
  // A generic sheet is at most 500 * (2048 + 25) = 1,036,500 bytes.
  // Reserve exactly once; both bounds are far below PA's allocation limit.
  size_t css_bytes = 0;
  for (const auto& selector : selectors) {
    css_bytes += selector.size() + sizeof(kHideDeclaration) - 1;
  }
  std::string css;
  css.reserve(css_bytes);
  for (const auto& selector : selectors) {
    css.append(selector);
    css.append(kHideDeclaration);
  }
  const base::ElapsedTimer timer;
  {
    render_frame()->GetWebFrame()->GetDocument().InsertStyleSheet(
        blink::WebString::FromUtf8(css), nullptr, blink::WebCssOrigin::kUser,
        blink::BackForwardCacheAware::kAllow);
  }
  const auto insertion_time = timer.Elapsed();
  VLOG(1) << "AdBlock: InsertStyleSheet document=" << document_epoch_
          << " frame="
          << render_frame()->GetWebFrame()->GetLocalFrameToken().ToString()
          << " initial=" << initial << " selectors=" << selectors.size()
          << " bytes=" << css.size()
          << " us=" << insertion_time.InMicrosecondsF();
}

}  // namespace open_desktop::adblock
