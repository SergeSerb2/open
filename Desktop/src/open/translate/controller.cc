#include "open/translate/controller.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/supports_user_data.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "components/translate/content/browser/content_translate_driver.h"
#include "components/translate/core/common/language_detection_details.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "open/translate/config.h"
#include "open/translate/prefs.h"
#include "url/gurl.h"

namespace open_desktop::translate {
namespace {

constexpr size_t kMaxMicroBatchPieces = 16;

ModelBackendFactory g_model_backend_factory = nullptr;
EngineBackendFactory g_engine_backend_factory = nullptr;

struct ModelBackendHolder : public base::SupportsUserData::Data {
  explicit ModelBackendHolder(std::unique_ptr<ModelBackend> impl)
      : backend(std::move(impl)) {}
  std::unique_ptr<ModelBackend> backend;
  inline static int key = 0;
};

struct EngineBackendHolder : public base::SupportsUserData::Data {
  explicit EngineBackendHolder(std::unique_ptr<EngineBackend> impl)
      : backend(std::move(impl)) {}
  std::unique_ptr<EngineBackend> backend;
  inline static int key = 0;
};

std::vector<mojom::TranslateLanguagePtr> ToMojomLanguages(
    const std::vector<LanguageInfo>& infos) {
  std::vector<mojom::TranslateLanguagePtr> out;
  out.reserve(infos.size());
  for (const auto& info : infos) {
    out.push_back(mojom::TranslateLanguage::New(info.code, info.name));
  }
  return out;
}

}  // namespace

PairPlan::PairPlan() = default;
PairPlan::PairPlan(const PairPlan&) = default;
PairPlan& PairPlan::operator=(const PairPlan&) = default;
PairPlan::PairPlan(PairPlan&&) = default;
PairPlan& PairPlan::operator=(PairPlan&&) = default;
PairPlan::~PairPlan() = default;

void SetModelBackendFactory(ModelBackendFactory factory) {
  g_model_backend_factory = factory;
}

void SetEngineBackendFactory(EngineBackendFactory factory) {
  g_engine_backend_factory = factory;
}

ModelBackend* GetModelBackend(Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  if (auto* holder = static_cast<ModelBackendHolder*>(
          profile->GetUserData(&ModelBackendHolder::key))) {
    return holder->backend.get();
  }
  if (!g_model_backend_factory) {
    return nullptr;
  }
  auto created = g_model_backend_factory(profile);
  if (!created) {
    return nullptr;
  }
  auto* raw = created.get();
  profile->SetUserData(&ModelBackendHolder::key,
                       std::make_unique<ModelBackendHolder>(std::move(created)));
  return raw;
}

EngineBackend* GetEngineBackend(Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  if (auto* holder = static_cast<EngineBackendHolder*>(
          profile->GetUserData(&EngineBackendHolder::key))) {
    return holder->backend.get();
  }
  if (!g_engine_backend_factory) {
    return nullptr;
  }
  auto created = g_engine_backend_factory(profile);
  if (!created) {
    return nullptr;
  }
  auto* raw = created.get();
  profile->SetUserData(
      &EngineBackendHolder::key,
      std::make_unique<EngineBackendHolder>(std::move(created)));
  return raw;
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(TranslateController);

TranslateController::TranslateController(content::WebContents* contents)
    : content::WebContentsUserData<TranslateController>(*contents),
      content::WebContentsObserver(contents) {
  ObserveTranslateDriver();
}

TranslateController::~TranslateController() {
  CancelActiveWork();
}

// static
void TranslateController::BindPageHost(
    content::RenderFrameHost* frame,
    mojo::PendingReceiver<mojom::TranslatePageHost> receiver) {
  if (!frame || !frame->IsInPrimaryMainFrame() || !IsFeatureAvailable()) {
    return;
  }
  if (!frame->GetLastCommittedURL().SchemeIsHTTPOrHTTPS()) {
    return;
  }
  auto* contents = content::WebContents::FromRenderFrameHost(frame);
  if (!contents) {
    return;
  }
  CreateForWebContents(contents);
  auto* controller = FromWebContents(contents);
  if (!controller) {
    return;
  }
  controller->page_host_receiver_.reset();
  controller->page_host_receiver_.Bind(std::move(receiver));
}

void TranslateController::BindBarHandler(
    mojo::PendingReceiver<mojom::TranslateBarHandler> receiver) {
  if (!IsFeatureAvailable()) {
    return;
  }
  bar_handler_receiver_.reset();
  bar_handler_receiver_.Bind(std::move(receiver));
}

void TranslateController::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void TranslateController::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void TranslateController::ShowBar() {
  if (!IsFeatureAvailable()) {
    return;
  }
  const GURL& url = web_contents()->GetLastCommittedURL();
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  if (target_lang_.empty()) {
    target_lang_ = ResolveTargetLanguage(GetProfile());
  }
  if (source_lang_.empty() && !detected_lang_.empty()) {
    source_lang_ = detected_lang_;
  }
  if (state_ == mojom::TranslateState::kNone) {
    state_ = mojom::TranslateState::kOffered;
    error_code_ = mojom::TranslateErrorCode::kNone;
    error_message_.clear();
  }
  bar_open_ = true;
  for (Observer& observer : observers_) {
    observer.OnTranslateBarRequested(web_contents());
  }
  NotifyBar();
  if (state_ == mojom::TranslateState::kOffered) {
    RequestPlan(/*auto_proceed=*/false);
  }
}

mojom::TranslateBarModelPtr TranslateController::BuildBarModel() const {
  Profile* profile = GetProfile();
  const std::string host = CurrentPageHost();
  auto model = mojom::TranslateBarModel::New();
  model->state = state_;
  model->detected_lang = detected_lang_;
  model->source_lang = source_lang_;
  model->target_lang = target_lang_;
  model->page_host = host;
  model->can_translate =
      current_plan_.supported && !current_plan_.legs.empty() &&
      !source_lang_.empty() && !target_lang_.empty() &&
      source_lang_ != target_lang_;
  model->source_languages = ToMojomLanguages(current_plan_.source_languages);
  model->target_languages = ToMojomLanguages(current_plan_.target_languages);
  model->download_bytes = current_plan_.download_bytes;
  model->disk_bytes = current_plan_.disk_bytes;
  model->downloaded_bytes = downloaded_bytes_;
  model->download_progress = download_progress_;
  model->translated_pieces = translated_pieces_;
  model->total_pieces = total_pieces_;
  model->always_translate_lang =
      !IsPrivateWindow() && HasAlwaysLanguage(profile, source_lang_);
  model->never_translate_lang =
      !IsPrivateWindow() && HasNeverLanguage(profile, source_lang_);
  model->never_translate_site =
      !IsPrivateWindow() && HasNeverSite(profile, host);
  model->is_private_window = IsPrivateWindow();
  model->error_code = error_code_;
  model->error_message = error_message_;
  model->using_pivot = current_plan_.using_pivot;
  return model;
}

void TranslateController::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle || !navigation_handle->HasCommitted() ||
      !navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }
  ResetForNavigation();
}

