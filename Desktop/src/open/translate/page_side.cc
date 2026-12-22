#include "open/translate/page_side.h"

#include <cmath>
#include <cstddef>
#include <limits>
#include <set>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/grit/open_desktop_resources.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "ui/base/resource/resource_bundle.h"
#include "url/gurl.h"

namespace open_desktop::translate {
namespace {

constexpr uint64_t kMaxSafeInteger = 9007199254740991ULL;
constexpr size_t kMaxBatchPieces = 16;
constexpr size_t kMaxBatchChars = 1500;
constexpr size_t kMaxPieceChars = 600;
constexpr size_t kMaxPieceBytes = 4096;
constexpr size_t kMaxBatchBytes = 6144;
constexpr uint32_t kMaxPieceId = 1000000;
constexpr uint32_t kMaxTotalPieces = 100000;
constexpr size_t kMaxErrorBytes = 256;
constexpr base::TimeDelta kPageOpTimeout = base::Seconds(15);
constexpr base::TimeDelta kPageNextTimeout = base::Seconds(15);

size_t CountUtf8Chars(std::string_view text) {
  size_t count = 0;
  for (unsigned char ch : text) {
    if ((ch & 0xC0) != 0x80) {
      ++count;
    }
  }
  return count;
}

base::Value ToJsonNumber(uint64_t value) {
  if (value <= static_cast<uint64_t>(std::numeric_limits<int>::max())) {
    return base::Value(static_cast<int>(value));
  }
  return base::Value(static_cast<double>(value));
}

bool ReadExactUint64(const base::DictValue& dict,
                     std::string_view key,
                     uint64_t min_value,
                     uint64_t max_value,
                     uint64_t* out) {
  const base::Value* value = dict.Find(key);
  if (!value) {
    return false;
  }
  uint64_t parsed = 0;
  if (value->is_int()) {
    const int n = value->GetInt();
    if (n < 0) {
      return false;
    }
    parsed = static_cast<uint64_t>(n);
  } else if (value->is_double()) {
    const double d = value->GetDouble();
    if (!std::isfinite(d) || d < 0.0 ||
        d > static_cast<double>(kMaxSafeInteger) || std::floor(d) != d) {
      return false;
    }
    parsed = static_cast<uint64_t>(d);
  } else {
    return false;
  }
  if (parsed < min_value || parsed > max_value) {
    return false;
  }
  *out = parsed;
  return true;
}

bool ReadExactUint32(const base::DictValue& dict,
                     std::string_view key,
                     uint32_t min_value,
                     uint32_t max_value,
                     uint32_t* out) {
  uint64_t parsed = 0;
  if (!ReadExactUint64(dict, key, min_value, max_value, &parsed)) {
    return false;
  }
  *out = static_cast<uint32_t>(parsed);
  return true;
}

bool MatchesSession(const base::DictValue& dict, uint64_t expected) {
  uint64_t parsed = 0;
  return expected != 0 &&
         ReadExactUint64(dict, "session", 1, kMaxSafeInteger, &parsed) &&
         parsed == expected;
}

std::string ReadBoundedError(const base::DictValue& dict,
                             std::string_view fallback) {
  const std::string* err = dict.FindString("error");
  if (!err || err->empty()) {
    return std::string(fallback);
  }
  if (err->size() > kMaxErrorBytes) {
    return err->substr(0, kMaxErrorBytes);
  }
  return *err;
}

std::string BuildMethodCall(std::string_view method, uint64_t session_id) {
  return "globalThis.__openTranslate ? globalThis.__openTranslate." +
         std::string(method) + "(" + base::NumberToString(session_id) +
         ") : null;";
}

}  // namespace

void PageSide::Delegate::OnPageNextTimeout(uint64_t session_id) {}

PageSide::PageSide(content::WebContents* contents, Delegate* delegate)
    : content::WebContentsObserver(contents), delegate_(delegate) {}

PageSide::~PageSide() {
  Reset();
}

// static
std::string PageSide::LoadPageScript() {
  return ui::ResourceBundle::GetSharedInstance().LoadDataResourceString(
      IDR_OPEN_DESKTOP_TRANSLATE_PAGE_JS);
}

void PageSide::Start(uint64_t session_id,
                     std::string_view source_lang,
                     std::string_view target_lang,
                     bool html_mode,
                     bool resume) {
  if (session_id == 0 || session_id > kMaxSafeInteger) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Invalid translation session.");
    return;
  }
  content::RenderFrameHost* frame =
      web_contents() ? web_contents()->GetPrimaryMainFrame() : nullptr;
  if (!frame || !frame->IsRenderFrameLive() || !frame->IsActive() ||
      !frame->GetLastCommittedURL().SchemeIsHTTPOrHTTPS()) {
    FailSession(session_id, mojom::TranslateErrorCode::kFeatureDisabled,
                "This page cannot be translated.");
    return;
  }
  if (!EnsureBound(frame)) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Could not connect to the page.");
    return;
  }

  std::string bundle;
  if (!script_installed_) {
    bundle = LoadPageScript();
    if (bundle.empty()) {
      FailSession(session_id, mojom::TranslateErrorCode::kFeatureDisabled,
                  "Translation page script is not available.");
      return;
    }
  }

  active_session_id_ = session_id;
  last_session_id_ = session_id;
  last_batch_id_ = 0;
  next_in_flight_ = false;

  base::DictValue options;
  options.Set("session", ToJsonNumber(session_id));
  options.Set("sourceLang", source_lang);
  options.Set("targetLang", target_lang);
  options.Set("htmlMode", html_mode);
  if (resume) {
    options.Set("resume", true);
  }
  options.Set("maxBatch", static_cast<int>(kMaxBatchPieces));
  options.Set("maxBatchChars", static_cast<int>(kMaxBatchChars));
  options.Set("maxPieceChars", static_cast<int>(kMaxPieceChars));

  std::string options_json = base::WriteJson(options).value_or("");
  if (options_json.empty()) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Could not encode translation options.");
    return;
  }

  std::string script;
  if (!script_installed_) {
    script = "if (!globalThis.__openTranslate) {\n" + bundle + "\n}\n";
  }
  script += "globalThis.__openTranslate ? globalThis.__openTranslate.start(" +
            options_json + ") : null;";

  start_timer_.Start(FROM_HERE, kPageOpTimeout,
                     base::BindOnce(&PageSide::OnStartTimeout,
                                    weak_factory_.GetWeakPtr(), session_id));
  remote_->ExecuteOpenTranslateScript(
      bound_document_token_, script,
      base::BindOnce(&PageSide::OnStartResult, weak_factory_.GetWeakPtr(),
                     session_id));
}

