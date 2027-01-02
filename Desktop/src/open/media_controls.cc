// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/media/ZenMediaController.sys.mjs (commit a9b6d24f)

#include "open/media_controls.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/escape.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/webrtc/media_capture_indicator.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/media_player_id.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/peer_connection_tracker_host_observer.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "services/media_session/public/cpp/media_position.h"
#include "services/media_session/public/mojom/media_session.mojom.h"

namespace open_desktop::media_controls {
namespace {

constexpr int kMaxStackedCards = 3;
constexpr double kLivestreamDurationSeconds = 900000.0;
constexpr base::TimeDelta kShortSoundDelay = base::Milliseconds(1000);
constexpr base::TimeDelta kTabSwitchDelay = base::Milliseconds(500);

std::optional<std::string> FaviconForTab(tabs::TabInterface* tab) {
  if (!tab) {
    return std::nullopt;
  }
  const auto& data = OpenTabData::From(tab);
  if (data.icon().starts_with("data:image/")) {
    return data.icon();
  }
  auto* contents = tab->GetContents();
  if (!contents) {
    return std::nullopt;
  }
  auto* entry = contents->GetController().GetVisibleEntry();
  if (entry && entry->GetFavicon().valid &&
      !entry->GetFavicon().url.is_empty() &&
      tab->GetURL().SchemeIsHTTPOrHTTPS()) {
    return "chrome://favicon2/?size=16&forceEmptyDefaultFavicon=1&pageUrl=" +
           base::EscapeQueryParamValue(tab->GetURL().spec(), false);
  }
  return std::nullopt;
}

class PeerConnectionRegistry
    : public base::RefCounted<PeerConnectionRegistry>,
      public content::PeerConnectionTrackerHostObserver {
 public:
  static scoped_refptr<PeerConnectionRegistry> Acquire() {
    if (instance_) {
      return base::WrapRefCounted(instance_);
    }
    auto created = base::MakeRefCounted<PeerConnectionRegistry>();
    instance_ = created.get();
    return created;
  }

  base::CallbackListSubscription Observe(
      base::RepeatingCallback<void(content::WebContents*)> callback) {
    return changed_.Add(std::move(callback));
  }

  bool HasActive(content::WebContents* web_contents) {
    if (!web_contents) {
      return false;
    }
    bool found = false;
    std::erase_if(connections_, [&](const auto& pair) {
      if (!pair.second) {
        return true;
      }
      if (pair.second.get() == web_contents) {
        found = true;
      }
      return false;
    });
    return found;
  }

  void OnFrameDeleted(content::GlobalRenderFrameHostId rfh_id) {
    base::WeakPtr<content::WebContents> affected;
    std::erase_if(connections_, [&](const auto& pair) {
      if (pair.first.first == rfh_id) {
        if (!affected && pair.second) {
          affected = pair.second;
        }
        return true;
      }
      return !pair.second;
    });
    if (affected) {
      changed_.Notify(affected.get());
    }
  }

 private:
  friend class base::RefCounted<PeerConnectionRegistry>;
  using Key = std::pair<content::GlobalRenderFrameHostId, int>;

  ~PeerConnectionRegistry() override {
    if (instance_ == this) {
      instance_ = nullptr;
    }
  }

  void OnPeerConnectionAdded(content::GlobalRenderFrameHostId rfh_id,
                             int lid,
                             base::ProcessId,
                             const std::string&,
                             const std::string&) override {
    auto* rfh = content::RenderFrameHost::FromID(rfh_id);
    auto* web_contents =
        rfh ? content::WebContents::FromRenderFrameHost(rfh) : nullptr;
    if (!web_contents) {
      return;
    }
    connections_[Key{rfh_id, lid}] = web_contents->GetWeakPtr();
    changed_.Notify(web_contents);
  }

  void OnPeerConnectionRemoved(content::GlobalRenderFrameHostId rfh_id,
                               int lid) override {
    auto it = connections_.find(Key{rfh_id, lid});
    if (it == connections_.end()) {
      return;
    }
    auto affected = it->second;
    connections_.erase(it);
    if (affected) {
      changed_.Notify(affected.get());
    }
  }

  void OnPeerConnectionUpdated(content::GlobalRenderFrameHostId rfh_id,
                               int lid,
                               const std::string& type,
                               const std::string&) override {
    if (type == "close") {
      OnPeerConnectionRemoved(rfh_id, lid);
    }
  }

  static inline PeerConnectionRegistry* instance_ = nullptr;
  std::map<Key, base::WeakPtr<content::WebContents>> connections_;
  base::RepeatingCallbackList<void(content::WebContents*)> changed_;
};

}  // namespace

CardSnapshot::CardSnapshot() = default;
CardSnapshot::CardSnapshot(const CardSnapshot&) = default;
CardSnapshot::CardSnapshot(CardSnapshot&&) = default;
CardSnapshot& CardSnapshot::operator=(const CardSnapshot&) = default;
CardSnapshot& CardSnapshot::operator=(CardSnapshot&&) = default;
CardSnapshot::~CardSnapshot() = default;

DEFINE_USER_DATA(MediaControlsController);

class MediaControlsController::SharingObserver
    : public webrtc::MediaCaptureIndicator::Observer {
 public:
  explicit SharingObserver(MediaControlsController* controller)
      : controller_(controller),
        peer_connections_(PeerConnectionRegistry::Acquire()) {
    if (auto* dispatcher = MediaCaptureDevicesDispatcher::GetInstance()) {
      indicator_ = dispatcher->GetMediaStreamCaptureIndicator();
      if (indicator_) {
        indicator_->AddObserver(this);
      }
    }
    peer_subscription_ = peer_connections_->Observe(
        base::BindRepeating(&MediaControlsController::RefreshSharingFor,
                            base::Unretained(controller_)));
  }

  ~SharingObserver() override {
    peer_subscription_ = {};
    if (indicator_) {
      indicator_->RemoveObserver(this);
    }
  }

  MediaStreamCaptureIndicator* indicator() const { return indicator_.get(); }

  bool HasActivePeerConnection(content::WebContents* web_contents) {
    return peer_connections_->HasActive(web_contents);
  }

  void OnFrameDeleted(content::GlobalRenderFrameHostId rfh_id) {
    peer_connections_->OnFrameDeleted(rfh_id);
  }

 private:
  void OnIsCapturingVideoChanged(content::WebContents* web_contents,
                                 bool) override {
    controller_->RefreshSharingFor(web_contents);
  }
  void OnIsCapturingAudioChanged(content::WebContents* web_contents,
                                 bool) override {
    controller_->RefreshSharingFor(web_contents);
  }

  raw_ptr<MediaControlsController> controller_;
  scoped_refptr<MediaStreamCaptureIndicator> indicator_;
  scoped_refptr<PeerConnectionRegistry> peer_connections_;
  base::CallbackListSubscription peer_subscription_;
};

class MediaControlsController::TabWatcher
    : public content::WebContentsObserver,
      public media_session::mojom::MediaSessionObserver {
 public:
  TabWatcher(MediaControlsController* controller, tabs::TabInterface* tab)
      : content::WebContentsObserver(tab->GetContents()),
        controller_(controller),
        tab_(tab),
        discarded_(tab->RegisterWillDiscardContents(
            base::BindRepeating(&TabWatcher::OnWillDiscard,
                                base::Unretained(this)))) {
    // A move attaches after the original MediaStartedPlaying events. Avoid
    // eagerly allocating MediaSessionImpl on silent tabs: inspect an existing
    // session via GetIfExists and bind only when media is active or in PiP.
    if (auto* session =
            content::MediaSession::GetIfExists(tab->GetContents())) {
      auto info = session->GetMediaSessionInfoSync();
      using AudioVideo = media_session::mojom::MediaAudioVideoState;
      const bool playing_audio =
          web_contents()->IsCurrentlyAudible() ||
          (info &&
           info->playback_state ==
               media_session::mojom::MediaPlaybackState::kPlaying &&
           info->audio_video_states &&
           std::ranges::any_of(*info->audio_video_states, [](AudioVideo state) {
             return state == AudioVideo::kAudioOnly ||
                    state == AudioVideo::kAudioVideo;
           }));
      const bool in_pip =
          info && info->picture_in_picture_state ==
                      media_session::mojom::MediaPictureInPictureState::
                          kInPictureInPicture;
      if (playing_audio || in_pip) {
        BindMediaSession(session, info.get());
        if (playing_audio) {
          attached_playing_ = true;
          OnPlaybackChanged(true);
        }
      }
    } else if (web_contents()->IsCurrentlyAudible()) {
      attached_playing_ = true;
      OnPlaybackChanged(true);
    }
  }

  ~TabWatcher() override = default;

  tabs::TabInterface* tab() const { return tab_; }
  bool has_card() const { return has_card_; }
  bool visible() const { return visible_ && !IsPipOrFullscreen(); }
  bool playing() const { return playing_; }
  bool muted() const {
    return web_contents() ? web_contents()->IsAudioMuted() : false;
  }
  uint64_t order_seq() const { return order_seq_; }

  bool has_sharing_card() const { return has_sharing_card_; }
  uint64_t sharing_order_seq() const { return sharing_order_seq_; }
  bool has_mic() const { return has_mic_; }
  bool has_camera() const { return has_camera_; }
  bool mic_muted() const { return mic_muted_; }
  bool camera_muted() const { return camera_muted_; }

  bool IsPipOrFullscreen() const {
    return in_pip_ || (web_contents() &&
                       (web_contents()->HasPictureInPictureVideo() ||
                        web_contents()->IsFullscreen()));
  }

  std::string title() const {
    if (!metadata_title_.empty()) {
      return metadata_title_;
    }
    return TabTitle();
  }

  std::string TabTitle() const {
    return web_contents() ? base::UTF16ToUTF8(web_contents()->GetTitle()) : "";
  }

  const std::string& artist() const { return metadata_artist_; }

  bool HasAction(media_session::mojom::MediaSessionAction action) const {
    return actions_.contains(action);
  }

  const std::optional<media_session::MediaPosition>& position() const {
    return position_;
  }

  void DismissCard() {
    reveal_timer_.Stop();
    short_sound_timer_.Stop();
    const bool changed = has_card_ || visible_;
    has_card_ = false;
    visible_ = false;
    if (changed) {
      controller_->NotifyChanged();
    }
  }

  void DismissSharingCard(bool dismissed_by_user = false) {
    if (dismissed_by_user) {
      sharing_dismissed_ = true;
    }
    if (!has_sharing_card_) {
      return;
    }
    has_sharing_card_ = false;
    controller_->NotifyChanged();
  }

  void UpdateSharing(bool has_mic, bool has_camera, bool has_peer_connection) {
    // Zen requires an active peer connection plus camera or mic capture
    // (ZenMediaController.sys.mjs:592-631).
    const bool active = controller_->controls_enabled() &&
                        has_peer_connection && (has_mic || has_camera);
    bool changed = (has_mic_ != has_mic) || (has_camera_ != has_camera);
    has_mic_ = has_mic;
    has_camera_ = has_camera;
    if (!active) {
      sharing_dismissed_ = false;
    }
    if (active && !has_sharing_card_ && !sharing_dismissed_) {
      has_sharing_card_ = true;
      sharing_order_seq_ = controller_->NextOrderSeq();
      // Never stack a playback card beside a sharing card for the same tab
      // (ZenMediaController.sys.mjs:584).
      if (has_card_) {
        reveal_timer_.Stop();
        short_sound_timer_.Stop();
        has_card_ = false;
        visible_ = false;
      }
      changed = true;
    } else if (!active && has_sharing_card_) {
      has_sharing_card_ = false;
      changed = true;
    }
    if (active) {
      EnsureMediaSessionBound();
    }
    if (changed) {
      controller_->NotifyChanged();
    }
  }

  void OnTabActivated() {
    reveal_timer_.Stop();
    if (visible_) {
      visible_ = false;
      controller_->NotifyChanged();
    }
  }

  void OnTabBackgrounded() {
    if (!controller_->controls_enabled() || !has_card_ || !playing_ ||
        visible_ || IsPipOrFullscreen()) {
      return;
    }
    if (!short_sound_timer_.IsRunning() && !reveal_timer_.IsRunning()) {
      reveal_timer_.Start(
          FROM_HERE, kTabSwitchDelay,
          base::BindOnce(&TabWatcher::OnRevealTimer, base::Unretained(this)));
    }
  }

  void RefreshPipOrFullscreenVisibility() {
    if (!has_card_) {
      return;
    }
    if (IsPipOrFullscreen()) {
      reveal_timer_.Stop();
      if (visible_) {
        visible_ = false;
        controller_->NotifyChanged();
      }
      return;
    }
    if (controller_->controls_enabled() && playing_ && !tab_->IsActivated() &&
        !short_sound_timer_.IsRunning() && !visible_) {
      visible_ = true;
      controller_->NotifyChanged();
    }
  }

 private:
  void BindMediaSession(
      content::MediaSession* session,
      const media_session::mojom::MediaSessionInfo* existing_info = nullptr) {
    if (!session) {
      return;
    }
    receiver_.reset();
    session->AddObserver(receiver_.BindNewPipeAndPassRemote());
    const auto& meta = session->GetMediaSessionMetadata();
    metadata_title_ = base::UTF16ToUTF8(meta.title);
    metadata_artist_ = base::UTF16ToUTF8(meta.artist);
    auto actions = session->GetMediaSessionActionsSync();
    actions_ = base::flat_set<media_session::mojom::MediaSessionAction>(
        actions.begin(), actions.end());
    position_ = session->GetMediaSessionPosition();
    media_session::mojom::MediaSessionInfoPtr fetched_info;
    const auto* info = existing_info;
    if (!info) {
      fetched_info = session->GetMediaSessionInfoSync();
      info = fetched_info.get();
    }
    if (info) {
      in_pip_ = info->picture_in_picture_state ==
                media_session::mojom::MediaPictureInPictureState::
                    kInPictureInPicture;
      mic_muted_ =
          info->microphone_state == media_session::mojom::MicrophoneState::kMuted;
      camera_muted_ =
          info->camera_state == media_session::mojom::CameraState::kTurnedOff;
    }
  }

  void EnsureMediaSessionBound() {
    if (receiver_.is_bound() || !web_contents()) {
      return;
    }
    if (auto* session = content::MediaSession::GetIfExists(web_contents())) {
      BindMediaSession(session);
    }
  }

  void OnWillDiscard(tabs::TabInterface*,
                     content::WebContents*,
                     content::WebContents* replacement) {
    ResetSession();
    Observe(replacement);
  }

  void ResetSession() {
    DismissCard();
    DismissSharingCard();
    sharing_dismissed_ = false;
    receiver_.reset();
    active_audio_players_.clear();
    attached_playing_ = false;
    playing_ = false;
    in_pip_ = false;
    mic_muted_ = false;
    camera_muted_ = false;
    metadata_title_.clear();
    metadata_artist_.clear();
    actions_.clear();
    position_.reset();
  }

  void PrimaryPageChanged(content::Page&) override { ResetSession(); }

  void OnPlaybackChanged(bool now_playing) {
    const bool was_playing = playing_;
    playing_ = now_playing;
    if (!controller_->controls_enabled()) {
      DismissCard();
      return;
    }
    if (!now_playing && short_sound_timer_.IsRunning()) {
      DismissCard();
      return;
    }
    if (now_playing && !was_playing) {
      if (has_sharing_card_) {
        return;
      }
      if (has_card_) {
        if (!tab_->IsActivated()) {
          OnTabBackgrounded();
        }
        controller_->NotifyChanged();
        return;
      }
      has_card_ = true;
      order_seq_ = controller_->NextOrderSeq();
      short_sound_timer_.Start(FROM_HERE, kShortSoundDelay,
                               base::BindOnce(&TabWatcher::OnShortSoundTimer,
                                              base::Unretained(this)));
      controller_->NotifyChanged();
      return;
    }
    if (was_playing != now_playing) {
      controller_->NotifyChanged();
    }
  }

  void OnShortSoundTimer() {
    if (!controller_->controls_enabled() || !playing_) {
      if (!playing_) {
        DismissCard();
      }
      return;
    }
    if (!tab_->IsActivated() && !IsPipOrFullscreen()) {
      visible_ = true;
      controller_->NotifyChanged();
    }
  }

  void OnRevealTimer() {
    if (!controller_->controls_enabled() || !has_card_ || !playing_ ||
        tab_->IsActivated() || IsPipOrFullscreen()) {
      return;
    }
    visible_ = true;
    controller_->NotifyChanged();
  }

  // media_session::mojom::MediaSessionObserver:
  void MediaSessionInfoChanged(
      media_session::mojom::MediaSessionInfoPtr info) override {
    // A session may describe a video-only or inactive player. Audio player
    // events are the source of playback state, including concurrent players.
    if (!info ||
        info->state ==
            media_session::mojom::MediaSessionInfo::SessionState::kInactive) {
      if (active_audio_players_.empty() && !(attached_playing_ && muted())) {
        attached_playing_ = false;
        playing_ = false;
        DismissCard();
      }
      return;
    }
    const bool pip =
        info->picture_in_picture_state ==
        media_session::mojom::MediaPictureInPictureState::kInPictureInPicture;
    if (pip != in_pip_) {
      in_pip_ = pip;
      RefreshPipOrFullscreenVisibility();
    }
    mic_muted_ =
        info->microphone_state == media_session::mojom::MicrophoneState::kMuted;
    camera_muted_ =
        info->camera_state == media_session::mojom::CameraState::kTurnedOff;
    if (has_card_ || has_sharing_card_) {
      controller_->NotifyChanged();
    }
  }

  void MediaSessionMetadataChanged(
      const std::optional<media_session::MediaMetadata>& metadata) override {
    if (metadata.has_value()) {
      metadata_title_ = base::UTF16ToUTF8(metadata->title);
      metadata_artist_ = base::UTF16ToUTF8(metadata->artist);
    } else {
      metadata_title_.clear();
      metadata_artist_.clear();
    }
    if (has_card_) {
      controller_->NotifyChanged();
    }
  }

  void MediaSessionActionsChanged(
      const std::vector<media_session::mojom::MediaSessionAction>& actions)
      override {
    actions_ = base::flat_set<media_session::mojom::MediaSessionAction>(
        actions.begin(), actions.end());
    if (has_card_ || has_sharing_card_) {
      controller_->NotifyChanged();
    }
  }

  void MediaSessionImagesChanged(
      const base::flat_map<media_session::mojom::MediaSessionImageType,
                           std::vector<media_session::MediaImage>>&) override {}

  void MediaSessionPositionChanged(
      const std::optional<media_session::MediaPosition>& position) override {
    position_ = position;
    if (has_card_) {
      controller_->NotifyChanged();
    }
  }

  // content::WebContentsObserver:
  void MediaSessionCreated(content::MediaSession* session) override {
    if (!session || receiver_.is_bound()) {
      return;
    }
    BindMediaSession(session);
    if (has_card_ || has_sharing_card_) {
      controller_->NotifyChanged();
    }
  }

  void MediaStartedPlaying(const MediaPlayerInfo& media_info,
                           const content::MediaPlayerId& id) override {
    if (media_info.has_audio) {
      EnsureMediaSessionBound();
      active_audio_players_.insert(id);
      OnPlaybackChanged(true);
    }
  }

  void MediaStoppedPlaying(const MediaPlayerInfo& media_info,
                           const content::MediaPlayerId& id,
                           WebContentsObserver::MediaStoppedReason) override {
    if (!active_audio_players_.erase(id) && media_info.has_audio) {
      attached_playing_ = false;
    }
    if (!attached_playing_ && active_audio_players_.empty()) {
      OnPlaybackChanged(false);
    }
  }

  void OnAudioStateChanged(bool audible) override {
    if (audible) {
      EnsureMediaSessionBound();
    }
    controller_->NotifyChanged();
  }

  void DidUpdateAudioMutingState(bool) override {
    controller_->NotifyChanged();
  }

  void RenderFrameDeleted(content::RenderFrameHost* rfh) override {
    if (controller_->sharing_observer_) {
      controller_->sharing_observer_->OnFrameDeleted(rfh->GetGlobalId());
    }
  }

  void MediaPictureInPictureChanged(bool is_picture_in_picture) override {
    if (is_picture_in_picture) {
      EnsureMediaSessionBound();
    }
    in_pip_ = is_picture_in_picture;
    RefreshPipOrFullscreenVisibility();
  }

  void DidToggleFullscreenModeForTab(bool, bool) override {
    RefreshPipOrFullscreenVisibility();
  }

  void TitleWasSet(content::NavigationEntry*) override {
    if (has_card_ || has_sharing_card_) {
      controller_->NotifyChanged();
    }
  }

  void WebContentsDestroyed() override { ResetSession(); }

  raw_ptr<MediaControlsController> controller_;
  raw_ptr<tabs::TabInterface> tab_;
  bool has_card_ = false;
  bool visible_ = false;
  bool playing_ = false;
  bool attached_playing_ = false;
  bool in_pip_ = false;
  uint64_t order_seq_ = 0;
  std::string metadata_title_;
  std::string metadata_artist_;
  base::flat_set<media_session::mojom::MediaSessionAction> actions_;
  std::optional<media_session::MediaPosition> position_;
  std::set<content::MediaPlayerId> active_audio_players_;

  bool has_sharing_card_ = false;
  bool sharing_dismissed_ = false;
  uint64_t sharing_order_seq_ = 0;
  bool has_mic_ = false;
  bool has_camera_ = false;
  bool mic_muted_ = false;
  bool camera_muted_ = false;

  base::OneShotTimer short_sound_timer_;
  base::OneShotTimer reveal_timer_;
  base::CallbackListSubscription discarded_;
  mojo::Receiver<media_session::mojom::MediaSessionObserver> receiver_{this};
};

MediaControlsController::MediaControlsController(BrowserWindowInterface* window)
    : window_(window),
      controls_enabled_(window->GetProfile()->GetPrefs()->GetBoolean(
          kMediaControlsEnabledPref)),
      sharing_observer_(std::make_unique<SharingObserver>(this)),
      registration_(window->GetUnownedUserDataHost(), *this) {
  pref_registrar_.Init(window->GetProfile()->GetPrefs());
  pref_registrar_.Add(
      kMediaControlsEnabledPref,
      base::BindRepeating(&MediaControlsController::OnEnabledPrefChanged,
                          base::Unretained(this)));
  auto* strip = window->GetTabStripModel();
  strip->AddObserver(this);
  for (auto* tab : *strip) {
    AttachTab(tab);
  }
}

MediaControlsController::~MediaControlsController() {
  sharing_observer_.reset();
  window_->GetTabStripModel()->RemoveObserver(this);
}

MediaControlsController* MediaControlsController::From(
    BrowserWindowInterface* window) {
  return window ? Get(window->GetUnownedUserDataHost()) : nullptr;
}

base::CallbackListSubscription MediaControlsController::Observe(
    base::RepeatingClosure callback) {
  return changed_.Add(std::move(callback));
}

void MediaControlsController::NotifyChanged() {
  changed_.Notify();
}

void MediaControlsController::OnEnabledPrefChanged() {
  controls_enabled_ =
      window_->GetProfile()->GetPrefs()->GetBoolean(kMediaControlsEnabledPref);
  if (!controls_enabled_) {
    for (auto& [tab, watcher] : watchers_) {
      watcher->DismissCard();
      watcher->DismissSharingCard();
    }
  } else {
    for (auto& [tab, watcher] : watchers_) {
      RefreshSharingFor(tab->GetContents());
    }
  }
  NotifyChanged();
}

void MediaControlsController::AttachTab(tabs::TabInterface* tab) {
  if (!tab || watchers_.contains(tab)) {
    return;
  }
  watchers_.emplace(tab, std::make_unique<TabWatcher>(this, tab));
  RefreshSharingFor(tab->GetContents());
}

void MediaControlsController::DetachTab(tabs::TabInterface* tab) {
  auto it = watchers_.find(tab);
  if (it == watchers_.end()) {
    return;
  }
  const bool had_any =
      it->second->has_card() || it->second->has_sharing_card();
  watchers_.erase(it);
  if (had_any) {
    NotifyChanged();
  }
}

void MediaControlsController::HandleActiveTabChanged(
    tabs::TabInterface* active_tab) {
  for (auto& [tab, watcher] : watchers_) {
    if (tab == active_tab) {
      watcher->OnTabActivated();
    } else {
      watcher->OnTabBackgrounded();
    }
  }
}

void MediaControlsController::RefreshSharingFor(
    content::WebContents* web_contents) {
  if (!web_contents || !sharing_observer_ || !sharing_observer_->indicator()) {
    return;
  }
  auto* indicator = sharing_observer_->indicator();
  const bool has_peer_connection =
      sharing_observer_->HasActivePeerConnection(web_contents);
  for (auto& [tab, watcher] : watchers_) {
    if (tab->GetContents() != web_contents) {
      continue;
    }
    const bool has_mic = indicator->IsCapturingAudio(web_contents);
    const bool has_camera = indicator->IsCapturingVideo(web_contents);
    watcher->UpdateSharing(has_mic, has_camera, has_peer_connection);
    break;
  }
}

void MediaControlsController::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (change.type() == TabStripModelChange::kInserted) {
    for (const auto& item : change.GetInsert()->contents) {
      AttachTab(item.tab);
    }
  } else if (change.type() == TabStripModelChange::kReplaced) {
    auto* tab = change.GetReplace()->tab.get();
    DetachTab(tab);
    AttachTab(tab);
  } else if (change.type() == TabStripModelChange::kRemoved) {
    for (const auto& item : change.GetRemove()->contents) {
      DetachTab(item.tab);
    }
  }
  if (selection.active_tab_changed()) {
    HandleActiveTabChanged(tab_strip_model->GetActiveTab());
  }
}