void TranslateController::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus) {
  ResetForNavigation();
}

void TranslateController::OnTranslateDriverDestroyed(
    ::translate::TranslateDriver*) {
  driver_observation_.Reset();
}

void TranslateController::OnLanguageDetermined(
    const ::translate::LanguageDetectionDetails& details) {
  if (!IsFeatureAvailable()) {
    return;
  }
  Profile* profile = GetProfile();
  if (!profile || !IsTranslateEnabled(profile)) {
    return;
  }
  if (!details.url.SchemeIsHTTPOrHTTPS() || details.has_notranslate) {
    return;
  }

  const std::string lang = NormalizeLanguageCode(details.adopted_language);
  if (lang.empty()) {
    return;
  }
  detected_lang_ = lang;
  source_lang_ = lang;
  target_lang_ = ResolveTargetLanguage(profile);

  if (source_lang_ == target_lang_) {
    return;
  }

  const std::string host = CurrentPageHost();
  if (HasNeverLanguage(profile, source_lang_) || HasNeverSite(profile, host)) {
    return;
  }

  if (HasAlwaysLanguage(profile, source_lang_)) {
    bar_open_ = true;
    for (Observer& observer : observers_) {
      observer.OnTranslateBarRequested(web_contents());
    }
    RequestPlan(/*auto_proceed=*/true);
    return;
  }

  if (state_ == mojom::TranslateState::kNone) {
    state_ = mojom::TranslateState::kOffered;
    error_code_ = mojom::TranslateErrorCode::kNone;
    error_message_.clear();
    NotifyBar();
    RequestPlan(/*auto_proceed=*/false);
  }
}

