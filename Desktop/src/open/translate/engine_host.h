#ifndef OPEN_TRANSLATE_ENGINE_HOST_H_
#define OPEN_TRANSLATE_ENGINE_HOST_H_

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/translate/backends.h"
#include "open/translate/translate.mojom.h"

class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace open_desktop::translate {

// Registers TranslateEngineHost as the profile EngineBackend factory and wires
// TranslateEngineUI's feature-availability check. Call once during startup.
void RegisterEngineBackend();

// Profile-scoped owner of the hidden chrome-untrusted://open-translate-engine/
// WebContents. Spawns lazily on first translation request, streams verified
// WASM and model bytes read-only over Mojo BigBuffer, and destroys the hidden
// WebContents after 60 seconds of idle time for 0 MiB idle RAM.
class TranslateEngineHost : public EngineBackend,
                            public mojom::TranslateEngineHost,
                            public content::WebContentsObserver {
 public:
  static std::unique_ptr<EngineBackend> Create(Profile* profile);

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

  // mojom::TranslateEngineHost:
  void Ready(mojo::PendingRemote<mojom::TranslateEngine> engine) override;
  void FetchWasm(FetchWasmCallback callback) override;
  void FetchModelFiles(const std::string& pair,
                       FetchModelFilesCallback callback) override;

  // content::WebContentsObserver:
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

 private:
  struct PendingRequest {
    PendingRequest();
    PendingRequest(PendingRequest&&);
    PendingRequest& operator=(PendingRequest&&);
    ~PendingRequest();

    uint64_t request_id = 0;
    std::vector<std::string> legs;
    std::vector<std::string> pieces;
    bool html_mode = true;
    base::OnceCallback<void(mojom::TranslateBatchResultPtr)> callback;
  };

  void EnsureWebContents();
  void FlushPending();
  void DispatchToEngine(PendingRequest req);
  void OnBatchFinished(uint64_t request_id,
                       mojom::TranslateBatchResultPtr result);
  void OnEngineDisconnected();
  void FailAllInFlight(const std::string& error);
  void ArmIdleTimerIfQuiet();
  void OnIdleTimeout();
  void DestroyWebContents();

  raw_ptr<Profile> profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  mojo::Remote<mojom::TranslateEngine> engine_remote_;

  uint64_t next_request_id_ = 1;
  std::deque<PendingRequest> pending_;
  std::map<uint64_t, base::OnceCallback<void(mojom::TranslateBatchResultPtr)>>
      in_flight_;
  base::OneShotTimer idle_timer_;
  base::WeakPtrFactory<TranslateEngineHost> weak_factory_{this};
};

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_ENGINE_HOST_H_