std::vector<CardSnapshot> MediaControlsController::GetCards(
    bool* out_bar_visible) const {
  struct Entry {
    raw_ptr<const TabWatcher> watcher;
    bool sharing;
    uint64_t seq;
  };
  std::vector<Entry> active_entries;
  if (controls_enabled_) {
    for (const auto& [tab, watcher] : watchers_) {
      if (OpenTabData::From(watcher->tab()).Locked(WindowSpaces::From(window_)))
        continue;
      if (watcher->has_sharing_card()) {
        active_entries.push_back(
            {watcher.get(), true, watcher->sharing_order_seq()});
      } else if (watcher->has_card()) {
        active_entries.push_back({watcher.get(), false, watcher->order_seq()});
      }
    }
  }
  // Newest active session sits at index 0 (front of the stack).
  std::ranges::sort(active_entries, [](const Entry& a, const Entry& b) {
    return a.seq > b.seq;
  });

  std::vector<CardSnapshot> result;
  result.reserve(active_entries.size());
  int visible_count = 0;
  for (size_t i = 0; i < active_entries.size(); ++i) {
    const auto& entry = active_entries[i];
    const auto* watcher = entry.watcher.get();
    const bool raw_visible = entry.sharing ? true : watcher->visible();
    const bool visible = raw_visible && visible_count < kMaxStackedCards;
    if (visible) {
      ++visible_count;
    }

    CardSnapshot card;
    card.tab_id = OpenTabData::Id(watcher->tab());
    card.favicon_url = FaviconForTab(watcher->tab());
    card.visible = visible;
    card.sharing = entry.sharing;
    card.index = static_cast<int>(i);

    if (entry.sharing) {
      using Action = media_session::mojom::MediaSessionAction;
      card.title = watcher->TabTitle();
      card.has_mic = watcher->has_mic();
      card.has_camera = watcher->has_camera();
      card.can_mute_mic =
          watcher->has_mic() && watcher->HasAction(Action::kToggleMicrophone);
      card.can_mute_camera =
          watcher->has_camera() && watcher->HasAction(Action::kToggleCamera);
      card.mic_muted = card.can_mute_mic && watcher->mic_muted();
      card.camera_muted = card.can_mute_camera && watcher->camera_muted();
    } else {
      using Action = media_session::mojom::MediaSessionAction;
      card.title = watcher->title();
      card.artist = watcher->artist();
      card.playing = watcher->playing();
      card.muted = watcher->muted();
      card.can_play_pause =
          watcher->HasAction(Action::kPlay) || watcher->HasAction(Action::kPause);
      card.can_prev = watcher->HasAction(Action::kPreviousTrack);
      card.can_next = watcher->HasAction(Action::kNextTrack);
      card.can_seek = watcher->HasAction(Action::kSeekTo);
      card.can_pip = watcher->HasAction(Action::kEnterPictureInPicture) ||
                     watcher->HasAction(Action::kExitPictureInPicture);
      card.in_pip = watcher->IsPipOrFullscreen();
      if (const auto& pos = watcher->position();
          pos.has_value() && !pos->duration().is_max()) {
        const double dur = pos->duration().InSecondsF();
        if (std::isfinite(dur) && dur > 0.0 && dur < kLivestreamDurationSeconds) {
          card.has_position = true;
          card.duration = dur;
          card.position = std::clamp(pos->GetPosition().InSecondsF(), 0.0, dur);
          card.playback_rate = pos->playback_rate();
        }
      }
    }
    result.push_back(std::move(card));
  }
  if (out_bar_visible) {
    *out_bar_visible = controls_enabled_ && visible_count > 0;
  }
  return result;
}