void TranslateController::AttachPage(
    mojo::PendingRemote<mojom::TranslatePage> page) {
  page_remote_.reset();
  page_remote_.Bind(std::move(page));
  if (pending_page_start_ && state_ == mojom::TranslateState::kTranslating) {
    pending_page_start_ = false;
    page_remote_->Start(session_id_, source_lang_, target_lang_,
                        /*html_mode=*/true);
  }
}

void TranslateController::TranslateBatch(
    uint64_t session_id,
    uint64_t batch_id,
    std::vector<mojom::TranslatePiecePtr> pieces,
    bool html_mode) {
  if (session_id != session_id_ ||
      (state_ != mojom::TranslateState::kTranslating &&
       state_ != mojom::TranslateState::kTranslated)) {
    return;
  }
  if (pieces.empty()) {
    return;
  }

  // Enforce the 8-16 piece micro-batch ceiling so cancel stays fast.
  size_t offset = 0;
  while (offset < pieces.size()) {
    const size_t count =
        std::min(kMaxMicroBatchPieces, pieces.size() - offset);
    std::vector<uint32_t> ids;
    std::vector<std::string> texts;
    ids.reserve(count);
    texts.reserve(count);
    for (size_t i = 0; i < count; ++i) {
      ids.push_back(pieces[offset + i]->id);
      texts.push_back(pieces[offset + i]->text);
    }
    offset += count;
    DispatchSubBatch(session_id, batch_id, std::move(ids), std::move(texts),
                     html_mode);
  }
}

void TranslateController::ReportProgress(uint64_t session_id,
                                         uint32_t completed_pieces,
                                         uint32_t total_pieces) {
  if (session_id != session_id_) {
    return;
  }
  translated_pieces_ = std::max(translated_pieces_, completed_pieces);
  total_pieces_ = std::max(total_pieces_, total_pieces);
  if (state_ == mojom::TranslateState::kTranslating && total_pieces_ > 0 &&
      translated_pieces_ >= total_pieces_ && in_flight_requests_.empty()) {
    state_ = mojom::TranslateState::kTranslated;
  }
  NotifyBar();
}

void TranslateController::ReportError(uint64_t session_id,
                                      mojom::TranslateErrorCode code,
                                      const std::string& detail) {
  if (session_id != session_id_) {
    return;
  }
  CancelActiveWork();
  Fail(code, detail);
}

void TranslateController::Observe(
    mojo::PendingRemote<mojom::TranslateBarPage> page) {
  bar_page_remote_.reset();
  bar_page_remote_.Bind(std::move(page));
  NotifyBar();
}

void TranslateController::SetSolidRects(
    std::vector<mojom::SolidRectPtr> rects) {
  for (Observer& observer : observers_) {
    observer.OnTranslateBarSolidRects(web_contents(), rects);
  }
}

void TranslateController::SelectLanguages(const std::string& source_lang,
                                          const std::string& target_lang) {
  if (!IsFeatureAvailable()) {
    return;
  }
  const std::string norm_source = NormalizeLanguageCode(source_lang);
  const std::string norm_target = NormalizeLanguageCode(target_lang);
  if (norm_source.empty() || norm_target.empty()) {
    return;
  }
  const bool changed =
      norm_source != source_lang_ || norm_target != target_lang_;
  source_lang_ = norm_source;
  target_lang_ = norm_target;
  if (!changed) {
    return;
  }
  if (state_ == mojom::TranslateState::kTranslating ||
      state_ == mojom::TranslateState::kTranslated) {
    const uint64_t prev_session = session_id_;
    CancelActiveWork();
    if (page_remote_.is_bound()) {
      page_remote_->Revert(prev_session);
    }
    RequestPlan(/*auto_proceed=*/true);
  } else {
    CancelActiveWork();
    state_ = mojom::TranslateState::kOffered;
    error_code_ = mojom::TranslateErrorCode::kNone;
    error_message_.clear();
    RequestPlan(/*auto_proceed=*/false);
  }
}

void TranslateController::Translate() {
  if (!IsFeatureAvailable()) {
    Fail(mojom::TranslateErrorCode::kFeatureDisabled,
         "Translation is not configured.");
    return;
  }
  if (source_lang_.empty()) {
    return;
  }
  if (target_lang_.empty() || source_lang_ == target_lang_) {
    Fail(mojom::TranslateErrorCode::kUnsupportedPair,
         "Choose two different languages.");
    return;
  }
  if (state_ == mojom::TranslateState::kNeedsDownload) {
    ConfirmDownload();
    return;
  }
  RequestPlan(/*auto_proceed=*/true);
}

