// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/media/ZenMediaController.sys.mjs (commit a9b6d24f)

#include "open/media_controls.h"

#include <algorithm>
#include <set>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/media_player_id.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "services/media_session/public/mojom/media_session.mojom.h"

namespace open_desktop::media_controls {
namespace {

constexpr int kMaxStackedCards = 3;
constexpr base::TimeDelta kShortSoundDelay = base::Milliseconds(1000);
constexpr base::TimeDelta kTabSwitchDelay = base::Milliseconds(500);

}  // namespace

DEFINE_USER_DATA(MediaControlsController);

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
    auto* session = BindMediaSession(tab->GetContents());
    // A move attaches after the original MediaStartedPlaying events. Seed
    // only an audio session, then let player events own future transitions.
    auto info = session->GetMediaSessionInfoSync();
    using AudioVideo = media_session::mojom::MediaAudioVideoState;
    if (web_contents()->IsCurrentlyAudible() ||
        (info->playback_state ==
             media_session::mojom::MediaPlaybackState::kPlaying &&
         info->audio_video_states &&
         std::ranges::any_of(*info->audio_video_states, [](AudioVideo state) {
           return state == AudioVideo::kAudioOnly ||
                  state == AudioVideo::kAudioVideo;
         }))) {
      attached_playing_ = true;
      OnPlaybackChanged(true);
    }
  }

  ~TabWatcher() override = default;

  tabs::TabInterface* tab() const { return tab_; }
  bool has_card() const { return has_card_; }
  bool visible() const { return visible_; }
  bool playing() const { return playing_; }
  bool muted() const {
    return web_contents() ? web_contents()->IsAudioMuted() : false;
  }
  uint64_t order_seq() const { return order_seq_; }

  std::string title() const {
    if (!metadata_title_.empty()) {
      return metadata_title_;
    }
    return web_contents() ? base::UTF16ToUTF8(web_contents()->GetTitle()) : "";
  }

  const std::string& artist() const { return metadata_artist_; }

  void DismissCard() {
    reveal_timer_.Stop();
    short_sound_timer_.Stop();
    has_card_ = false;
    visible_ = false;
  }

  void OnTabActivated() {
    reveal_timer_.Stop();
    visible_ = false;
  }

  void OnTabBackgrounded() {
    if (!controller_->controls_enabled() || !has_card_ || !playing_ ||
        visible_) {
      return;
    }
    if (!short_sound_timer_.IsRunning() && !reveal_timer_.IsRunning()) {
      reveal_timer_.Start(
          FROM_HERE, kTabSwitchDelay,
          base::BindOnce(&TabWatcher::OnRevealTimer, base::Unretained(this)));
    }
  }

 private:
  content::MediaSession* BindMediaSession(content::WebContents* contents) {
    receiver_.reset();
    auto* session = content::MediaSession::Get(contents);
    session->AddObserver(receiver_.BindNewPipeAndPassRemote());
    return session;
  }

  void OnWillDiscard(tabs::TabInterface*,
                     content::WebContents*,
                     content::WebContents* replacement) {
    ResetSession();
    Observe(replacement);
    BindMediaSession(replacement);
  }

  void ResetSession() {
    DismissCard();
    receiver_.reset();
    active_audio_players_.clear();
    attached_playing_ = false;
    playing_ = false;
    metadata_title_.clear();
    metadata_artist_.clear();
  }

  void PrimaryPageChanged(content::Page&) override {
    ResetSession();
    BindMediaSession(web_contents());
  }

  void OnPlaybackChanged(bool now_playing) {
    const bool was_playing = playing_;
    playing_ = now_playing;
    if (!controller_->controls_enabled()) {
      DismissCard();
      return;
    }
    if (!now_playing && short_sound_timer_.IsRunning()) {
      DismissCard();
    }
    if (now_playing && !was_playing) {
      if (has_card_) {
        if (!tab_->IsActivated())
          OnTabBackgrounded();
        return;
      }
      has_card_ = true;
      order_seq_ = controller_->NextOrderSeq();
      short_sound_timer_.Start(FROM_HERE, kShortSoundDelay,
                               base::BindOnce(&TabWatcher::OnShortSoundTimer,
                                              base::Unretained(this)));
    }
  }

  void OnShortSoundTimer() {
    if (!controller_->controls_enabled() || !playing_) {
      if (!playing_) {
        DismissCard();
      }
      return;
    }
    if (!tab_->IsActivated()) {
      visible_ = true;
    }
  }

  void OnRevealTimer() {
    if (!controller_->controls_enabled() || !has_card_ || !playing_ ||
        tab_->IsActivated()) {
      return;
    }
    visible_ = true;
  }

  // media_session::mojom::MediaSessionObserver:
  void MediaSessionInfoChanged(
      media_session::mojom::MediaSessionInfoPtr info) override {
    // A session may describe a video-only or inactive player. Audio player
    // events are the source of playback state, including concurrent players.
    if (!info ||
        info->state ==
            media_session::mojom::MediaSessionInfo::SessionState::kInactive) {
      if (active_audio_players_.empty()) {
        attached_playing_ = false;
        playing_ = false;
        DismissCard();
      }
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
  }

  void MediaSessionActionsChanged(
      const std::vector<media_session::mojom::MediaSessionAction>&) override {}

  void MediaSessionImagesChanged(
      const base::flat_map<media_session::mojom::MediaSessionImageType,
                           std::vector<media_session::MediaImage>>&) override {}

  void MediaSessionPositionChanged(
      const std::optional<media_session::MediaPosition>&) override {}

  // content::WebContentsObserver:
  void MediaStartedPlaying(const MediaPlayerInfo& media_info,
                           const content::MediaPlayerId& id) override {
    if (media_info.has_audio) {
      active_audio_players_.insert(id);
      OnPlaybackChanged(true);
    }
  }

  void MediaStoppedPlaying(const MediaPlayerInfo& media_info,
                           const content::MediaPlayerId& id,
                           WebContentsObserver::MediaStoppedReason) override {
    if (!active_audio_players_.erase(id) && media_info.has_audio)
      attached_playing_ = false;
    if (!attached_playing_ && active_audio_players_.empty())
      OnPlaybackChanged(false);
  }

  void WebContentsDestroyed() override { ResetSession(); }

  raw_ptr<MediaControlsController> controller_;
  raw_ptr<tabs::TabInterface> tab_;
  bool has_card_ = false;
  bool visible_ = false;
  bool playing_ = false;
  bool attached_playing_ = false;
  uint64_t order_seq_ = 0;
  std::string metadata_title_;
  std::string metadata_artist_;
  std::set<content::MediaPlayerId> active_audio_players_;
  base::OneShotTimer short_sound_timer_;
  base::OneShotTimer reveal_timer_;
  base::CallbackListSubscription discarded_;
  mojo::Receiver<media_session::mojom::MediaSessionObserver> receiver_{this};
};

