#ifndef OPEN_TRANSLATE_PAGE_SIDE_H_
#define OPEN_TRANSLATE_PAGE_SIDE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "open/translate/translate.mojom.h"
#include "third_party/blink/public/common/tokens/tokens.h"

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace open_desktop::translate {

struct PagePiece {
  uint32_t id = 0;
  std::string text;
};

struct PageTranslatedPiece {
  uint32_t id = 0;
  std::string text;
};

// Browser-side driver for the page isolated world
// (ISOLATED_WORLD_ID_OPEN_TRANSLATE). Pulls micro-batches of 8-16 pieces over
// ChromeRenderFrame::ExecuteOpenTranslateScript and applies translated pieces
// back without exposing any browser-bound Mojo interface to the page renderer.
class PageSide : public content::WebContentsObserver {
 public:
  class Delegate {
   public:
    virtual ~Delegate() = default;

    virtual void OnPageBatch(uint64_t session_id,
                             uint64_t batch_id,
                             std::vector<PagePiece> pieces,
                             bool html_mode,
                             uint32_t total_pieces) = 0;
    virtual void OnPageProgress(uint64_t session_id,
                                uint32_t total_pieces) = 0;
    virtual void OnPageError(uint64_t session_id,
                             mojom::TranslateErrorCode code,
                             std::string detail) = 0;
    virtual void OnPageNextTimeout(uint64_t session_id);
  };

  PageSide(content::WebContents* contents, Delegate* delegate);
  ~PageSide() override;
  PageSide(const PageSide&) = delete;
  PageSide& operator=(const PageSide&) = delete;

  void Start(uint64_t session_id,
             std::string_view source_lang,
             std::string_view target_lang,
             bool html_mode,
             bool resume = false);

  void ApplyBatch(uint64_t session_id,
                  uint64_t batch_id,
                  std::vector<PageTranslatedPiece> pieces);

  // Stops pulling and observing while preserving original DOM snapshots for a
  // later Revert().
  void Stop();

  // Stops pulling and restores the exact original DOM and document attributes.
  void Revert();

  // Drops all renderer handles and in-flight waits (navigation, crash, bfcache).
  void Reset();

  // Rebinds to a primary main document restored from back/forward cache so
  // Revert() can restore the original DOM for `session_id`.
  void RestoreForDocument(content::RenderFrameHost* frame,
                          uint64_t session_id,
                          bool script_installed);

  bool script_installed() const { return script_installed_; }

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void RenderFrameHostStateChanged(
      content::RenderFrameHost* render_frame_host,
      content::RenderFrameHost::LifecycleState old_state,
      content::RenderFrameHost::LifecycleState new_state) override;
  void RenderFrameDeleted(
      content::RenderFrameHost* render_frame_host) override;

 private:
  static std::string LoadPageScript();

  bool IsBoundFrameActive() const;
  bool EnsureBound(content::RenderFrameHost* frame);
  void PullNext();
  void OnStartResult(uint64_t session_id, std::optional<base::Value> result);
  void OnNextResult(uint64_t session_id, std::optional<base::Value> result);
  void OnApplyResult(uint64_t session_id,
                     size_t sent_count,
                     std::optional<base::Value> result);
  void OnStartTimeout(uint64_t session_id);
  void OnApplyTimeout(uint64_t session_id);
  void OnNextTimeout(uint64_t session_id);
  void OnRemoteDisconnected();
  void FailSession(uint64_t session_id,
                   mojom::TranslateErrorCode code,
                   std::string detail);

  raw_ptr<Delegate> delegate_;
  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> remote_;
  content::GlobalRenderFrameHostId bound_frame_id_;
  blink::DocumentToken bound_document_token_;

  uint64_t active_session_id_ = 0;
  uint64_t last_session_id_ = 0;
  uint64_t last_batch_id_ = 0;
  bool script_installed_ = false;
  bool next_in_flight_ = false;
  base::OneShotTimer start_timer_;
  base::OneShotTimer apply_timer_;
  base::OneShotTimer next_timer_;

  base::WeakPtrFactory<PageSide> weak_factory_{this};
};

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_PAGE_SIDE_H_