void TranslateController::ConfirmDownload() {
  if (!IsFeatureAvailable()) {
    return;
  }
  if (state_ != mojom::TranslateState::kNeedsDownload) {
    return;
  }
  StartDownload();
}

void TranslateController::CancelDownload() {
  if (active_download_id_ != 0) {
    if (auto* store = GetModelBackend(GetProfile())) {
      store->CancelDownload(active_download_id_);
    }
    active_download_id_ = 0;
  }
  downloaded_bytes_ = 0;
  download_progress_ = 0.0f;
  if (state_ == mojom::TranslateState::kDownloading ||
      state_ == mojom::TranslateState::kNeedsDownload) {
    state_ = mojom::TranslateState::kOffered;
    error_code_ = mojom::TranslateErrorCode::kNone;
    error_message_.clear();
    NotifyBar();
  }
}

void TranslateController::ShowOriginal() {
  const uint64_t prev_session = session_id_;
  CancelActiveWork();
  if (page_remote_.is_bound() && prev_session != 0) {
    page_remote_->Revert(prev_session);
  }
  translated_pieces_ = 0;
  total_pieces_ = 0;
  state_ = mojom::TranslateState::kOffered;
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();
  NotifyBar();
}

void TranslateController::Retry() {
  if (!IsFeatureAvailable()) {
    return;
  }
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();
  RequestPlan(/*auto_proceed=*/true);
}

void TranslateController::SetAlwaysTranslateLanguage(bool enabled) {
  if (IsPrivateWindow()) {
    return;
  }
  open_desktop::translate::SetAlwaysLanguage(GetProfile(), source_lang_,
                                             enabled);
  NotifyBar();
  if (enabled && state_ == mojom::TranslateState::kOffered) {
    Translate();
  }
}

void TranslateController::SetNeverTranslateLanguage(bool enabled) {
  if (IsPrivateWindow()) {
    return;
  }
  open_desktop::translate::SetNeverLanguage(GetProfile(), source_lang_,
                                            enabled);
  NotifyBar();
  if (enabled) {
    Dismiss();
  }
}

void TranslateController::SetNeverTranslateSite(bool enabled) {
  if (IsPrivateWindow()) {
    return;
  }
  open_desktop::translate::SetNeverSite(GetProfile(), CurrentPageHost(),
                                        enabled);
  NotifyBar();
  if (enabled) {
    Dismiss();
  }
}

void TranslateController::Dismiss() {
  if (state_ == mojom::TranslateState::kDownloading) {
    CancelDownload();
  }
  bar_open_ = false;
  if (bar_page_remote_.is_bound()) {
    bar_page_remote_->Close();
  }
  if (state_ == mojom::TranslateState::kOffered ||
      state_ == mojom::TranslateState::kNeedsDownload ||
      state_ == mojom::TranslateState::kFailed) {
    state_ = mojom::TranslateState::kNone;
  }
  for (Observer& observer : observers_) {
    observer.OnTranslateBarDismissed(web_contents());
  }
  NotifyBar();
}

Profile* TranslateController::GetProfile() const {
  return Profile::FromBrowserContext(web_contents()->GetBrowserContext());
}

bool TranslateController::IsPrivateWindow() const {
  Profile* profile = GetProfile();
  return profile && profile->IsOffTheRecord();
}

std::string TranslateController::CurrentPageHost() const {
  const GURL& url = web_contents()->GetLastCommittedURL();
  return url.SchemeIsHTTPOrHTTPS() ? url.host() : std::string();
}

void TranslateController::ObserveTranslateDriver() {
  if (auto* client = ChromeTranslateClient::FromWebContents(web_contents())) {
    if (auto* driver = client->translate_driver()) {
      driver_observation_.Observe(driver);
    }
  }
}

