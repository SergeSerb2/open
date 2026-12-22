#include "open/translate/engine_host.h"

#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/grit/open_translate_engine_resources.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "open/translate/config.h"
#include "open/translate/engine_ui.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/resource/resource_bundle.h"
#include "url/gurl.h"

namespace open_desktop::translate {
namespace {

constexpr base::TimeDelta kIdleTeardownDelay = base::Seconds(60);

bool IsValidPairCode(const std::string& pair) {
  if (pair.size() != 4) {
    return false;
  }
  for (char c : pair) {
    if (!base::IsAsciiLower(c)) {
      return false;
    }
  }
  return true;
}

mojom::TranslateBatchResultPtr MakeCancelledResult() {
  return mojom::TranslateBatchResult::New(/*ok=*/false, /*cancelled=*/true,
                                          std::vector<std::string>(),
                                          std::string());
}

mojom::TranslateBatchResultPtr MakeErrorResult(std::string message) {
  return mojom::TranslateBatchResult::New(/*ok=*/false, /*cancelled=*/false,
                                          std::vector<std::string>(),
                                          std::move(message));
}

}  // namespace

void RegisterEngineBackend() {
  TranslateEngineUI::SetEnabledCheck(&IsFeatureAvailable);
  SetEngineBackendFactory(&TranslateEngineHost::Create);
}

// static
std::unique_ptr<EngineBackend> TranslateEngineHost::Create(Profile* profile) {
  return std::make_unique<TranslateEngineHost>(profile);
}

TranslateEngineHost::PendingRequest::PendingRequest() = default;
TranslateEngineHost::PendingRequest::PendingRequest(PendingRequest&&) = default;
TranslateEngineHost::PendingRequest&
TranslateEngineHost::PendingRequest::operator=(PendingRequest&&) = default;
TranslateEngineHost::PendingRequest::~PendingRequest() = default;

TranslateEngineHost::TranslateEngineHost(Profile* profile)
    : profile_(profile) {}

TranslateEngineHost::~TranslateEngineHost() {
  TeardownNow();
}

uint64_t TranslateEngineHost::TranslateBatch(
    std::vector<std::string> legs,
    std::vector<std::string> pieces,
    bool html_mode,
    base::OnceCallback<void(mojom::TranslateBatchResultPtr)> callback) {
  const uint64_t id = next_request_id_++;
  if (!IsFeatureAvailable()) {
    std::move(callback).Run(MakeErrorResult("Translation is not configured."));
    return id;
  }

  idle_timer_.Stop();
  EnsureWebContents();

  PendingRequest req;
  req.request_id = id;
  req.legs = std::move(legs);
  req.pieces = std::move(pieces);
  req.html_mode = html_mode;
  req.callback = std::move(callback);

  if (engine_remote_.is_bound() && engine_remote_.is_connected()) {
    DispatchToEngine(std::move(req));
  } else {
    pending_.push_back(std::move(req));
  }
  return id;
}

void TranslateEngineHost::CancelRequest(uint64_t request_id) {
  for (auto it = pending_.begin(); it != pending_.end(); ++it) {
    if (it->request_id == request_id) {
      auto cb = std::move(it->callback);
      pending_.erase(it);
      if (cb) {
        std::move(cb).Run(MakeCancelledResult());
      }
      ArmIdleTimerIfQuiet();
      return;
    }
  }

  auto it = in_flight_.find(request_id);
  if (it != in_flight_.end()) {
    auto cb = std::move(it->second);
    in_flight_.erase(it);
    if (engine_remote_.is_bound() && engine_remote_.is_connected()) {
      engine_remote_->Cancel(request_id);
    }
    if (cb) {
      std::move(cb).Run(MakeCancelledResult());
    }
    ArmIdleTimerIfQuiet();
  }
}

void TranslateEngineHost::CancelAll() {
  auto queued = std::move(pending_);
  pending_.clear();
  for (auto& req : queued) {
    if (req.callback) {
      std::move(req.callback).Run(MakeCancelledResult());
    }
  }

  auto active = std::move(in_flight_);
  in_flight_.clear();
  if (engine_remote_.is_bound() && engine_remote_.is_connected()) {
    engine_remote_->CancelAll();
  }
  for (auto& [_, cb] : active) {
    if (cb) {
      std::move(cb).Run(MakeCancelledResult());
    }
  }
  ArmIdleTimerIfQuiet();
}

void TranslateEngineHost::TeardownNow() {
  idle_timer_.Stop();
  CancelAll();
  if (engine_remote_.is_bound() && engine_remote_.is_connected()) {
    engine_remote_->Unload();
  }
  DestroyWebContents();
}

void TranslateEngineHost::Ready(
    mojo::PendingRemote<mojom::TranslateEngine> engine) {
  engine_remote_.reset();
  engine_remote_.Bind(std::move(engine));
  engine_remote_.set_disconnect_handler(base::BindOnce(
      &TranslateEngineHost::OnEngineDisconnected, weak_factory_.GetWeakPtr()));
  engine_remote_->Configure(AllowDualModelsInWorker());
  FlushPending();
}

void TranslateEngineHost::FetchWasm(FetchWasmCallback callback) {
  const std::string_view raw =
      ui::ResourceBundle::GetSharedInstance().GetRawDataResource(
          IDR_OPEN_TRANSLATE_ENGINE_VENDOR_BERGAMOT_TRANSLATOR_WORKER_WASM);
  if (raw.empty()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  mojo_base::BigBuffer buffer(base::as_byte_span(raw));
  std::move(callback).Run(std::move(buffer));
}

void TranslateEngineHost::FetchModelFiles(const std::string& pair,
                                          FetchModelFilesCallback callback) {
  if (!IsValidPairCode(pair)) {
    std::move(callback).Run(nullptr);
    return;
  }
  auto* store = GetModelBackend(profile_);
  if (!store) {
    std::move(callback).Run(nullptr);
    return;
  }
  store->ReadInstalledModel(pair, std::move(callback));
}

void TranslateEngineHost::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus) {
  FailAllInFlight("Translation engine stopped unexpectedly.");
  DestroyWebContents();
}

void TranslateEngineHost::EnsureWebContents() {
  if (web_contents_) {
    return;
  }
  content::WebContents::CreateParams params(profile_);
  params.initially_hidden = true;
  web_contents_ = content::WebContents::Create(params);
  Observe(web_contents_.get());
  TranslateEngineUI::AttachHost(web_contents_.get(), this);

  content::NavigationController::LoadURLParams load_params(
      GURL(kTranslateEngineUrl));
  load_params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  web_contents_->GetController().LoadURLWithParams(load_params);
}

void TranslateEngineHost::FlushPending() {
  while (!pending_.empty() && engine_remote_.is_bound() &&
         engine_remote_.is_connected()) {
    PendingRequest req = std::move(pending_.front());
    pending_.pop_front();
    DispatchToEngine(std::move(req));
  }
  ArmIdleTimerIfQuiet();
}

void TranslateEngineHost::DispatchToEngine(PendingRequest req) {
  const uint64_t id = req.request_id;
  in_flight_.emplace(id, std::move(req.callback));
  engine_remote_->TranslateBatch(
      id, std::move(req.legs), std::move(req.pieces), req.html_mode,
      base::BindOnce(&TranslateEngineHost::OnBatchFinished,
                     weak_factory_.GetWeakPtr(), id));
}

void TranslateEngineHost::OnBatchFinished(
    uint64_t request_id,
    mojom::TranslateBatchResultPtr result) {
  auto it = in_flight_.find(request_id);
  if (it == in_flight_.end()) {
    return;
  }
  auto cb = std::move(it->second);
  in_flight_.erase(it);
  if (cb) {
    std::move(cb).Run(std::move(result));
  }
  ArmIdleTimerIfQuiet();
}

void TranslateEngineHost::OnEngineDisconnected() {
  FailAllInFlight("Translation engine disconnected.");
  DestroyWebContents();
}

void TranslateEngineHost::FailAllInFlight(const std::string& error) {
  auto queued = std::move(pending_);
  pending_.clear();
  for (auto& req : queued) {
    if (req.callback) {
      std::move(req.callback).Run(MakeErrorResult(error));
    }
  }
  auto active = std::move(in_flight_);
  in_flight_.clear();
  for (auto& [_, cb] : active) {
    if (cb) {
      std::move(cb).Run(MakeErrorResult(error));
    }
  }
}

void TranslateEngineHost::ArmIdleTimerIfQuiet() {
  if (!web_contents_) {
    return;
  }
  if (in_flight_.empty() && pending_.empty()) {
    idle_timer_.Start(FROM_HERE, kIdleTeardownDelay,
                      base::BindOnce(&TranslateEngineHost::OnIdleTimeout,
                                     weak_factory_.GetWeakPtr()));
  }
}

void TranslateEngineHost::OnIdleTimeout() {
  if (!in_flight_.empty() || !pending_.empty()) {
    return;
  }
  if (engine_remote_.is_bound() && engine_remote_.is_connected()) {
    engine_remote_->Unload();
  }
  DestroyWebContents();
}

void TranslateEngineHost::DestroyWebContents() {
  idle_timer_.Stop();
  engine_remote_.reset();
  if (web_contents_) {
    TranslateEngineUI::DetachHost(web_contents_.get());
    Observe(nullptr);
    web_contents_.reset();
  }
}

}  // namespace open_desktop::translate