void PageSide::ApplyBatch(uint64_t session_id,
                          uint64_t batch_id,
                          std::vector<PageTranslatedPiece> pieces) {
  if (session_id == 0 || session_id != active_session_id_ ||
      !remote_.is_bound() || !script_installed_ || !IsBoundFrameActive()) {
    return;
  }
  if (pieces.empty() || pieces.size() > kMaxBatchPieces) {
    return;
  }

  base::ListValue list;
  for (const auto& piece : pieces) {
    base::DictValue entry;
    entry.Set("id", ToJsonNumber(piece.id));
    entry.Set("text", piece.text);
    list.Append(std::move(entry));
  }

  base::DictValue payload;
  payload.Set("session", ToJsonNumber(session_id));
  payload.Set("batchId", ToJsonNumber(batch_id));
  payload.Set("pieces", std::move(list));

  std::string payload_json = base::WriteJson(payload).value_or("");
  if (payload_json.empty()) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Could not encode translated batch.");
    return;
  }

  const std::string script =
      "globalThis.__openTranslate ? globalThis.__openTranslate.apply(" +
      payload_json + ") : null;";
  apply_timer_.Start(FROM_HERE, kPageOpTimeout,
                     base::BindOnce(&PageSide::OnApplyTimeout,
                                    weak_factory_.GetWeakPtr(), session_id));
  remote_->ExecuteOpenTranslateScript(
      bound_document_token_, script,
      base::BindOnce(&PageSide::OnApplyResult, weak_factory_.GetWeakPtr(),
                     session_id, pieces.size()));
}