void TranslateController::ResetForNavigation() {
  CancelActiveWork();
  page_remote_.reset();
  page_host_receiver_.reset();
  detected_lang_.clear();
  source_lang_.clear();
  current_plan_ = PairPlan{};
  translated_pieces_ = 0;
  total_pieces_ = 0;
  downloaded_bytes_ = 0;
  download_progress_ = 0.0f;
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();
  state_ = mojom::TranslateState::kNone;
  if (bar_open_) {
    bar_open_ = false;
    if (bar_page_remote_.is_bound()) {
      bar_page_remote_->Close();
    }
    for (Observer& observer : observers_) {
      observer.OnTranslateBarDismissed(web_contents());
    }
  }
  NotifyBar();
}

void TranslateController::CancelActiveWork() {
  ++plan_token_;
  ++download_token_;
  pending_page_start_ = false;
  if (active_download_id_ != 0) {
    if (auto* store = GetModelBackend(GetProfile())) {
      store->CancelDownload(active_download_id_);
    }
    active_download_id_ = 0;
  }
  if (!in_flight_requests_.empty()) {
    if (auto* engine = GetEngineBackend(GetProfile())) {
      for (const auto& [_, sub] : in_flight_requests_) {
        if (sub.engine_request_id != 0) {
          engine->CancelRequest(sub.engine_request_id);
        }
      }
    }
    in_flight_requests_.clear();
  }
  if (session_id_ != 0 && page_remote_.is_bound()) {
    page_remote_->Cancel(session_id_);
  }
  ++session_id_;
}

void TranslateController::RequestPlan(bool auto_proceed) {
  auto* store = GetModelBackend(GetProfile());
  if (!store) {
    Fail(mojom::TranslateErrorCode::kFeatureDisabled,
         "Translation models are unavailable.");
    return;
  }
  const uint64_t token = ++plan_token_;
  store->PlanPair(
      source_lang_, target_lang_,
      base::BindOnce(&TranslateController::OnPairPlanned,
                     weak_factory_.GetWeakPtr(), token, auto_proceed));
}

void TranslateController::OnPairPlanned(uint64_t token,
                                        bool auto_proceed,
                                        PairPlan plan,
                                        mojom::TranslateErrorCode error,
                                        std::string detail) {
  if (token != plan_token_) {
    return;
  }
  if (error != mojom::TranslateErrorCode::kNone) {
    Fail(error, std::move(detail));
    return;
  }
  current_plan_ = std::move(plan);
  if (!auto_proceed) {
    NotifyBar();
    return;
  }
  if (!current_plan_.supported || current_plan_.legs.empty()) {
    Fail(mojom::TranslateErrorCode::kUnsupportedPair,
         "This language pair is not available.");
    return;
  }
  if (!current_plan_.installed) {
    downloaded_bytes_ = 0;
    download_progress_ = 0.0f;
    state_ = mojom::TranslateState::kNeedsDownload;
    error_code_ = mojom::TranslateErrorCode::kNone;
    error_message_.clear();
    NotifyBar();
    return;
  }
  BeginTranslating();
}

void TranslateController::StartDownload() {
  auto* store = GetModelBackend(GetProfile());
  if (!store || current_plan_.legs.empty()) {
    Fail(mojom::TranslateErrorCode::kFeatureDisabled,
         "Translation models are unavailable.");
    return;
  }
  const uint64_t token = ++download_token_;
  state_ = mojom::TranslateState::kDownloading;
  downloaded_bytes_ = 0;
  download_progress_ = 0.0f;
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();
  NotifyBar();

  const uint64_t id = store->DownloadLegs(
      current_plan_.legs,
      base::BindRepeating(&TranslateController::OnDownloadProgress,
                          weak_factory_.GetWeakPtr(), token),
      base::BindOnce(&TranslateController::OnDownloadDone,
                     weak_factory_.GetWeakPtr(), token));
  if (token == download_token_ &&
      state_ == mojom::TranslateState::kDownloading) {
    active_download_id_ = id;
  }
}

void TranslateController::OnDownloadProgress(uint64_t download_token,
                                             uint64_t downloaded_bytes,
                                             uint64_t total_bytes) {
  if (download_token != download_token_ ||
      state_ != mojom::TranslateState::kDownloading) {
    return;
  }
  downloaded_bytes_ = downloaded_bytes;
  if (total_bytes > 0) {
    download_progress_ = std::clamp(
        static_cast<float>(downloaded_bytes) / static_cast<float>(total_bytes),
        0.0f, 1.0f);
  }
  NotifyBar();
}