MediaControlsController::MediaControlsController(BrowserWindowInterface* window)
    : window_(window),
      controls_enabled_(window->GetProfile()->GetPrefs()->GetBoolean(
          kMediaControlsEnabledPref)),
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
  window_->GetTabStripModel()->RemoveObserver(this);
}

MediaControlsController* MediaControlsController::From(
    BrowserWindowInterface* window) {
  return window ? Get(window->GetUnownedUserDataHost()) : nullptr;
}

void MediaControlsController::OnEnabledPrefChanged() {
  controls_enabled_ =
      window_->GetProfile()->GetPrefs()->GetBoolean(kMediaControlsEnabledPref);
  if (!controls_enabled_) {
    for (auto& [tab, watcher] : watchers_) {
      watcher->DismissCard();
    }
  }
}

void MediaControlsController::AttachTab(tabs::TabInterface* tab) {
  if (!tab || watchers_.contains(tab)) {
    return;
  }
  watchers_.emplace(tab, std::make_unique<TabWatcher>(this, tab));
}

void MediaControlsController::DetachTab(tabs::TabInterface* tab) {
  watchers_.erase(tab);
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

base::DictValue MediaControlsController::GetState() const {
  std::vector<const TabWatcher*> active_cards;
  if (controls_enabled_) {
    for (const auto& [tab, watcher] : watchers_) {
      if (watcher->has_card()) {
        active_cards.push_back(watcher.get());
      }
    }
  }
  // Newest active session sits at index 0 (front of the stack).
  std::ranges::sort(active_cards, [](const TabWatcher* a, const TabWatcher* b) {
    return a->order_seq() > b->order_seq();
  });

  base::ListValue cards;
  int visible_count = 0;
  for (size_t i = 0; i < active_cards.size(); ++i) {
    const auto* watcher = active_cards[i];
    const bool visible =
        watcher->visible() && visible_count < kMaxStackedCards;
    if (visible) {
      ++visible_count;
    }
    cards.Append(base::DictValue()
                     .Set("tab", OpenTabData::Id(watcher->tab()))
                     .Set("title", watcher->title())
                     .Set("artist", watcher->artist())
                     .Set("playing", watcher->playing())
                     .Set("muted", watcher->muted())
                     .Set("visible", visible)
                     .Set("index", static_cast<int>(i))
                     .Set("sharing", false));
  }
  return base::DictValue()
      .Set("bar_visible", controls_enabled_ && visible_count > 0)
      .Set("cards", std::move(cards));
}

std::string MediaControlsController::RunAction(tabs::TabInterface* tab,
                                               std::string_view action) {
  auto it = watchers_.find(tab);
  if (it == watchers_.end() || !it->second->has_card()) {
    return "no_such_element";
  }
  auto* contents = tab->GetContents();
  if (!contents)
    return "no_such_element";
  auto* session = content::MediaSession::Get(contents);
  if (!session)
    return "no_such_element";
  if (action == "toggle") {
    if (it->second->playing()) {
      session->Suspend(content::MediaSession::SuspendType::kUI);
    } else {
      session->Resume(content::MediaSession::SuspendType::kUI);
    }
  } else if (action == "mute") {
    contents->SetAudioMuted(!contents->IsAudioMuted());
  } else if (action == "next") {
    session->NextTrack();
  } else if (action == "prev") {
    session->PreviousTrack();
  } else if (action == "focus") {
    ActivateInWindow(window_, tab);
  } else if (action == "close") {
    session->Suspend(content::MediaSession::SuspendType::kUI);
    it->second->DismissCard();
  } else {
    return "invalid_args";
  }
  return {};
}

}  // namespace open_desktop::media_controls