void PageSide::Stop() {
  const uint64_t prev_session = active_session_id_;
  active_session_id_ = 0;
  last_batch_id_ = 0;
  next_in_flight_ = false;
  start_timer_.Stop();
  apply_timer_.Stop();
  next_timer_.Stop();
  if (prev_session != 0 && remote_.is_bound() && script_installed_ &&
      IsBoundFrameActive()) {
    remote_->ExecuteOpenTranslateScript(
        bound_document_token_, BuildMethodCall("stop", prev_session),
        base::DoNothing());
  }
}

void PageSide::Revert() {
  const uint64_t target_session =
      active_session_id_ != 0 ? active_session_id_ : last_session_id_;
  active_session_id_ = 0;
  last_session_id_ = 0;
  last_batch_id_ = 0;
  next_in_flight_ = false;
  start_timer_.Stop();
  apply_timer_.Stop();
  next_timer_.Stop();
  if (target_session != 0 && script_installed_) {
    if (!remote_.is_bound() && web_contents()) {
      EnsureBound(web_contents()->GetPrimaryMainFrame());
    }
    if (remote_.is_bound() && IsBoundFrameActive()) {
      remote_->ExecuteOpenTranslateScript(
          bound_document_token_, BuildMethodCall("revert", target_session),
          base::DoNothing());
    }
  }
}

void PageSide::Reset() {
  active_session_id_ = 0;
  last_session_id_ = 0;
  last_batch_id_ = 0;
  script_installed_ = false;
  next_in_flight_ = false;
  start_timer_.Stop();
  apply_timer_.Stop();
  next_timer_.Stop();
  bound_frame_id_ = content::GlobalRenderFrameHostId();
  bound_document_token_ = blink::DocumentToken();
  remote_.reset();
  weak_factory_.InvalidateWeakPtrs();
}

void PageSide::RestoreForDocument(content::RenderFrameHost* frame,
                                  uint64_t session_id,
                                  bool script_installed) {
  Reset();
  if (!frame || !frame->IsRenderFrameLive() || !frame->IsActive() ||
      !script_installed || session_id == 0) {
    return;
  }
  if (!EnsureBound(frame)) {
    return;
  }
  last_session_id_ = session_id;
  script_installed_ = true;
}

void PageSide::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle || !navigation_handle->HasCommitted() ||
      !navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument() ||
      navigation_handle->IsServedFromBackForwardCache()) {
    return;
  }
  Reset();
}

void PageSide::PrimaryMainFrameRenderProcessGone(base::TerminationStatus) {
  Reset();
}

void PageSide::RenderFrameHostStateChanged(
    content::RenderFrameHost* render_frame_host,
    content::RenderFrameHost::LifecycleState /*old_state*/,
    content::RenderFrameHost::LifecycleState new_state) {
  if (!render_frame_host || render_frame_host->GetGlobalId() != bound_frame_id_) {
    return;
  }
  if (new_state != content::RenderFrameHost::LifecycleState::kActive) {
    Reset();
  }
}

void PageSide::RenderFrameDeleted(content::RenderFrameHost* render_frame_host) {
  if (!render_frame_host || render_frame_host->GetGlobalId() != bound_frame_id_) {
    return;
  }
  Reset();
}

bool PageSide::IsBoundFrameActive() const {
  if (!bound_frame_id_) {
    return false;
  }
  content::RenderFrameHost* frame =
      content::RenderFrameHost::FromID(bound_frame_id_);
  return frame && frame->IsRenderFrameLive() && frame->IsActive() &&
         frame->GetDocumentToken() == bound_document_token_;
}

