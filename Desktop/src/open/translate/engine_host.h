#ifndef OPEN_TRANSLATE_ENGINE_HOST_H_
#define OPEN_TRANSLATE_ENGINE_HOST_H_

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/translate/backends.h"
#include "open/translate/translate.mojom.h"

class Profile;

namespace content {
class NavigationThrottleRegistry;
class WebContents;
}  // namespace content

namespace open_desktop::translate {

// Registers TranslateEngineHost as the profile EngineBackend factory and wires
// TranslateEngineUI's feature-availability check. Call once during startup.
void RegisterEngineBackend();

// Profile-scoped owner of the hidden chrome-untrusted://open-translate-engine/
// WebContents.
// - Locks down the engine WebContents so it can never navigate away, open a
//   new window, show a dialog, or start a download.
// - Spawns lazily on first request, streams verified WASM and model bytes
//   read-only over Mojo BigBuffer, and destroys after 60 s idle (0 MiB RAM).
// - Enforces ready and per-batch timeouts and retries failed batches at most
//   once on a fresh engine renderer before returning an error (kEngineCrashed).
class TranslateEngineHost : public EngineBackend,
                            public mojom::TranslateEngineHost,
                            public content::WebContentsObserver,
                            public content::WebContentsDelegate,
                            public ProfileObserver {
 public:
  static std::unique_ptr<EngineBackend> Create(Profile* profile);

  // Blocks every navigation on an engine WebContents other than its initial
  // browser-initiated load of chrome-untrusted://open-translate-engine/.
  static void MaybeAddNavigationThrottle(
      content::NavigationThrottleRegistry& registry);

  explicit TranslateEngineHost(Profile* profile);
  ~TranslateEngineHost() override;

  TranslateEngineHost(const TranslateEngineHost&) = delete;
  TranslateEngineHost& operator=(const TranslateEngineHost&) = delete;

  // EngineBackend:
  uint64_t TranslateBatch(
      std::vector<std::string> legs,
      std::vector<std::string> pieces,
      bool html_mode,
      base::OnceCallback<void(mojom::TranslateBatchResultPtr)> callback)
      override;
  void CancelRequest(uint64_t request_id) override;
  void CancelAll() override;
  void TeardownNow() override;
  bool SimulateCrashForTesting() override;

  // mojom::TranslateEngineHost:
  void Ready(mojo::PendingRemote<mojom::TranslateEngine> engine) override;
  void FetchWasm(FetchWasmCallback callback) override;
  void FetchModelFiles(const std::string& pair,
                       FetchModelFilesCallback callback) override;

  // content::WebContentsObserver:
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

  // content::WebContentsDelegate:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override;
  bool ShouldAllowRendererInitiatedCrossProcessNavigation(
      bool is_outermost_main_frame_navigation) override;
  bool IsWebContentsCreationOverridden(
      content::RenderFrameHost* opener,
      content::SiteInstance* source_site_instance,
      content::mojom::WindowContainerType window_container_type,
      const GURL& opener_url,
      const std::string& frame_name,
      const GURL& target_url) override;
  content::WebContents* CreateCustomWebContents(
      content::RenderFrameHost* opener,
      content::SiteInstance* source_site_instance,
      bool is_new_browsing_instance,
      const GURL& opener_url,
      const std::string& frame_name,
      const GURL& target_url,
      WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      const content::StoragePartitionConfig& partition_config,
      content::SessionStorageNamespaceHandle* session_storage_namespace)
      override;
  content::WebContents* AddNewContents(
      content::WebContents* source,
      std::unique_ptr<content::WebContents> new_contents,
      const GURL& target_url,
      WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      bool user_gesture,
      bool* was_blocked) override;
  void CanDownload(const GURL& url,
                   const std::string& request_method,
                   base::OnceCallback<void(bool)> callback) override;
  content::JavaScriptDialogManager* GetJavaScriptDialogManager(
      content::WebContents* source) override;
  void RunFileChooser(
      content::RenderFrameHost* render_frame_host,
      scoped_refptr<content::FileSelectListener> listener,
      const blink::mojom::FileChooserParams& params) override;

 private:
  class SilentDialogManager : public content::JavaScriptDialogManager {
   public:
    void RunJavaScriptDialog(content::WebContents* web_contents,
                             content::RenderFrameHost* render_frame_host,
                             content::JavaScriptDialogType dialog_type,
                             const std::u16string& message_text,
                             const std::u16string& default_prompt_text,
                             DialogClosedCallback callback,
                             bool* did_suppress_message) override;
    void RunBeforeUnloadDialog(content::WebContents* web_contents,
                               content::RenderFrameHost* render_frame_host,
                               bool is_reload,
                               DialogClosedCallback callback) override;
    void CancelDialogs(content::WebContents* web_contents,
                       bool reset_state) override;
  };

  struct PendingRequest {
    PendingRequest();
    PendingRequest(PendingRequest&&);
    PendingRequest& operator=(PendingRequest&&);
    ~PendingRequest();

    uint64_t request_id = 0;
    std::vector<std::string> legs;
    std::vector<std::string> pieces;
    bool html_mode = true;
    bool retried = false;
    base::OnceCallback<void(mojom::TranslateBatchResultPtr)> callback;
  };

  void EnsureWebContents();
  void MaybeDispatchNext();
  void DispatchToEngine(PendingRequest req);
  void OnModelFilesRead(uint64_t generation,
                        FetchModelFilesCallback callback,
                        mojom::TranslateModelBuffersPtr buffers);
  void OnBatchFinished(uint64_t request_id,
                       mojom::TranslateBatchResultPtr result);
  void OnReadyTimeout();
  void OnModelLoadTimeout();
  void OnBatchTimeout();
  void OnEngineDisconnected();
  void HandleEngineFailure(const std::string& error);
  void PauseComputeTimer();
  void ResumeComputeTimer(base::TimeDelta extra_allowance);
  void StopBatchTimers();
  void ArmIdleTimerIfQuiet();
  void OnIdleTimeout();
  void DestroyWebContents();

  raw_ptr<Profile> profile_;
  bool profile_shutting_down_ = false;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  std::unique_ptr<content::WebContents> web_contents_;
  SilentDialogManager dialog_manager_;
  mojo::Remote<mojom::TranslateEngine> engine_remote_;

  uint64_t engine_generation_ = 0;
  uint64_t next_request_id_ = 1;
  std::deque<PendingRequest> pending_;
  std::optional<PendingRequest> active_;
  size_t active_model_fetches_ = 0;
  base::TimeTicks batch_timer_started_at_;
  base::TimeDelta batch_timer_budget_;
  base::TimeDelta batch_remaining_budget_;
  base::OneShotTimer ready_timer_;
  base::OneShotTimer model_load_timer_;
  base::OneShotTimer batch_timer_;
  base::OneShotTimer idle_timer_;
  base::WeakPtrFactory<TranslateEngineHost> weak_factory_{this};
};

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_ENGINE_HOST_H_
