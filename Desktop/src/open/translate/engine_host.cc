#include "open/translate/engine_host.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/grit/open_translate_engine_resources.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/result_codes.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "open/automation/server.h"
#include "open/translate/config.h"
#include "open/translate/engine_ui.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/resource/resource_bundle.h"
#include "url/gurl.h"

namespace open_desktop::translate {
namespace {

constexpr base::TimeDelta kIdleTeardownDelay = base::Seconds(60);

// Justified by real-paragraph (300-600 char) measurements on Chrome 160
// sandboxed WASM+SIMD with a 1,500-char batch cap:
// - Cold WASM init takes 17-38 ms (WebUI launch ~300 ms); 10 s covers >10x
//   slower hardware before treating an unresponsive engine page as crashed.
// - Model load from disk takes 128-330 ms on M5; model disk reads are timed
//   separately (15 s I/O cap) and each loaded leg adds 10 s WASM init budget
//   (+ 5 s on cold WASM init) outside the batch compute budget.
// - Translation speed on real 300-600 char paragraphs on M5 is ~1,840-1,890
//   chars/s per leg (6x SIGSTOP/SIGCONT throttle: 238 chars/s direct, 112
//   chars/s 2-leg pivot). Assuming a computer 10x slower than M5 with 1.5x
//   headroom gives 120 chars/s per leg plus a 5 s fixed batch floor:
//   ~18 s for a 1,500-char direct batch and ~30 s for a 2-leg English pivot,
//   counted strictly from when the engine starts that batch (never while
//   queued behind another tab).
constexpr base::TimeDelta kEngineReadyTimeout = base::Seconds(10);
constexpr base::TimeDelta kModelLoadTimeout = base::Seconds(15);
constexpr base::TimeDelta kWasmInitAllowance = base::Seconds(5);
constexpr base::TimeDelta kModelInitAllowance = base::Seconds(10);
constexpr base::TimeDelta kBatchBaseFloor = base::Seconds(5);
constexpr double kSlowDeviceCharsPerSecPerLeg = 120.0;

size_t CountUtf8Chars(std::string_view text) {
  size_t count = 0;
  for (unsigned char ch : text) {
    if ((ch & 0xC0) != 0x80) {
      ++count;
    }
  }
  return count;
}

base::TimeDelta ComputeBatchBudget(const std::vector<std::string>& legs,
                                   const std::vector<std::string>& pieces) {
  size_t total_chars = 0;
  for (const std::string& piece : pieces) {
    total_chars += CountUtf8Chars(piece);
  }
  const size_t leg_count = std::max<size_t>(1, legs.size());
  const double compute_seconds =
      (static_cast<double>(total_chars) * static_cast<double>(leg_count)) /
      kSlowDeviceCharsPerSecPerLeg;
  return kBatchBaseFloor +
         base::Seconds(static_cast<int64_t>(std::ceil(compute_seconds)));
}

struct EngineContentsLock : public base::SupportsUserData::Data {
  bool initial_navigation_consumed = false;
  inline static int key = 0;
};

class EngineNavigationThrottle : public content::NavigationThrottle {
 public:
  explicit EngineNavigationThrottle(
      content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}

  ThrottleCheckResult WillStartRequest() override { return Check(false); }
  ThrottleCheckResult WillRedirectRequest() override { return Check(true); }
  ThrottleCheckResult WillCommitWithoutUrlLoader() override {
    return Check(false);
  }
  const char* GetNameForLogging() override {
    return "OpenTranslateEngineLockThrottle";
  }