base::DictValue MediaControlsController::GetState() const {
  bool bar_visible = false;
  auto snapshots = GetCards(&bar_visible);
  base::ListValue cards;
  for (const auto& card : snapshots) {
    cards.Append(base::DictValue()
                     .Set("tab", card.tab_id)
                     .Set("title", card.title)
                     .Set("artist", card.artist)
                     .Set("playing", card.playing)
                     .Set("muted", card.muted)
                     .Set("visible", card.visible)
                     .Set("index", card.index)
                     .Set("sharing", card.sharing)
                     .Set("in_pip", card.in_pip));
  }
  return base::DictValue()
      .Set("bar_visible", bar_visible)
      .Set("cards", std::move(cards));
}

std::string MediaControlsController::RunAction(tabs::TabInterface* tab,
                                               std::string_view action) {
  auto it = watchers_.find(tab);
  if (it == watchers_.end() ||
      (!it->second->has_card() && !it->second->has_sharing_card())) {
    return "no_such_element";
  }
  auto* contents = tab->GetContents();
  if (!contents) {
    return "no_such_element";
  }
  auto* session = content::MediaSession::Get(contents);
  if (!session) {
    return "no_such_element";
  }
  if (action == "toggle") {
    if (!it->second->has_card()) {
      return "no_such_element";
    }
    if (it->second->playing()) {
      session->Suspend(content::MediaSession::SuspendType::kUI);
    } else {
      session->Resume(content::MediaSession::SuspendType::kUI);
    }
  } else if (action == "play") {
    if (!it->second->has_card()) {
      return "no_such_element";
    }
    session->Resume(content::MediaSession::SuspendType::kUI);
  } else if (action == "pause") {
    if (!it->second->has_card()) {
      return "no_such_element";
    }
    session->Suspend(content::MediaSession::SuspendType::kUI);
  } else if (action == "mute") {
    if (!it->second->has_card()) {
      return "no_such_element";
    }
    contents->SetAudioMuted(!contents->IsAudioMuted());
    NotifyChanged();
  } else if (action == "next") {
    if (!it->second->has_card()) {
      return "no_such_element";
    }
    session->NextTrack();
  } else if (action == "prev") {
    if (!it->second->has_card()) {
      return "no_such_element";
    }
    session->PreviousTrack();
  } else if (action == "pip") {
    if (!it->second->has_card()) {
      return "no_such_element";
    }
    if (contents->HasPictureInPictureVideo()) {
      session->ExitPictureInPicture();
    } else {
      session->EnterPictureInPicture();
    }
  } else if (action == "focus") {
    ActivateInWindow(window_, tab);
  } else if (action == "close") {
    if (it->second->has_sharing_card()) {
      // Zen's onClose clears mute overrides and removes the card without
      // ending capture (ZenMediaController.sys.mjs:407-418).
      if (it->second->mic_muted() &&
          it->second->HasAction(
              media_session::mojom::MediaSessionAction::kToggleMicrophone)) {
        session->ToggleMicrophone();
      }
      if (it->second->camera_muted() &&
          it->second->HasAction(
              media_session::mojom::MediaSessionAction::kToggleCamera)) {
        session->ToggleCamera();
      }
      it->second->DismissSharingCard(/*dismissed_by_user=*/true);
    } else if (it->second->has_card()) {
      session->Suspend(content::MediaSession::SuspendType::kUI);
      it->second->DismissCard();
    }
  } else if (action == "close-sharing") {
    if (!it->second->has_sharing_card()) {
      return "no_such_element";
    }
    if (it->second->mic_muted() &&
        it->second->HasAction(
            media_session::mojom::MediaSessionAction::kToggleMicrophone)) {
      session->ToggleMicrophone();
    }
    if (it->second->camera_muted() &&
        it->second->HasAction(
            media_session::mojom::MediaSessionAction::kToggleCamera)) {
      session->ToggleCamera();
    }
    it->second->DismissSharingCard(/*dismissed_by_user=*/true);
  } else if (action == "mute-mic") {
    if (!it->second->has_sharing_card()) {
      return "no_such_element";
    }
    if (!it->second->has_mic() ||
        !it->second->HasAction(
            media_session::mojom::MediaSessionAction::kToggleMicrophone)) {
      return "rejected";
    }
    session->ToggleMicrophone();
  } else if (action == "mute-camera") {
    if (!it->second->has_sharing_card()) {
      return "no_such_element";
    }
    if (!it->second->has_camera() ||
        !it->second->HasAction(
            media_session::mojom::MediaSessionAction::kToggleCamera)) {
      return "rejected";
    }
    session->ToggleCamera();
  } else {
    return "invalid_args";
  }
  return {};
}

std::string MediaControlsController::SeekTo(tabs::TabInterface* tab,
                                            double position_seconds) {
  if (!std::isfinite(position_seconds) || position_seconds < 0.0) {
    return "invalid_args";
  }
  auto it = watchers_.find(tab);
  if (it == watchers_.end() || !it->second->has_card()) {
    return "no_such_element";
  }
  auto* contents = tab->GetContents();
  if (!contents) {
    return "no_such_element";
  }
  auto* session = content::MediaSession::Get(contents);
  if (!session) {
    return "no_such_element";
  }
  if (!it->second->HasAction(
          media_session::mojom::MediaSessionAction::kSeekTo)) {
    return "rejected";
  }
  session->SeekTo(base::Seconds(position_seconds));
  session->Resume(content::MediaSession::SuspendType::kUI);
  NotifyChanged();
  return {};
}

}  // namespace open_desktop::media_controls