bool PageSide::EnsureBound(content::RenderFrameHost* frame) {
  if (!frame) {
    return false;
  }
  if (remote_.is_bound() && frame->GetGlobalId() == bound_frame_id_ &&
      frame->GetDocumentToken() == bound_document_token_) {
    return true;
  }
  Reset();
  auto* interfaces = frame->GetRemoteAssociatedInterfaces();
  if (!interfaces) {
    return false;
  }
  interfaces->GetInterface(&remote_);
  if (!remote_.is_bound()) {
    return false;
  }
  remote_.set_disconnect_handler(base::BindOnce(
      &PageSide::OnRemoteDisconnected, weak_factory_.GetWeakPtr()));
  bound_frame_id_ = frame->GetGlobalId();
  bound_document_token_ = frame->GetDocumentToken();
  return true;
}

void PageSide::PullNext() {
  if (active_session_id_ == 0 || next_in_flight_ || !remote_.is_bound() ||
      !script_installed_ || !IsBoundFrameActive()) {
    return;
  }
  const uint64_t session_id = active_session_id_;
  next_in_flight_ = true;
  next_timer_.Start(FROM_HERE, kPageNextTimeout,
                    base::BindOnce(&PageSide::OnNextTimeout,
                                   weak_factory_.GetWeakPtr(), session_id));
  remote_->ExecuteOpenTranslateScript(
      bound_document_token_, BuildMethodCall("next", session_id),
      base::BindOnce(&PageSide::OnNextResult, weak_factory_.GetWeakPtr(),
                     session_id));
}

void PageSide::OnStartResult(uint64_t session_id,
                             std::optional<base::Value> result) {
  start_timer_.Stop();
  if (session_id != active_session_id_) {
    return;
  }
  if (!result || !result->is_dict()) {
    if (!IsBoundFrameActive()) {
      Reset();
      return;
    }
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Invalid translation start response from page.");
    return;
  }
  const base::DictValue& dict = result->GetDict();
  if (!MatchesSession(dict, session_id)) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Mismatched translation session from page.");
    return;
  }
  const std::optional<bool> ok = dict.FindBool("ok");
  if (!ok.has_value() || !*ok) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                ReadBoundedError(dict, "Could not start page translation."));
    return;
  }
  uint32_t total_pieces = 0;
  if (!ReadExactUint32(dict, "totalPieces", 0, kMaxTotalPieces,
                       &total_pieces)) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Invalid piece count from page.");
    return;
  }

  script_installed_ = true;
  if (delegate_) {
    delegate_->OnPageProgress(session_id, total_pieces);
  }
  PullNext();
}