 private:
  ThrottleCheckResult Check(bool is_redirect) {
    auto* handle = navigation_handle();
    auto* contents = handle->GetWebContents();
    auto* lock = contents ? static_cast<EngineContentsLock*>(
                                contents->GetUserData(&EngineContentsLock::key))
                          : nullptr;
    if (!lock) {
      return PROCEED;
    }
    if (is_redirect || !handle->IsInPrimaryMainFrame() ||
        handle->IsRendererInitiated() || handle->IsSameDocument() ||
        handle->GetURL() != GURL(kTranslateEngineUrl)) {
      return CANCEL_AND_IGNORE;
    }
    if (lock->initial_navigation_consumed) {
      return CANCEL_AND_IGNORE;
    }
    lock->initial_navigation_consumed = true;
    return PROCEED;
  }
};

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

// static
void TranslateEngineHost::MaybeAddNavigationThrottle(
    content::NavigationThrottleRegistry& registry) {
  auto* contents = registry.GetNavigationHandle().GetWebContents();
  if (!contents || !contents->GetUserData(&EngineContentsLock::key)) {
    return;
  }
  registry.AddThrottle(std::make_unique<EngineNavigationThrottle>(registry));
}

void TranslateEngineHost::SilentDialogManager::RunJavaScriptDialog(
    content::WebContents*,
    content::RenderFrameHost*,
    content::JavaScriptDialogType,
    const std::u16string&,
    const std::u16string&,
    DialogClosedCallback callback,
    bool* did_suppress_message) {
  if (did_suppress_message) {
    *did_suppress_message = true;
  }
  std::move(callback).Run(/*success=*/false, std::u16string());
}

void TranslateEngineHost::SilentDialogManager::RunBeforeUnloadDialog(
    content::WebContents*,
    content::RenderFrameHost*,
    bool,
    DialogClosedCallback callback) {
  std::move(callback).Run(/*success=*/true, std::u16string());
}

void TranslateEngineHost::SilentDialogManager::CancelDialogs(
    content::WebContents*,
    bool) {}

TranslateEngineHost::PendingRequest::PendingRequest() = default;
TranslateEngineHost::PendingRequest::PendingRequest(PendingRequest&&) = default;
TranslateEngineHost::PendingRequest&
TranslateEngineHost::PendingRequest::operator=(PendingRequest&&) = default;
TranslateEngineHost::PendingRequest::~PendingRequest() = default;

TranslateEngineHost::TranslateEngineHost(Profile* profile)
    : profile_(profile) {
  if (profile_) {
    profile_observation_.Observe(profile_);
  }
}

TranslateEngineHost::~TranslateEngineHost() {
  profile_shutting_down_ = true;
  profile_observation_.Reset();
  TeardownNow();
}

void TranslateEngineHost::OnProfileWillBeDestroyed(Profile* profile) {
  if (profile != profile_) {
    return;
  }
  profile_shutting_down_ = true;
  profile_observation_.Reset();
  TeardownNow();
  profile_ = nullptr;
}

uint64_t TranslateEngineHost::TranslateBatch(
    std::vector<std::string> legs,
    std::vector<std::string> pieces,
    bool html_mode,
    base::OnceCallback<void(mojom::TranslateBatchResultPtr)> callback) {
  const uint64_t id = next_request_id_++;
  if (profile_shutting_down_ || !profile_ || !IsFeatureAvailable()) {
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

  pending_.push_back(std::move(req));
  MaybeDispatchNext();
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

  if (active_.has_value() && active_->request_id == request_id) {
    auto cb = std::move(active_->callback);
    active_.reset();
    StopBatchTimers();
    if (engine_remote_.is_bound() && engine_remote_.is_connected()) {
      engine_remote_->Cancel(request_id);
    }
    if (cb) {
      std::move(cb).Run(MakeCancelledResult());
    }
    MaybeDispatchNext();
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

  std::optional<PendingRequest> current = std::move(active_);
  active_.reset();
  StopBatchTimers();
  if (engine_remote_.is_bound() && engine_remote_.is_connected()) {
    engine_remote_->CancelAll();
  }
  if (current.has_value() && current->callback) {
    std::move(current->callback).Run(MakeCancelledResult());
  }
  ArmIdleTimerIfQuiet();
}

void TranslateEngineHost::TeardownNow() {
  idle_timer_.Stop();
  ready_timer_.Stop();
  StopBatchTimers();
  CancelAll();
  if (engine_remote_.is_bound() && engine_remote_.is_connected()) {
    engine_remote_->Unload();
  }
  DestroyWebContents();
}

bool TranslateEngineHost::SimulateCrashForTesting() {
  if (!open_desktop::automation::IsEnabled() || !web_contents_) {
    return false;
  }
  auto* frame = web_contents_->GetPrimaryMainFrame();
  auto* process = frame ? frame->GetProcess() : nullptr;
  if (!process) {
    return false;
  }
  // False while the process still starts: nothing was stopped.
  return process->Shutdown(content::RESULT_CODE_KILLED);
}

void TranslateEngineHost::Ready(
    mojo::PendingRemote<mojom::TranslateEngine> engine) {
  ready_timer_.Stop();
  engine_remote_.reset();
  engine_remote_.Bind(std::move(engine));
  engine_remote_.set_disconnect_handler(base::BindOnce(
      &TranslateEngineHost::OnEngineDisconnected, weak_factory_.GetWeakPtr()));
  engine_remote_->Configure(AllowDualModelsInWorker());
  MaybeDispatchNext();
}

void TranslateEngineHost::FetchWasm(FetchWasmCallback callback) {
  const std::string_view raw =
      ui::ResourceBundle::GetSharedInstance().GetRawDataResource(
          IDR_OPEN_TRANSLATE_ENGINE_VENDOR_BERGAMOT_TRANSLATOR_WORKER_WASM);
  if (raw.empty()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  if (active_.has_value()) {
    PauseComputeTimer();
    ResumeComputeTimer(kWasmInitAllowance);
  }
  mojo_base::BigBuffer buffer(base::as_byte_span(raw));
  std::move(callback).Run(std::move(buffer));
}

void TranslateEngineHost::FetchModelFiles(const std::string& pair,
                                          FetchModelFilesCallback callback) {
  if (profile_shutting_down_ || !profile_ || !IsValidPairCode(pair)) {
    std::move(callback).Run(nullptr);
    return;
  }
  auto* store = GetModelBackend(profile_);
  if (!store) {
    std::move(callback).Run(nullptr);
    return;
  }
  if (active_.has_value()) {
    ++active_model_fetches_;
    PauseComputeTimer();
    model_load_timer_.Start(FROM_HERE, kModelLoadTimeout,
                            base::BindOnce(&TranslateEngineHost::OnModelLoadTimeout,
                                           weak_factory_.GetWeakPtr()));
  }
  store->ReadInstalledModel(
      pair, base::BindOnce(&TranslateEngineHost::OnModelFilesRead,
                           weak_factory_.GetWeakPtr(), engine_generation_,
                           std::move(callback)));
}

void TranslateEngineHost::OnModelFilesRead(
    uint64_t generation,
    FetchModelFilesCallback callback,
    mojom::TranslateModelBuffersPtr buffers) {
  std::move(callback).Run(std::move(buffers));
  if (generation != engine_generation_) {
    return;
  }
  if (active_model_fetches_ > 0) {
    --active_model_fetches_;
  }
  if (active_model_fetches_ == 0) {
    model_load_timer_.Stop();
    ResumeComputeTimer(kModelInitAllowance);
  }
}

void TranslateEngineHost::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus) {
  HandleEngineFailure("Translation engine stopped unexpectedly.");
}

content::WebContents* TranslateEngineHost::OpenURLFromTab(
    content::WebContents*,
    const content::OpenURLParams&,
    base::OnceCallback<void(content::NavigationHandle&)>) {
  return nullptr;
}

bool TranslateEngineHost::ShouldAllowRendererInitiatedCrossProcessNavigation(
    bool) {
  return false;
}

bool TranslateEngineHost::IsWebContentsCreationOverridden(
    content::RenderFrameHost*,
    content::SiteInstance*,
    content::mojom::WindowContainerType,
    const GURL&,
    const std::string&,
    const GURL&) {
  return true;
}

content::WebContents* TranslateEngineHost::CreateCustomWebContents(
    content::RenderFrameHost*,
    content::SiteInstance*,
    bool,
    const GURL&,
    const std::string&,
    const GURL&,
    WindowOpenDisposition,
    const blink::mojom::WindowFeatures&,
    const content::StoragePartitionConfig&,
    content::SessionStorageNamespaceHandle*) {
  return nullptr;
}

content::WebContents* TranslateEngineHost::AddNewContents(
    content::WebContents*,
    std::unique_ptr<content::WebContents>,
    const GURL&,
    WindowOpenDisposition,
    const blink::mojom::WindowFeatures&,
    bool,
    bool* was_blocked) {
  if (was_blocked) {
    *was_blocked = true;
  }
  return nullptr;
}

void TranslateEngineHost::CanDownload(const GURL&,
                                      const std::string&,
                                      base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(false);
}

content::JavaScriptDialogManager*
TranslateEngineHost::GetJavaScriptDialogManager(content::WebContents*) {
  return &dialog_manager_;
}

void TranslateEngineHost::RunFileChooser(
    content::RenderFrameHost*,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams&) {
  if (listener) {
    listener->FileSelectionCanceled();
  }
}

void TranslateEngineHost::EnsureWebContents() {
  if (web_contents_ || profile_shutting_down_ || !profile_) {
    return;
  }
  content::WebContents::CreateParams params(profile_);
  params.initially_hidden = true;
  web_contents_ = content::WebContents::Create(params);
  web_contents_->SetDelegate(this);
  web_contents_->SetUserData(&EngineContentsLock::key,
                             std::make_unique<EngineContentsLock>());
  Observe(web_contents_.get());
  TranslateEngineUI::AttachHost(web_contents_.get(), this);

  content::NavigationController::LoadURLParams load_params{
      GURL(kTranslateEngineUrl)};
  load_params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  web_contents_->GetController().LoadURLWithParams(load_params);

  ready_timer_.Start(FROM_HERE, kEngineReadyTimeout,
                     base::BindOnce(&TranslateEngineHost::OnReadyTimeout,
                                    weak_factory_.GetWeakPtr()));
}

void TranslateEngineHost::MaybeDispatchNext() {
  if (active_.has_value() || pending_.empty() || !engine_remote_.is_bound() ||
      !engine_remote_.is_connected()) {
    ArmIdleTimerIfQuiet();
    return;
  }
  PendingRequest req = std::move(pending_.front());
  pending_.pop_front();
  DispatchToEngine(std::move(req));
}

void TranslateEngineHost::DispatchToEngine(PendingRequest req) {
  const uint64_t id = req.request_id;
  std::vector<std::string> legs = req.legs;
  std::vector<std::string> pieces = req.pieces;
  const bool html_mode = req.html_mode;
  const base::TimeDelta budget = ComputeBatchBudget(legs, pieces);
  active_ = std::move(req);
  active_model_fetches_ = 0;
  model_load_timer_.Stop();
  batch_remaining_budget_ = budget;
  ResumeComputeTimer(base::TimeDelta());
  engine_remote_->TranslateBatch(
      id, std::move(legs), std::move(pieces), html_mode,
      base::BindOnce(&TranslateEngineHost::OnBatchFinished,
                     weak_factory_.GetWeakPtr(), id));
}

void TranslateEngineHost::OnBatchFinished(
    uint64_t request_id,
    mojom::TranslateBatchResultPtr result) {
  if (!active_.has_value() || active_->request_id != request_id) {
    return;
  }
  auto cb = std::move(active_->callback);
  active_.reset();
  StopBatchTimers();
  if (cb) {
    std::move(cb).Run(std::move(result));
  }
  MaybeDispatchNext();
}

void TranslateEngineHost::OnReadyTimeout() {
  HandleEngineFailure("Translation engine did not become ready in time.");
}

void TranslateEngineHost::OnModelLoadTimeout() {
  HandleEngineFailure("Translation model load timed out.");
}

void TranslateEngineHost::OnBatchTimeout() {
  HandleEngineFailure("Translation engine timed out.");
}

void TranslateEngineHost::OnEngineDisconnected() {
  HandleEngineFailure("Translation engine disconnected.");
}

void TranslateEngineHost::HandleEngineFailure(const std::string& error) {
  DestroyWebContents();

  std::deque<PendingRequest> retry_queue;
  std::vector<base::OnceCallback<void(mojom::TranslateBatchResultPtr)>>
      terminal_failures;

  auto classify = [&](PendingRequest req) {
    if (!req.retried) {
      req.retried = true;
      retry_queue.push_back(std::move(req));
    } else if (req.callback) {
      terminal_failures.push_back(std::move(req.callback));
    }
  };

  if (active_.has_value()) {
    PendingRequest current = std::move(*active_);
    active_.reset();
    classify(std::move(current));
  }

  auto queued = std::move(pending_);
  pending_.clear();
  for (auto& req : queued) {
    classify(std::move(req));
  }

  auto self = weak_factory_.GetWeakPtr();
  for (auto& cb : terminal_failures) {
    std::move(cb).Run(MakeErrorResult(error));
    if (!self) {
      return;
    }
  }

  if (!retry_queue.empty() && !profile_shutting_down_ && profile_ &&
      IsFeatureAvailable()) {
    while (!retry_queue.empty()) {
      pending_.push_front(std::move(retry_queue.back()));
      retry_queue.pop_back();
    }
    EnsureWebContents();
  }
}

void TranslateEngineHost::PauseComputeTimer() {
  if (!batch_timer_.IsRunning()) {
    return;
  }
  const base::TimeDelta elapsed =
      base::TimeTicks::Now() - batch_timer_started_at_;
  if (elapsed < batch_timer_budget_) {
    batch_remaining_budget_ = batch_timer_budget_ - elapsed;
  } else {
    batch_remaining_budget_ = base::TimeDelta();
  }
  batch_timer_.Stop();
}

void TranslateEngineHost::ResumeComputeTimer(base::TimeDelta extra_allowance) {
  if (!active_.has_value() || active_model_fetches_ > 0) {
    return;
  }
  batch_remaining_budget_ += extra_allowance;
  batch_timer_budget_ = batch_remaining_budget_;
  batch_timer_started_at_ = base::TimeTicks::Now();
  batch_timer_.Start(FROM_HERE, batch_timer_budget_,
                     base::BindOnce(&TranslateEngineHost::OnBatchTimeout,
                                    weak_factory_.GetWeakPtr()));
}

void TranslateEngineHost::StopBatchTimers() {
  active_model_fetches_ = 0;
  model_load_timer_.Stop();
  batch_timer_.Stop();
  batch_timer_budget_ = base::TimeDelta();
  batch_remaining_budget_ = base::TimeDelta();
}

void TranslateEngineHost::ArmIdleTimerIfQuiet() {
  if (!web_contents_) {
    return;
  }
  if (!active_.has_value() && pending_.empty()) {
    idle_timer_.Start(FROM_HERE, kIdleTeardownDelay,
                      base::BindOnce(&TranslateEngineHost::OnIdleTimeout,
                                     weak_factory_.GetWeakPtr()));
  }
}

void TranslateEngineHost::OnIdleTimeout() {
  if (active_.has_value() || !pending_.empty()) {
    return;
  }
  if (engine_remote_.is_bound() && engine_remote_.is_connected()) {
    engine_remote_->Unload();
  }
  DestroyWebContents();
}

void TranslateEngineHost::DestroyWebContents() {
  ++engine_generation_;
  idle_timer_.Stop();
  ready_timer_.Stop();
  StopBatchTimers();
  engine_remote_.reset();
  if (web_contents_) {
    TranslateEngineUI::DetachHost(web_contents_.get());
    web_contents_->RemoveUserData(&EngineContentsLock::key);
    web_contents_->SetDelegate(nullptr);
    Observe(nullptr);
    web_contents_.reset();
  }
}

}  // namespace open_desktop::translate
