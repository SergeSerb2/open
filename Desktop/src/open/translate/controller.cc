#include "open/translate/controller.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/supports_user_data.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "components/translate/content/browser/content_translate_driver.h"
#include "components/translate/core/common/language_detection_details.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "open/agents/agents.h"
#include "open/translate/config.h"
#include "open/translate/prefs.h"
#include "url/gurl.h"

namespace open_desktop::translate {
namespace {

constexpr size_t kMaxMicroBatchPieces = 16;
constexpr size_t kMaxMicroBatchChars = 1500;

size_t CountUtf8Chars(std::string_view text) {
  size_t count = 0;
  for (unsigned char ch : text) {
    if ((ch & 0xC0) != 0x80) {
      ++count;
    }
  }
  return count;
}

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

// Persists per-document translation state across back/forward cache so Back
// restores the true translated status and keeps Show Original working.
class DocumentTranslateState
    : public content::DocumentUserData<DocumentTranslateState> {
 public:
  ~DocumentTranslateState() override = default;

  mojom::TranslateState state = mojom::TranslateState::kNone;
  std::string detected_lang;
  std::string source_lang;
  std::string target_lang;
  uint64_t session_id = 0;
  uint32_t translated_pieces = 0;
  uint32_t total_pieces = 0;
  bool script_installed = false;
  bool has_applied_translations = false;
  bool always_auto_started = false;

 private:
  friend class content::DocumentUserData<DocumentTranslateState>;
  explicit DocumentTranslateState(content::RenderFrameHost* rfh)
      : content::DocumentUserData<DocumentTranslateState>(rfh) {}

  DOCUMENT_USER_DATA_KEY_DECL();
};

DOCUMENT_USER_DATA_KEY_IMPL(DocumentTranslateState);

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

uint64_t ModelBackend::CachedManifestSerialForTesting() const {
  return 0;
}

std::string ModelBackend::LastManifestErrorForTesting() const {
  return std::string();
}

bool EngineBackend::SimulateCrashForTesting() {
  return false;
}

void TranslateController::Observer::OnTranslateStateChanged(
    content::WebContents*,
    const mojom::TranslateBarModel&) {}

void TranslateController::Observer::OnTranslateBarRequested(
    content::WebContents*) {}

void TranslateController::Observer::OnTranslateBarDismissed(
    content::WebContents*) {}

void TranslateController::Observer::OnTranslateBarSolidRects(
    content::WebContents*,
    const std::vector<mojom::SolidRectPtr>&) {}

TranslateController::PendingSubBatch::PendingSubBatch() = default;
TranslateController::PendingSubBatch::PendingSubBatch(PendingSubBatch&&) =
    default;
TranslateController::PendingSubBatch&
TranslateController::PendingSubBatch::operator=(PendingSubBatch&&) = default;
TranslateController::PendingSubBatch::~PendingSubBatch() = default;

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
  page_side_.reset();
}

void TranslateController::WebContentsDestroyed() {
  CancelActiveWork();
  page_side_.reset();
  driver_observation_.Reset();
  bar_handler_receiver_.reset();
  bar_page_remote_.reset();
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
  if (!IsFeatureAvailable() || !web_contents()) {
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
    RequestPlan(/*auto_proceed=*/false, /*user_initiated=*/true);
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
  if (navigation_handle->IsServedFromBackForwardCache()) {
    RestoreFromBackForwardCache();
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
  if (lang.empty() || !web_contents()) {
    return;
  }
  content::RenderFrameHost* rfh = web_contents()->GetPrimaryMainFrame();
  if (!rfh) {
    return;
  }
  auto* doc_state = DocumentTranslateState::GetOrCreateForCurrentDocument(rfh);

  const std::string target = ResolveTargetLanguage(profile);
  if (lang == target) {
    return;
  }

  const std::string host = CurrentPageHost();
  if (HasNeverLanguage(profile, lang) || HasNeverSite(profile, host)) {
    return;
  }

  // Automatic translation stays off in a tab controlled by an agent so the
  // agent and approval prompts read the page's own words. Manual translation
  // started by the person still works.
  if (HasAlwaysLanguage(profile, lang) &&
      !open_desktop::agents::Controls(web_contents())) {
    if (doc_state->always_auto_started) {
      return;
    }
    doc_state->always_auto_started = true;
    CancelActiveWork();
    RevertIfNeeded();
    detected_lang_ = lang;
    source_lang_ = lang;
    target_lang_ = target;
    state_ = mojom::TranslateState::kOffered;
    error_code_ = mojom::TranslateErrorCode::kNone;
    error_message_.clear();
    bar_open_ = true;
    for (Observer& observer : observers_) {
      observer.OnTranslateBarRequested(web_contents());
    }
    NotifyBar();
    RequestPlan(/*auto_proceed=*/true, /*user_initiated=*/true);
    return;
  }

  // Ignore repeated language detections once a document already has state.
  if (state_ != mojom::TranslateState::kNone) {
    if (detected_lang_.empty()) {
      detected_lang_ = lang;
      NotifyBar();
    }
    return;
  }

  detected_lang_ = lang;
  source_lang_ = lang;
  target_lang_ = target;
  state_ = mojom::TranslateState::kOffered;
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();
  // Never contact the model server on passive language detection; wait until
  // the person opens the bar, starts translating, or has "Always translate" on.
  NotifyBar();
}

void TranslateController::OnPageBatch(uint64_t session_id,
                                      uint64_t batch_id,
                                      std::vector<PagePiece> pieces,
                                      bool html_mode,
                                      uint32_t total_pieces) {
  if (session_id != session_id_ ||
      (state_ != mojom::TranslateState::kTranslating &&
       state_ != mojom::TranslateState::kTranslated)) {
    return;
  }
  total_pieces_ = std::max(total_pieces_, total_pieces);
  if (pieces.empty()) {
    NotifyBar();
    return;
  }

  // Enforce the 8-16 piece micro-batch ceiling so cancel stays fast.
  size_t offset = 0;
  while (offset < pieces.size()) {
    std::vector<uint32_t> ids;
    std::vector<std::string> texts;
    size_t batch_chars = 0;
    while (offset < pieces.size() && ids.size() < kMaxMicroBatchPieces) {
      const size_t piece_chars = CountUtf8Chars(pieces[offset].text);
      if (!ids.empty() && batch_chars + piece_chars > kMaxMicroBatchChars) {
        break;
      }
      ids.push_back(pieces[offset].id);
      texts.push_back(std::move(pieces[offset].text));
      batch_chars += piece_chars;
      ++offset;
    }
    DispatchSubBatch(session_id, batch_id, std::move(ids), std::move(texts),
                     html_mode);
  }
  NotifyBar();
}

void TranslateController::OnPageProgress(uint64_t session_id,
                                         uint32_t total_pieces) {
  if (session_id != session_id_) {
    return;
  }
  total_pieces_ = std::max(total_pieces_, total_pieces);
  if (state_ == mojom::TranslateState::kTranslating && total_pieces_ > 0 &&
      translated_pieces_ >= total_pieces_ && in_flight_requests_.empty()) {
    state_ = mojom::TranslateState::kTranslated;
  }
  NotifyBar();
}

void TranslateController::OnPageError(uint64_t session_id,
                                      mojom::TranslateErrorCode code,
                                      std::string detail) {
  if (session_id != session_id_) {
    return;
  }
  CancelActiveWork();
  Fail(code, std::move(detail));
}

void TranslateController::OnPageNextTimeout(uint64_t session_id) {
  if (session_id != session_id_ ||
      state_ != mojom::TranslateState::kTranslating) {
    return;
  }
  if (!in_flight_requests_.empty()) {
    return;
  }
  if (translated_pieces_ > 0 || has_applied_translations_) {
    state_ = mojom::TranslateState::kTranslated;
    NotifyBar();
    return;
  }
  CancelActiveWork();
  Fail(mojom::TranslateErrorCode::kUnknown,
       "Page did not respond to translation.");
}

void TranslateController::Observe(
    mojo::PendingRemote<mojom::TranslateBarPage> page) {
  bar_page_remote_.reset();
  bar_page_remote_.Bind(std::move(page));
  NotifyBar();
}

void TranslateController::SetSolidRects(
    std::vector<mojom::SolidRectPtr> rects) {
  if (!web_contents()) {
    return;
  }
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
  const bool was_active = (state_ == mojom::TranslateState::kTranslating ||
                           state_ == mojom::TranslateState::kTranslated);
  CancelActiveWork();
  RevertIfNeeded();
  state_ = mojom::TranslateState::kOffered;
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();
  NotifyBar();
  RequestPlan(/*auto_proceed=*/was_active, /*user_initiated=*/true);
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
  if (state_ == mojom::TranslateState::kTranslating ||
      state_ == mojom::TranslateState::kTranslated ||
      state_ == mojom::TranslateState::kFailed) {
    CancelActiveWork();
    RevertIfNeeded();
    state_ = mojom::TranslateState::kOffered;
    error_code_ = mojom::TranslateErrorCode::kNone;
    error_message_.clear();
    NotifyBar();
  }
  RequestPlan(/*auto_proceed=*/true, /*user_initiated=*/true);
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
    const uint64_t dl_id = active_download_id_;
    active_download_id_ = 0;
    if (auto* store = GetModelBackend(GetProfile())) {
      store->CancelDownload(dl_id);
    }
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
  CancelActiveWork();
  RevertIfNeeded();
  state_ = mojom::TranslateState::kOffered;
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();
  NotifyBar();
}

void TranslateController::Retry() {
  if (!IsFeatureAvailable()) {
    return;
  }
  CancelActiveWork();
  RevertIfNeeded();
  state_ = mojom::TranslateState::kOffered;
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();
  NotifyBar();
  RequestPlan(/*auto_proceed=*/true, /*user_initiated=*/true);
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
      (state_ == mojom::TranslateState::kFailed && !has_applied_translations_)) {
    // The address field icon follows the state. Keep the offer, so the person
    // can open the bar again, unless they just asked for no more offers.
    Profile* profile = GetProfile();
    const bool offer = !detected_lang_.empty() &&
                       !HasNeverLanguage(profile, detected_lang_) &&
                       !HasNeverSite(profile, CurrentPageHost());
    state_ = offer ? mojom::TranslateState::kOffered
                   : mojom::TranslateState::kNone;
    error_code_ = mojom::TranslateErrorCode::kNone;
    error_message_.clear();
  }
  if (web_contents()) {
    for (Observer& observer : observers_) {
      observer.OnTranslateBarDismissed(web_contents());
    }
  }
  NotifyBar();
}

Profile* TranslateController::GetProfile() const {
  if (!web_contents()) {
    return nullptr;
  }
  return Profile::FromBrowserContext(web_contents()->GetBrowserContext());
}

bool TranslateController::IsPrivateWindow() const {
  Profile* profile = GetProfile();
  return profile && profile->IsOffTheRecord();
}

std::string TranslateController::CurrentPageHost() const {
  if (!web_contents()) {
    return std::string();
  }
  const GURL& url = web_contents()->GetLastCommittedURL();
  return url.SchemeIsHTTPOrHTTPS() ? std::string(url.host()) : std::string();
}

void TranslateController::ObserveTranslateDriver() {
  if (!web_contents()) {
    return;
  }
  if (auto* client = ChromeTranslateClient::FromWebContents(web_contents())) {
    if (auto* driver = client->translate_driver()) {
      driver_observation_.Observe(driver);
    }
  }
}

PageSide* TranslateController::EnsurePageSide() {
  if (!page_side_ && web_contents()) {
    page_side_ = std::make_unique<PageSide>(web_contents(), this);
  }
  return page_side_.get();
}

void TranslateController::ResetForNavigation() {
  CancelActiveWork();
  if (page_side_) {
    page_side_->Reset();
  }
  detected_lang_.clear();
  source_lang_.clear();
  current_plan_ = PairPlan{};
  translated_pieces_ = 0;
  total_pieces_ = 0;
  has_applied_translations_ = false;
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
    if (web_contents()) {
      for (Observer& observer : observers_) {
        observer.OnTranslateBarDismissed(web_contents());
      }
    }
  }
  NotifyBar();
}

void TranslateController::RestoreFromBackForwardCache() {
  CancelActiveWork();
  current_plan_ = PairPlan{};
  downloaded_bytes_ = 0;
  download_progress_ = 0.0f;
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();

  content::RenderFrameHost* rfh =
      web_contents() ? web_contents()->GetPrimaryMainFrame() : nullptr;
  DocumentTranslateState* doc_state =
      rfh ? DocumentTranslateState::GetForCurrentDocument(rfh) : nullptr;
  if (!doc_state || doc_state->state == mojom::TranslateState::kNone) {
    ResetForNavigation();
    return;
  }

  detected_lang_ = doc_state->detected_lang;
  source_lang_ = doc_state->source_lang;
  target_lang_ = doc_state->target_lang;
  session_id_ = doc_state->session_id;
  next_session_id_ = std::max(next_session_id_, session_id_);
  translated_pieces_ = doc_state->translated_pieces;
  total_pieces_ = doc_state->total_pieces;
  has_applied_translations_ = doc_state->has_applied_translations;
  if (doc_state->state == mojom::TranslateState::kTranslating) {
    state_ = has_applied_translations_ ? mojom::TranslateState::kTranslated
                                       : mojom::TranslateState::kOffered;
  } else if (doc_state->state == mojom::TranslateState::kDownloading ||
             doc_state->state == mojom::TranslateState::kNeedsDownload) {
    state_ = mojom::TranslateState::kOffered;
  } else {
    state_ = doc_state->state;
  }
  if (doc_state->script_installed && doc_state->session_id != 0) {
    if (auto* page_side = EnsurePageSide()) {
      page_side->RestoreForDocument(rfh, doc_state->session_id,
                                    doc_state->script_installed);
    }
  }
  if (bar_open_) {
    bar_open_ = false;
    if (bar_page_remote_.is_bound()) {
      bar_page_remote_->Close();
    }
    if (web_contents()) {
      for (Observer& observer : observers_) {
        observer.OnTranslateBarDismissed(web_contents());
      }
    }
  }
  NotifyBar();
  // page.ts stops its observers on pagehide when entering BFCache, so resume
  // the session without reverting already-translated blocks.
  if (state_ == mojom::TranslateState::kTranslated &&
      !source_lang_.empty() && !target_lang_.empty() &&
      source_lang_ != target_lang_) {
    if (!IsFeatureAvailable()) {
      Fail(mojom::TranslateErrorCode::kFeatureDisabled,
           "Translation is not configured.");
      return;
    }
    RequestPlan(/*auto_proceed=*/true, /*user_initiated=*/true,
                /*resume=*/true);
  }
}

void TranslateController::SyncDocumentState() {
  if (!web_contents()) {
    return;
  }
  content::RenderFrameHost* rfh = web_contents()->GetPrimaryMainFrame();
  if (!rfh || !rfh->IsActive()) {
    return;
  }
  auto* doc_state = DocumentTranslateState::GetOrCreateForCurrentDocument(rfh);
  doc_state->state = state_;
  doc_state->detected_lang = detected_lang_;
  doc_state->source_lang = source_lang_;
  doc_state->target_lang = target_lang_;
  doc_state->session_id = session_id_;
  doc_state->translated_pieces = translated_pieces_;
  doc_state->total_pieces = total_pieces_;
  doc_state->has_applied_translations = has_applied_translations_;
  doc_state->script_installed = page_side_ && page_side_->script_installed();
}

void TranslateController::RevertIfNeeded() {
  if (page_side_ &&
      (has_applied_translations_ || page_side_->script_installed())) {
    page_side_->Revert();
  }
  has_applied_translations_ = false;
  translated_pieces_ = 0;
  total_pieces_ = 0;
}

void TranslateController::CancelActiveWork() {
  ++plan_token_;
  ++download_token_;
  Profile* profile = GetProfile();
  if (active_download_id_ != 0) {
    const uint64_t dl_id = active_download_id_;
    active_download_id_ = 0;
    if (auto* store = GetModelBackend(profile)) {
      store->CancelDownload(dl_id);
    }
  }
  if (!in_flight_requests_.empty()) {
    // Move the map before cancelling because CancelRequest invokes callbacks
    // synchronously, which would erase entries during iteration.
    auto active = std::move(in_flight_requests_);
    in_flight_requests_.clear();
    if (auto* engine = GetEngineBackend(profile)) {
      for (const auto& [_, sub] : active) {
        if (sub.engine_request_id != 0) {
          engine->CancelRequest(sub.engine_request_id);
        }
      }
    }
  }
  if (page_side_) {
    page_side_->Stop();
  }
  session_id_ = ++next_session_id_;
}

void TranslateController::RequestPlan(bool auto_proceed,
                                      bool user_initiated,
                                      bool resume) {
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
                     weak_factory_.GetWeakPtr(), token, auto_proceed, resume),
      user_initiated);
}

