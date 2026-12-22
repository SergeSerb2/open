#ifndef OPEN_TRANSLATE_CONTROLLER_H_
#define OPEN_TRANSLATE_CONTROLLER_H_

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "components/translate/core/browser/translate_driver.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/translate/backends.h"
#include "open/translate/translate.mojom.h"

class Profile;

namespace content {
class NavigationHandle;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace open_desktop::translate {

// Per-tab coordinator for on-device page translation.
// Bridges the page isolated world (TranslatePage/TranslatePageHost), the
// sandboxed engine host (EngineBackend), the verified model store
// (ModelBackend), and the small translate bar overlay
// (TranslateBarPage/TranslateBarHandler).
class TranslateController
    : public content::WebContentsUserData<TranslateController>,
      public content::WebContentsObserver,
      public ::translate::TranslateDriver::LanguageDetectionObserver,
      public mojom::TranslatePageHost,
      public mojom::TranslateBarHandler {
 public:
  class Observer : public base::CheckedObserver {
   public:
    virtual void OnTranslateStateChanged(
        content::WebContents* contents,
        const mojom::TranslateBarModel& model) {}
    virtual void OnTranslateBarRequested(content::WebContents* contents) {}
    virtual void OnTranslateBarDismissed(content::WebContents* contents) {}
    virtual void OnTranslateBarSolidRects(
        content::WebContents* contents,
        const std::vector<mojom::SolidRectPtr>& rects) {}
  };

  ~TranslateController() override;
  TranslateController(const TranslateController&) = delete;
  TranslateController& operator=(const TranslateController&) = delete;

  // Frame binder registered in chrome_browser_interface_binders.cc.
  // Binds only for primary main HTTP(S) frames when the feature is configured.
  static void BindPageHost(
      content::RenderFrameHost* frame,
      mojo::PendingReceiver<mojom::TranslatePageHost> receiver);

  void BindBarHandler(
      mojo::PendingReceiver<mojom::TranslateBarHandler> receiver);

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Triggered from omnibox icon, context menu, or IDC_SHOW_TRANSLATE.
  void ShowBar();

  mojom::TranslateState state() const { return state_; }
  const std::string& detected_language() const { return detected_lang_; }
  const std::string& source_language() const { return source_lang_; }
  const std::string& target_language() const { return target_lang_; }
  mojom::TranslateBarModelPtr BuildBarModel() const;

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

  // translate::TranslateDriver::LanguageDetectionObserver:
  void OnTranslateDriverDestroyed(
      ::translate::TranslateDriver* driver) override;
  void OnLanguageDetermined(
      const ::translate::LanguageDetectionDetails& details) override;

  // mojom::TranslatePageHost:
  void AttachPage(mojo::PendingRemote<mojom::TranslatePage> page) override;
  void TranslateBatch(uint64_t session_id,
                      uint64_t batch_id,
                      std::vector<mojom::TranslatePiecePtr> pieces,
                      bool html_mode) override;
  void ReportProgress(uint64_t session_id,
                      uint32_t completed_pieces,
                      uint32_t total_pieces) override;
  void ReportError(uint64_t session_id,
                   mojom::TranslateErrorCode code,
                   const std::string& detail) override;

  // mojom::TranslateBarHandler:
  void Observe(mojo::PendingRemote<mojom::TranslateBarPage> page) override;
  void SetSolidRects(std::vector<mojom::SolidRectPtr> rects) override;
  void SelectLanguages(const std::string& source_lang,
                       const std::string& target_lang) override;
  void Translate() override;
  void ConfirmDownload() override;
  void CancelDownload() override;
  void ShowOriginal() override;
  void Retry() override;
  void SetAlwaysTranslateLanguage(bool enabled) override;
  void SetNeverTranslateLanguage(bool enabled) override;
  void SetNeverTranslateSite(bool enabled) override;
  void Dismiss() override;

 private:
  friend class content::WebContentsUserData<TranslateController>;
  explicit TranslateController(content::WebContents* contents);

  struct PendingSubBatch {
    uint64_t session_id = 0;
    uint64_t batch_id = 0;
    uint64_t engine_request_id = 0;
    std::vector<uint32_t> piece_ids;
  };

  Profile* GetProfile() const;
  bool IsPrivateWindow() const;
  std::string CurrentPageHost() const;
  void ObserveTranslateDriver();
  void ResetForNavigation();
  void CancelActiveWork();
  void RequestPlan(bool auto_proceed);
  void OnPairPlanned(uint64_t plan_token,
                     bool auto_proceed,
                     PairPlan plan,
                     mojom::TranslateErrorCode error,
                     std::string detail);
  void StartDownload();
  void OnDownloadProgress(uint64_t download_token,
                          uint64_t downloaded_bytes,
                          uint64_t total_bytes);
  void OnDownloadDone(uint64_t download_token,
                      mojom::TranslateErrorCode error,
                      std::string detail);
  void BeginTranslating();
  void DispatchSubBatch(uint64_t session_id,
                        uint64_t batch_id,
                        std::vector<uint32_t> ids,
                        std::vector<std::string> texts,
                        bool html_mode);
  void OnEngineBatchResult(uint64_t local_id,
                           mojom::TranslateBatchResultPtr result);
  void Fail(mojom::TranslateErrorCode code, std::string message);
  void NotifyBar();

  mojom::TranslateState state_ = mojom::TranslateState::kNone;
  mojom::TranslateErrorCode error_code_ = mojom::TranslateErrorCode::kNone;
  std::string error_message_;

  std::string detected_lang_;
  std::string source_lang_;
  std::string target_lang_;

  PairPlan current_plan_;
  uint64_t plan_token_ = 0;
  uint64_t download_token_ = 0;
  uint64_t active_download_id_ = 0;
  uint64_t next_dispatch_id_ = 0;
  uint64_t downloaded_bytes_ = 0;
  float download_progress_ = 0.0f;

  uint64_t session_id_ = 0;
  uint32_t translated_pieces_ = 0;
  uint32_t total_pieces_ = 0;
  bool pending_page_start_ = false;
  bool bar_open_ = false;

  std::map<uint64_t, PendingSubBatch> in_flight_requests_;

  base::ScopedObservation<::translate::TranslateDriver,
                          ::translate::TranslateDriver::LanguageDetectionObserver>
      driver_observation_{this};

  mojo::Receiver<mojom::TranslatePageHost> page_host_receiver_{this};
  mojo::Remote<mojom::TranslatePage> page_remote_;

  mojo::Receiver<mojom::TranslateBarHandler> bar_handler_receiver_{this};
  mojo::Remote<mojom::TranslateBarPage> bar_page_remote_;

  base::ObserverList<Observer> observers_;
  base::WeakPtrFactory<TranslateController> weak_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_CONTROLLER_H_