void TranslateController::OnDownloadDone(uint64_t download_token,
                                         mojom::TranslateErrorCode error,
                                         std::string detail) {
  if (download_token != download_token_) {
    return;
  }
  active_download_id_ = 0;
  if (error == mojom::TranslateErrorCode::kCancelled) {
    return;
  }
  if (error != mojom::TranslateErrorCode::kNone) {
    Fail(error, std::move(detail));
    return;
  }
  current_plan_.installed = true;
  current_plan_.download_bytes = 0;
  download_progress_ = 1.0f;
  BeginTranslating();
}

void TranslateController::BeginTranslating() {
  if (!GetEngineBackend(GetProfile())) {
    Fail(mojom::TranslateErrorCode::kFeatureDisabled,
         "Translation engine is unavailable.");
    return;
  }
  ++session_id_;
  translated_pieces_ = 0;
  total_pieces_ = 0;
  in_flight_requests_.clear();
  state_ = mojom::TranslateState::kTranslating;
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();
  if (page_remote_.is_bound()) {
    pending_page_start_ = false;
    page_remote_->Start(session_id_, source_lang_, target_lang_,
                        /*html_mode=*/true);
  } else {
    pending_page_start_ = true;
  }
  NotifyBar();
}

void TranslateController::DispatchSubBatch(uint64_t session_id,
                                           uint64_t batch_id,
                                           std::vector<uint32_t> ids,
                                           std::vector<std::string> texts,
                                           bool html_mode) {
  auto* engine = GetEngineBackend(GetProfile());
  if (!engine) {
    Fail(mojom::TranslateErrorCode::kEngineCrashed,
         "Translation engine is unavailable.");
    return;
  }
  const uint64_t local_id = ++next_dispatch_id_;
  PendingSubBatch sub;
  sub.session_id = session_id;
  sub.batch_id = batch_id;
  sub.piece_ids = std::move(ids);
  in_flight_requests_.emplace(local_id, std::move(sub));

  const uint64_t engine_request_id = engine->TranslateBatch(
      current_plan_.legs, std::move(texts), html_mode,
      base::BindOnce(&TranslateController::OnEngineBatchResult,
                     weak_factory_.GetWeakPtr(), local_id));
  if (auto it = in_flight_requests_.find(local_id);
      it != in_flight_requests_.end()) {
    it->second.engine_request_id = engine_request_id;
  }
}

void TranslateController::OnEngineBatchResult(
    uint64_t local_id,
    mojom::TranslateBatchResultPtr result) {
  auto it = in_flight_requests_.find(local_id);
  if (it == in_flight_requests_.end()) {
    return;
  }
  PendingSubBatch sub = std::move(it->second);
  in_flight_requests_.erase(it);

  if (sub.session_id != session_id_) {
    return;
  }
  if (!result || result->cancelled) {
    return;
  }
  if (!result->ok || result->outputs.size() != sub.piece_ids.size()) {
    Fail(mojom::TranslateErrorCode::kEngineCrashed,
         result && !result->error.empty() ? result->error
                                          : "Translation failed.");
    return;
  }

  std::vector<mojom::TranslatedPiecePtr> translated;
  translated.reserve(sub.piece_ids.size());
  for (size_t i = 0; i < sub.piece_ids.size(); ++i) {
    translated.push_back(
        mojom::TranslatedPiece::New(sub.piece_ids[i], result->outputs[i]));
  }
  translated_pieces_ += static_cast<uint32_t>(translated.size());
  if (page_remote_.is_bound()) {
    page_remote_->ApplyBatch(sub.session_id, sub.batch_id,
                             std::move(translated));
  }
  if (state_ == mojom::TranslateState::kTranslating &&
      in_flight_requests_.empty() &&
      (total_pieces_ == 0 || translated_pieces_ >= total_pieces_)) {
    state_ = mojom::TranslateState::kTranslated;
  }
  NotifyBar();
}

void TranslateController::Fail(mojom::TranslateErrorCode code,
                               std::string message) {
  state_ = mojom::TranslateState::kFailed;
  error_code_ = code;
  error_message_ = std::move(message);
  NotifyBar();
}

void TranslateController::NotifyBar() {
  auto model = BuildBarModel();
  if (bar_page_remote_.is_bound()) {
    bar_page_remote_->Update(model.Clone());
  }
  for (Observer& observer : observers_) {
    observer.OnTranslateStateChanged(web_contents(), *model);
  }
}

}  // namespace open_desktop::translate