void PageSide::OnNextResult(uint64_t session_id,
                            std::optional<base::Value> result) {
  next_timer_.Stop();
  if (session_id != active_session_id_) {
    return;
  }
  next_in_flight_ = false;

  if (!result || !result->is_dict()) {
    if (!IsBoundFrameActive()) {
      Reset();
      return;
    }
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Invalid translation batch from page.");
    return;
  }
  const base::DictValue& dict = result->GetDict();
  if (!MatchesSession(dict, session_id)) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Mismatched translation batch session from page.");
    return;
  }
  const std::optional<bool> done = dict.FindBool("done");
  if (!done.has_value()) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Missing batch completion flag from page.");
    return;
  }
  if (*done) {
    active_session_id_ = 0;
    return;
  }

  uint64_t batch_id = 0;
  if (!ReadExactUint64(dict, "batchId", 1, kMaxSafeInteger, &batch_id) ||
      batch_id <= last_batch_id_) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Invalid translation batch id from page.");
    return;
  }
  const std::optional<bool> html_mode = dict.FindBool("htmlMode");
  if (!html_mode.has_value()) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Invalid htmlMode flag from page.");
    return;
  }
  uint32_t total_pieces = 0;
  if (!ReadExactUint32(dict, "totalPieces", 1, kMaxTotalPieces,
                       &total_pieces)) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Invalid total piece count from page.");
    return;
  }
  const base::ListValue* raw_pieces = dict.FindList("pieces");
  if (!raw_pieces || raw_pieces->empty() ||
      raw_pieces->size() > kMaxBatchPieces) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Invalid piece count in translation batch.");
    return;
  }

  std::vector<PagePiece> pieces;
  pieces.reserve(raw_pieces->size());
  std::set<uint32_t> seen_ids;
  size_t total_bytes = 0;
  size_t total_chars = 0;
  for (const base::Value& item : *raw_pieces) {
    if (!item.is_dict()) {
      FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                  "Invalid piece entry from page.");
      return;
    }
    const base::DictValue& item_dict = item.GetDict();
    uint32_t piece_id = 0;
    if (!ReadExactUint32(item_dict, "id", 0, kMaxPieceId, &piece_id) ||
        !seen_ids.insert(piece_id).second) {
      FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                  "Invalid or duplicate piece id from page.");
      return;
    }
    const std::string* text = item_dict.FindString("text");
    if (!text || text->empty() || text->size() > kMaxPieceBytes) {
      FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                  "Invalid piece text from page.");
      return;
    }
    total_bytes += text->size();
    total_chars += CountUtf8Chars(*text);
    if (total_bytes > kMaxBatchBytes ||
        (raw_pieces->size() > 1 && total_chars > kMaxBatchChars)) {
      FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                  "Translation batch exceeds size limit.");
      return;
    }
    pieces.push_back(PagePiece{piece_id, *text});
  }

  last_batch_id_ = batch_id;
  if (delegate_) {
    delegate_->OnPageBatch(session_id, batch_id, std::move(pieces), *html_mode,
                           total_pieces);
  }
}

void PageSide::OnApplyResult(uint64_t session_id,
                             size_t sent_count,
                             std::optional<base::Value> result) {
  apply_timer_.Stop();
  if (session_id != active_session_id_) {
    return;
  }
  if (!result || !result->is_dict()) {
    if (!IsBoundFrameActive()) {
      Reset();
      return;
    }
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Invalid apply response from page.");
    return;
  }
  const base::DictValue& dict = result->GetDict();
  if (!MatchesSession(dict, session_id)) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Mismatched apply session from page.");
    return;
  }
  const std::optional<bool> ok = dict.FindBool("ok");
  if (!ok.has_value() || !*ok) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                ReadBoundedError(dict, "Could not apply translated batch."));
    return;
  }
  uint32_t applied = 0;
  if (!ReadExactUint32(dict, "applied", 0, static_cast<uint32_t>(sent_count),
                       &applied)) {
    FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
                "Invalid applied count from page.");
    return;
  }
  PullNext();
}

void PageSide::OnStartTimeout(uint64_t session_id) {
  if (session_id != active_session_id_) {
    return;
  }
  FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
              "Page did not respond to translation start.");
}

void PageSide::OnApplyTimeout(uint64_t session_id) {
  if (session_id != active_session_id_) {
    return;
  }
  FailSession(session_id, mojom::TranslateErrorCode::kUnknown,
              "Page did not respond while applying translation.");
}

void PageSide::OnNextTimeout(uint64_t session_id) {
  if (session_id != active_session_id_ || !next_in_flight_) {
    return;
  }
  if (delegate_) {
    delegate_->OnPageNextTimeout(session_id);
  }
}

void PageSide::OnRemoteDisconnected() {
  const uint64_t sid = active_session_id_;
  Reset();
  if (sid != 0 && delegate_) {
    delegate_->OnPageError(sid, mojom::TranslateErrorCode::kUnknown,
                           "Page disconnected during translation.");
  }
}

void PageSide::FailSession(uint64_t session_id,
                           mojom::TranslateErrorCode code,
                           std::string detail) {
  active_session_id_ = 0;
  next_in_flight_ = false;
  start_timer_.Stop();
  apply_timer_.Stop();
  next_timer_.Stop();
  if (delegate_) {
    delegate_->OnPageError(session_id, code, std::move(detail));
  }
}

}  // namespace open_desktop::translate