void TranslateController::OnPairPlanned(uint64_t token,
                                        bool auto_proceed,
                                        bool resume,
                                        PairPlan plan,
                                        mojom::TranslateErrorCode error,
                                        std::string detail) {
  if (token != plan_token_) {
    return;
  }
  // The restored document is still translated even if new text cannot be
  // translated. Keep its language switch so Show original stays available.
  if (resume && has_applied_translations_ &&
      (error != mojom::TranslateErrorCode::kNone || !plan.supported ||
       plan.legs.empty() || !plan.installed)) {
    return;
  }
  if (error != mojom::TranslateErrorCode::kNone) {
    Fail(error, std::move(detail));
    return;
  }
  current_plan_ = std::move(plan);
  if (!auto_proceed) {
    if (!current_plan_.supported && !source_lang_.empty() &&
        !target_lang_.empty() && source_lang_ != target_lang_) {
      error_code_ = mojom::TranslateErrorCode::kUnsupportedPair;
      error_message_ =
          "This language is not available for on-device translation yet.";
    } else if (error_code_ == mojom::TranslateErrorCode::kUnsupportedPair) {
      error_code_ = mojom::TranslateErrorCode::kNone;
      error_message_.clear();
    }
    NotifyBar();
    return;
  }
  if (!current_plan_.supported || current_plan_.legs.empty()) {
    Fail(mojom::TranslateErrorCode::kUnsupportedPair,
         "This language pair is not available.");
    return;
  }
  if (!current_plan_.installed) {
    if (resume) {
      Fail(mojom::TranslateErrorCode::kUnknown,
           "Translation models are not installed.");
      return;
    }
    downloaded_bytes_ = 0;
    download_progress_ = 0.0f;
    state_ = mojom::TranslateState::kNeedsDownload;
    error_code_ = mojom::TranslateErrorCode::kNone;
    error_message_.clear();
    NotifyBar();
    return;
  }
  BeginTranslating(resume);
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

void TranslateController::BeginTranslating(bool resume) {
  if (!GetEngineBackend(GetProfile())) {
    Fail(mojom::TranslateErrorCode::kFeatureDisabled,
         "Translation engine is unavailable.");
    return;
  }
  const bool keep_translated = resume && has_applied_translations_;
  if (!keep_translated) {
    RevertIfNeeded();
    translated_pieces_ = 0;
    total_pieces_ = 0;
    state_ = mojom::TranslateState::kTranslating;
  } else {
    state_ = mojom::TranslateState::kTranslated;
  }
  session_id_ = ++next_session_id_;
  in_flight_requests_.clear();
  error_code_ = mojom::TranslateErrorCode::kNone;
  error_message_.clear();
  if (auto* page_side = EnsurePageSide()) {
    page_side->Start(session_id_, source_lang_, target_lang_,
                     /*html_mode=*/true, /*resume=*/keep_translated);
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

  std::vector<PageTranslatedPiece> translated;
  translated.reserve(sub.piece_ids.size());
  for (size_t i = 0; i < sub.piece_ids.size(); ++i) {
    translated.push_back(
        PageTranslatedPiece{sub.piece_ids[i], result->outputs[i]});
  }
  translated_pieces_ += static_cast<uint32_t>(translated.size());
  has_applied_translations_ = true;
  if (page_side_) {
    page_side_->ApplyBatch(sub.session_id, sub.batch_id, std::move(translated));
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
  if (!web_contents()) {
    return;
  }
  SyncDocumentState();
  auto model = BuildBarModel();
  if (bar_open_ && bar_page_remote_.is_bound()) {
    bar_page_remote_->Update(model.Clone());
  }
  for (Observer& observer : observers_) {
    observer.OnTranslateStateChanged(web_contents(), *model);
  }
}

}  // namespace open_desktop::translate
