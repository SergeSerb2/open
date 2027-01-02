#include "open/sidebar_ui.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_util.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/storage_partition.h"
#include "net/base/url_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "open/agents/agents.h"
#include "open/basics.h"
#include "open/little_downloads.h"
#include "open/live_folders.h"
#include "open/media_controls.h"
#include "open/news.h"
#include "open/pages_ui.h"
#include "open/share.h"
#include "open/sidebar_import.h"
#include "open/sidebar_store.h"
#include "open/space_colors.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/re2/src/re2/re2.h"
#include "url/origin.h"

#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_commands.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/escape.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_service_feature.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_selection_state.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/browser/ui/webui/fileicon_source.h"
#include "chrome/grit/open_desktop_resources.h"
#include "chrome/grit/open_desktop_resources_map.h"
#include "chrome/grit/open_panels_resources_map.h"
#include "components/browser_apis/tab_strip/observation/tab_strip_api_batched_observer.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/tab_actions.h"
#include "open/updates.h"
#include "ui/webui/webui_util.h"

namespace open_desktop {
DEFINE_USER_DATA(SidebarOverlayDelegate);
namespace {

constexpr char kHostKey[] = "open.sidebar.window";
constexpr char kMenuHostKey[] = "open.menu.window";

// A rename survives navigation in the sidebar. A switch suggestion for
// that label must still refer to the page the user named.
struct LabelUrl : base::SupportsUserData::Data {
  explicit LabelUrl(const GURL& url) : url(url) {}
  GURL url;
  inline static int key;
};

struct Host : base::SupportsUserData::Data {
  explicit Host(BrowserWindowInterface* browser)
      : window(browser->GetWeakPtr()) {}
  base::WeakPtr<BrowserWindowInterface> window;
};

std::optional<std::string> Favicon(const GURL& url) {
  if (!url.SchemeIsHTTPOrHTTPS() &&
      !url.SchemeIs(content::kChromeUIScheme)) {
    return std::nullopt;
  }
  return "chrome://favicon2/?size=16&forceEmptyDefaultFavicon=1&pageUrl=" +
         base::EscapeQueryParamValue(url.spec(), false);
}

void Serve(content::WebUI* ui, const char* host, int html) {
  auto* source = content::WebUIDataSource::CreateAndAdd(
      ui->GetWebContents()->GetBrowserContext(), host);
  webui::SetupWebUIDataSource(source, kOpenDesktopResources, html);
  source->AddResourcePaths(kOpenPanelsResources);
}

mojom::RowPtr MakeRow(BrowserWindowInterface* window, tabs::TabInterface* tab) {
  const auto& data = OpenTabData::From(tab);
  auto* contents = tab->GetContents();
  auto row = mojom::Row::New();
  row->id = OpenTabData::Id(tab);
  if (data.Locked(WindowSpaces::From(window))) {
    // Preserve the blurred row layout without disclosing labels, icons or
    // URLs to the renderer, even if a Mod removes the filter.
    row->name = "••••••••••••";
    return row;
  }
  auto title = data.Title(tab);
  row->name = title.empty() ? contents->GetVisibleURL().spec()
                            : base::UTF16ToUTF8(title);
  if (auto split = tab->GetSplit()) {
    row->split_id = split->ToString();
  }
  const bool local = tab->GetBrowserWindowInterface() == window;
  row->active = IsActiveInWindow(window, tab) ||
                (data.glance() && IsActiveInWindow(window, data.glance()));
  if (auto* top = data.glance()) {
    auto* page = top->GetContents()->GetController().GetVisibleEntry();
    row->peek = mojom::Peek::New(
        base::UTF16ToUTF8(OpenTabData::From(top).Title(top)),
        page && !page->GetFavicon().url.is_empty() ? Favicon(top->GetURL())
                                                   : std::nullopt);
  }
  auto* entry = contents->GetController().GetVisibleEntry();
  // Settings and the other browser pages have an icon without an address.
  const bool has_favicon =
      entry && (!entry->GetFavicon().url.is_empty() ||
                tab->GetURL().SchemeIs(content::kChromeUIScheme));
  if (data.icon().starts_with("data:image/"))
    row->favicon_url = data.icon();
  else if (tab->GetURL() == kBasicsUrl || tab->GetURL() == kNewsUrl)
    row->favicon_url = "chrome://open-sidebar/mark.png";
  else if (has_favicon)
    row->favicon_url = Favicon(tab->GetURL());
  row->unloaded =
      !local || !contents->GetPrimaryMainFrame()->IsRenderFrameLive();
  row->multiselected = local && tab->IsSelected() &&
                       window->GetTabStripModel()->selection_model().size() > 1;
  row->agent = agents::WorksOn(tab);
  row->unread = !row->active && IsUnread(contents);
  row->audible = contents->IsCurrentlyAudible();
  row->muted = contents->IsAudioMuted();
  if (data.live_folder_item_id().has_value()) {
    row->sublabel = live_folders::GetItemSublabel(window->GetProfile(),
                                                  *data.live_folder_item_id());
  }
  if (!row->sublabel.has_value()) {
    if (auto* delegate =
            SidebarOverlayDelegate::Get(window->GetUnownedUserDataHost());
        delegate && delegate->IsDeveloperMode(contents)) {
      std::string host(contents->GetLastCommittedURL().host());
      if (base::StartsWith(host, "www.", base::CompareCase::INSENSITIVE_ASCII))
        host.erase(0, 4);
      if (!host.empty())
        row->sublabel = std::move(host);
    }
  }
  if (data.Changed(tab)) {
    const auto& pin = *data.pinned_entry();
    const bool pin_favicon = !pin.favicon_url().is_empty();
    row->changed_url = mojom::ChangedUrl::New(
        pin_favicon ? Favicon(pin.virtual_url()) : std::nullopt,
        pin.title().empty() ? pin.virtual_url().spec()
                            : base::UTF16ToUTF8(pin.title()));
  }
  return row;
}

mojom::ItemPtr MakeItem(BrowserWindowInterface* window,
                        const PinnedItem& item) {
  if (item.tab) {
    return mojom::Item::NewRow(MakeRow(window, item.tab));
  }
  const auto& folder = *item.folder;
  auto node = mojom::Folder::New();
  node->id = folder.id;
  const bool locked = WindowSpaces::From(window).Locked(folder.space);
  node->name = locked ? "••••••••" : folder.name;
  node->collapsed = folder.collapsed;
  node->revealed.assign(folder.revealed.begin(), folder.revealed.end());
  node->is_live_folder = false;
  if (!locked && folder.is_live_folder) {
    if (auto meta =
            live_folders::GetMetadata(window->GetProfile(), folder.id)) {
      node->is_live_folder = true;
      node->live_type = meta->type;
      node->live_url = meta->url;
      node->live_icon = meta->icon;
      node->live_error = meta->error;
      node->live_loading = meta->loading;
      node->live_last_fetched_ms = static_cast<double>(meta->last_fetched_ms);
      node->live_interval_ms = static_cast<double>(meta->interval_ms);
      node->live_max_items = meta->max_items;
      node->live_time_range_ms = static_cast<double>(meta->time_range_ms);
    }
  }
  for (const auto& child : item.children) {
    node->items.push_back(MakeItem(window, child));
  }
  return mojom::Item::NewFolder(std::move(node));
}

}  // namespace

class SidebarUI::Handler
    : public mojom::Sidebar,
      public tabs_api::observation::TabStripApiBatchedObserver {
 public:
  Handler(BrowserWindowInterface* window,
          mojo::PendingReceiver<mojom::Sidebar> receiver)
      : window_(window->GetWeakPtr()), receiver_(this) {
    observation_.Observe(
        TabStripServiceFeature::From(window)->GetTabStripService());
    receiver_.Bind(std::move(receiver));
    receiver_.set_disconnect_handler(
        base::BindOnce(&Handler::PageGone, base::Unretained(this)));
  }

  void MoveSelected(bool down) {
    if (page_.is_bound())
      page_->MoveSelected(down);
  }

  void RevealFolder(const std::string& id) {
    reveal_folder_ = id;
    ScheduleUpdate();
  }

  void SetImplicitHover(bool hovered) {
    if (page_.is_bound()) {
      page_->SetImplicitHover(hovered);
    }
  }

  void SetPresentation(bool card, bool concealed) {
    if (page_.is_bound()) {
      page_->SetPresentation(card, concealed);
    }
  }

  void SetFrameGeometry(int top, int height) {
    if (page_.is_bound()) {
      page_->SetFrameGeometry(top, height);
    }
  }

  void NewSpace() {
    if (page_.is_bound()) {
      page_->EditSpace(nullptr);
    }
  }

  void BeginTabEdit(const std::string& id, bool new_folder) {
    if (page_.is_bound())
      page_->BeginTabEdit(id, new_folder);
  }

  void EditTab(const std::string& id,
               const std::string& text,
               bool commit,
               mojom::SidebarPage::EditTabCallback callback) {
    if (!window_ || !page_.is_bound())
      return std::move(callback).Run(false);
    weak_.InvalidateWeakPtrs();
    SendModel();
    page_->EditTab(id, text, commit, std::move(callback));
  }

  void GetRowBounds(mojom::SidebarPage::GetRowBoundsCallback callback) {
    if (!page_.is_bound() || !window_) {
      std::move(callback).Run(std::nullopt);
      return;
    }
    // Model and geometry requests use the same pipe. The page measures the
    // current snapshot even when a command follows a mutation immediately.
    if (scheduled_) {
      weak_.InvalidateWeakPtrs();
      SendModel();
    }
    page_->GetRowBounds(std::move(callback));
  }

 private:
  void Observe(mojo::PendingRemote<mojom::SidebarPage> page) override {
    if (!window_) {
      return;
    }
    if (page_.is_bound()) {
      receiver_.ReportBadMessage("Sidebar already observing");
      return;
    }
    page_.Bind(std::move(page));
    if (auto* delegate =
            SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost()))
      delegate->SidebarPageAttached();
    changes_ = spaces().Observe(
        base::BindRepeating(&Handler::ScheduleUpdate, base::Unretained(this)));
    move_selected_ = spaces().ObserveMoveSelected(base::BindRepeating(
        &Handler::MoveSelected, base::Unretained(this)));
    if (auto* media =
            media_controls::MediaControlsController::From(window_.get())) {
      media_changes_ = media->Observe(base::BindRepeating(
          &Handler::ScheduleUpdate, base::Unretained(this)));
    }
    update_changes_ = updates::Observe(base::BindRepeating(
        &Handler::ScheduleUpdate, base::Unretained(this)));
    if (auto* downloads = DownloadTracker::For(window_->GetProfile())) {
      sent_download_event_seq_ = downloads->Snapshot().event_seq;
      download_changes_ = downloads->Observe(base::BindRepeating(
          &Handler::ScheduleUpdate, base::Unretained(this)));
    }
    pref_registrar_.Init(window_->GetProfile()->GetPrefs());
    auto on_pref = base::BindRepeating(&Handler::ScheduleUpdate,
                                       base::Unretained(this));
    pref_registrar_.Add("open.tabs.show_newtab_vertical", on_pref);
    pref_registrar_.Add("open.view.show_newtab_button_top", on_pref);
    pref_registrar_.Add("open.tabs.rename_tabs", on_pref);
    pref_registrar_.Add("open.integrations.enabled", on_pref);
    pref_registrar_.Add("open.integrations.google_calendar.enabled", on_pref);
    pref_registrar_.Add("open.integrations.google_calendar.prompted", on_pref);
    pref_registrar_.Add("open.integrations.google_calendar.reminder_minutes",
                        on_pref);
    pref_registrar_.Add("open.integrations.github.enabled", on_pref);
    pref_registrar_.Add("open.integrations.github.prompted", on_pref);
    pref_registrar_.Add("open.developer_mode", on_pref);
    pref_registrar_.Add("open.developer_mode_unlocked", on_pref);
    SendModel();
    // An edit waits for the complete sidebar, and the order of edits stays.
    if (Loading()) {
      receiver_.Pause();
      SidebarStore::For(window_->GetProfile())
          ->WhenSettled(
              base::BindOnce(&Handler::Resume, settled_.GetWeakPtr()));
    }
  }

  bool Loading() {
    auto* store = SidebarStore::For(window_->GetProfile());
    return store && spaces().synced() && !store->Settled();
  }

  // The notice in the sidebar says why.
  bool Refuses() { return !SidebarRefusal(window_.get()).empty(); }

  void Resume() {
    if (receiver_.is_bound())
      receiver_.Resume();
  }

  WindowSpaces& spaces() { return WindowSpaces::From(window_.get()); }

  void OnTabEvents(const std::vector<tabs_api::mojom::TabsEventPtr>&) override {
    ScheduleUpdate();
    if (window_)
      spaces().NotifyPeers(window_.get());
  }

  void OnTabStripServiceDestroyed() override {
    observation_.Reset();
    pref_registrar_.RemoveAll();
    changes_ = {};
    move_selected_ = {};
    media_changes_ = {};
    download_changes_ = {};
    weak_.InvalidateWeakPtrs();
    receiver_.reset();
    scheduled_ = false;
    page_.reset();
  }

  // Pinning can move a tab and change selection within a single mutation.
  // Project the owning strip only after it has finished notifying observers.
  void ScheduleUpdate() {
    if (!window_ || !page_.is_bound() || scheduled_)
      return;
    // The setup covers this sidebar until its import ends. FinishAdd() then
    // calls this again.
    auto* store = SidebarStore::For(window_->GetProfile());
    auto* overlays =
        SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost());
    if (store && store->state() == SidebarStore::State::kAdding && overlays &&
        overlays->IsSetupOpen())
      return;
    scheduled_ = true;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&Handler::SendModel, weak_.GetWeakPtr()));
  }

  void SendModel() {
    scheduled_ = false;
    if (!window_) {
      return;
    }
    auto model = mojom::SidebarModel::New();
    model->revision = spaces().requested_revision();
    model->serial = ++serial_;
    if (auto* delegate =
            SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost()))
      model->urlbar_newtab = delegate->IsNewTabOpen();
    model->reveal_folder = std::exchange(reveal_folder_, std::nullopt);
    model->active_space_id = spaces().active();
    auto* lock = spaces().lock();
    model->lock_supported = lock != nullptr;
    model->can_lock = lock && lock->can_lock();
    model->auth_pending = lock && lock->pending();
    model->auth_error = lock && lock->auth_error();
    model->can_rename =
        window_->GetProfile()->GetPrefs()->GetBoolean("open.tabs.rename_tabs");
    model->show_new_tab = window_->GetProfile()->GetPrefs()->GetBoolean(
        "open.tabs.show_newtab_vertical");
    model->new_tab_top = window_->GetProfile()->GetPrefs()->GetBoolean(
        "open.view.show_newtab_button_top");
    model->loading = Loading();
    if (auto* store = SidebarStore::For(window_->GetProfile());
        store && spaces().synced())
      model->notice = store->Notice();
    // "Turn On" adds to the sidebar, so the offer waits until that is possible.
    if (!model->loading && !Refuses() && !spaces().Locked(spaces().active()))
      model->integration_offer = PendingIntegrationOffer(window_->GetProfile());
    const auto update = updates::GetStatus();
    model->update_ready = update.ready;
    model->update_overdue = update.overdue;
    if (auto* downloads = DownloadTracker::For(window_->GetProfile())) {
      const DownloadSnapshot snap = downloads->Snapshot();
      const bool announce = snap.event_seq > sent_download_event_seq_;
      if (announce) {
        sent_download_event_seq_ = snap.event_seq;
      }
      if (snap.ring != mojom::DownloadRing::kNone ||
          snap.badge != mojom::DownloadBadge::kNone || announce) {
        auto progress = mojom::DownloadProgress::New();
        progress->ring = snap.ring;
        progress->badge = snap.badge;
        progress->progress = snap.progress;
        progress->active_count = snap.active_count;
        progress->remaining_seconds = snap.remaining_seconds;
        progress->filename = snap.filename;
        progress->needs_answer = snap.needs_answer;
        progress->complete_seq = snap.complete_seq;
        progress->just_completed = snap.just_completed;
        progress->event_seq = announce ? snap.event_seq : 0;
        progress->event_kind =
            announce ? snap.event_kind : mojom::DownloadEventKind::kNone;
        progress->event_filename =
            announce ? snap.event_filename : std::string();
        model->downloads = std::move(progress);
      }
    }
    auto panel = CalendarPanel(window_.get(), "");
    model->calendar_anchor = spaces().calendar_anchor;
    model->calendar_prompt =
        panel.FindBool("open").value() && !panel.FindBool("prompted").value();
    model->calendar_reminder_minutes =
        window_->GetProfile()->GetPrefs()->GetInteger(
            "open.integrations.google_calendar.reminder_minutes");
    model->folders_available = !window_->GetProfile()->IsOffTheRecord();
    for (const auto& space : spaces().all()) {
      auto entry = mojom::Space::New(
          space.id, space.name, space.icon, lock && lock->Enabled(space.id),
          spaces().Locked(space.id), nullptr);
      if (auto work = agents::WorkIn(window_.get(), space.id)) {
        entry->agent = mojom::SpaceAgent::New(work->agent, work->paused);
      }
      model->spaces.push_back(std::move(entry));
    }
    // Every section below reads this one list.
    const auto items = SidebarItems(window_.get());
    const auto tabs = SidebarTabs(window_.get(), items);
    for (auto* tab : tabs) {
      auto& data = OpenTabData::From(tab);
      const bool concealed =
          data.space() == spaces().active() && data.Locked(spaces());
      if (data.parent() || (!concealed && !data.Visible(spaces()))) {
        continue;
      }
      switch (data.kind()) {
        case TabKind::kEssential:
          model->essentials.push_back(MakeRow(window_.get(), tab));
          break;
        case TabKind::kPinned:
          break;
        case TabKind::kNormal:
          model->tabs.push_back(MakeRow(window_.get(), tab));
          break;
      }
    }
    auto pinned = PinnedItems(window_.get(), items);
    for (const auto& item : pinned[model->active_space_id]) {
      model->pinned.push_back(MakeItem(window_.get(), item));
    }
    for (auto* tab : tabs) {
      if (tab->GetBrowserWindowInterface() == window_.get() &&
          CalendarAnchor(tab) && OpenTabData::From(tab).Visible(spaces())) {
        if (panel.FindBool("prompted").value())
          model->calendar_contexts.emplace(OpenTabData::Id(tab),
                                           CalendarContext(tab));
        model->calendar_tabs.push_back(OpenTabData::Id(tab));
        if (CalendarPill(tab))
          model->calendar_pills.push_back(OpenTabData::Id(tab));
      }
    }
    if (panel.FindBool("prompted").value()) {
      for (auto* tab : CalendarReminderTabs(window_->GetProfile())) {
        model->calendar_reminders.emplace(OpenTabData::Id(tab),
                                          CalendarContext(tab));
      }
    }
    if (auto* media =
            media_controls::MediaControlsController::From(window_.get())) {
      bool bar_visible = false;
      auto cards = media->GetCards(&bar_visible);
      model->media_bar_visible = bar_visible;
      for (auto& card : cards) {
        auto out = mojom::MediaCard::New();
        out->tab_id = std::move(card.tab_id);
        out->title = std::move(card.title);
        out->artist = std::move(card.artist);
        out->favicon_url = std::move(card.favicon_url);
        out->playing = card.playing;
        out->muted = card.muted;
        out->visible = card.visible;
        out->sharing = card.sharing;
        out->can_pip = card.can_pip;
        out->in_pip = card.in_pip;
        out->can_play_pause = card.can_play_pause;
        out->can_prev = card.can_prev;
        out->can_next = card.can_next;
        out->can_seek = card.can_seek;
        out->has_position = card.has_position;
        out->position = card.position;
        out->duration = card.duration;
        out->playback_rate = card.playback_rate;
        out->has_mic = card.has_mic;
        out->has_camera = card.has_camera;
        out->can_mute_mic = card.can_mute_mic;
        out->can_mute_camera = card.can_mute_camera;
        out->mic_muted = card.mic_muted;
        out->camera_muted = card.camera_muted;
        model->media_cards.push_back(std::move(out));
      }
    }
    SendSpaces(pinned, tabs);
    page_->ShowSidebar(std::move(model));
  }

  // The Essentials that `space` shows (OpenTabData::Visible).
  std::string EssentialsKey(const Space& space) {
    return spaces().separate_essentials() ? space.container : std::string();
  }

  // Sends the pages that changed since the last call. Rows of a locked Space
  // stay concealed (MakeRow, MakeItem).
  void SendSpaces(
      const std::map<std::string, std::vector<PinnedItem>>& pinned,
      const Panes& all_tabs) {
    const auto& all = spaces().all();
    const Space& active = *spaces().Find(spaces().active());
    if (all.size() == 1) {
      const std::string essentials_key = EssentialsKey(active);
      const bool had_essentials =
          sent_essentials_.has_value() && !sent_essentials_->empty();
      if (sent_pages_.empty() && !had_essentials && active.theme_json.empty()) {
        return;
      }
      const auto sent = sent_pages_.find(active.id);
      const bool single_unchanged =
          sent_pages_.size() == 1 && !had_essentials &&
          sent != sent_pages_.end() &&
          sent->second->essentials == essentials_key &&
          sent_single_theme_json_ == active.theme_json &&
          !sent->second->tabs.has_value() &&
          !sent->second->pinned.has_value() &&
          !sent->second->resume_tab.has_value();
      if (single_unchanged) {
        return;
      }
      auto page = mojom::SpacePage::New();
      page->id = active.id;
      page->essentials = essentials_key;
      if (!active.theme_json.empty()) {
        if (const auto colors = SpaceColors(active)) {
          page->theme = mojom::SpaceTheme::New(
              std::vector<uint32_t>(colors->light.begin(), colors->light.end()),
              std::vector<uint32_t>(colors->dark.begin(), colors->dark.end()),
              colors->accent_light, colors->accent_dark, colors->texture);
        }
      }
      std::vector<mojom::SpacePagePtr> changed;
      bool themes_changed = false;
      if (sent == sent_pages_.end() || sent->second != page) {
        themes_changed =
            sent == sent_pages_.end() || sent->second->theme != page->theme;
        changed.push_back(page.Clone());
      }
      sent_pages_.clear();
      sent_pages_.emplace(active.id, std::move(page));
      sent_single_theme_json_ = active.theme_json;
      std::optional<std::vector<mojom::EssentialsGroupPtr>> update;
      if (had_essentials) {
        sent_essentials_.emplace();
        update.emplace();
      }
      if (!changed.empty() || update) {
        page_->ShowSpaces(std::move(changed), std::move(update));
      }
      if (themes_changed) {
        spaces().frame_blend.changed.Notify();
      }
      return;
    }
    sent_single_theme_json_.reset();
    std::map<std::string, std::vector<mojom::RowPtr>> tabs, essentials;
    for (auto* tab : all_tabs) {
      const auto& data = OpenTabData::From(tab);
      if (data.kind() == TabKind::kEssential) {
        // An Essential can outlive its container's last Space.
        const bool own_group =
            spaces().separate_essentials() &&
            std::ranges::contains(all, data.container(), &Space::container);
        const std::string key = own_group ? data.container() : std::string();
        if (key != EssentialsKey(active))
          essentials[key].push_back(MakeRow(window_.get(), tab));
      } else if (data.kind() == TabKind::kNormal && data.space() != active.id) {
        tabs[data.space()].push_back(MakeRow(window_.get(), tab));
      }
    }

    std::map<std::string, mojom::SpacePagePtr> pages;
    std::vector<mojom::SpacePagePtr> changed;
    bool themes_changed = false;
    for (const auto& space : all) {
      auto page = mojom::SpacePage::New();
      page->id = space.id;
      page->essentials = EssentialsKey(space);
      if (const auto colors = SpaceColors(space)) {
        page->theme = mojom::SpaceTheme::New(
            std::vector<uint32_t>(colors->light.begin(), colors->light.end()),
            std::vector<uint32_t>(colors->dark.begin(), colors->dark.end()),
            colors->accent_light, colors->accent_dark, colors->texture);
      }
      if (space.id != active.id) {
        page->tabs = std::move(tabs[space.id]);
        page->pinned.emplace();
        for (const auto& item : pinned.at(space.id))
          page->pinned->push_back(MakeItem(window_.get(), item));
        auto* tab = TabToResume(window_.get(), space, all_tabs);
        if (tab && !spaces().Locked(space.id))
          page->resume_tab = OpenTabData::Id(tab);
      }
      const auto sent = sent_pages_.find(space.id);
      if (sent == sent_pages_.end() || sent->second != page) {
        themes_changed |= sent == sent_pages_.end() ||
                          sent->second->theme != page->theme;
        changed.push_back(page.Clone());
      }
      pages.emplace(space.id, std::move(page));
    }
    sent_pages_ = std::move(pages);

    std::vector<mojom::EssentialsGroupPtr> groups;
    for (auto& [id, rows] : essentials)
      groups.push_back(mojom::EssentialsGroup::New(id, std::move(rows)));
    std::optional<std::vector<mojom::EssentialsGroupPtr>> update;
    if (sent_essentials_ != groups) {
      update = mojo::Clone(groups);
      sent_essentials_ = std::move(groups);
    }
    if (!changed.empty() || update)
      page_->ShowSpaces(std::move(changed), std::move(update));
    if (themes_changed)
      spaces().frame_blend.changed.Notify();
  }

  tabs::TabInterface* Find(const std::string& id) {
    auto* tab =
        window_ ? OpenTabData::Find(window_->GetProfile(), id) : nullptr;
    return tab && window_ && !OpenTabData::From(tab).parent() &&
                   std::ranges::contains(SidebarTabs(window_.get()), tab) &&
                   OpenTabData::From(tab).Visible(spaces())
               ? tab
               : nullptr;
  }

  void RenameTab(const std::string& id,
                 const std::string& text,
                 RenameTabCallback callback) override {
    auto* tab = Find(id);
    if (!tab || OpenTabData::From(tab).kind() == TabKind::kEssential ||
        (tab->IsPinned() && Refuses()) ||
        !window_->GetProfile()->GetPrefs()->GetBoolean(
            "open.tabs.rename_tabs")) {
      return std::move(callback).Run(false);
    }
    auto& data = OpenTabData::From(tab);
    const auto label = base::UTF8ToUTF16(text);
    if (label.size() > 256)
      return std::move(callback).Run(false);
    if (text == MakeRow(window_.get(), tab)->name)
      return std::move(callback).Run(true);
    auto previous = data.custom_title();
    data.Rename(tab, text);
    auto* contents = tab->GetContents();
    if (data.custom_title().empty())
      contents->RemoveUserData(&LabelUrl::key);
    else
      contents->SetUserData(
          &LabelUrl::key,
          std::make_unique<LabelUrl>(contents->GetLastCommittedURL()));
    if (!data.custom_title().empty() && data.custom_title() != previous) {
      if (auto* delegate =
              SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost()))
        delegate->Toast("zen-tabs-renamed", "Tab renamed", {});
    }
    std::move(callback).Run(true);
  }
  void Calendar(const std::string& id, const std::string& action) override {
    if (!window_)
      return;
    auto* tab = Find(id);
    if (tab && tab->GetBrowserWindowInterface() == window_.get() &&
        (action == "show" || action == "close" || action == "dismiss" ||
         action == "enable"))
      CalendarPanel(window_.get(), action, tab);
  }
  void RespondIntegrationOffer(const std::string& service,
                               bool accept) override {
    if (window_ && !Refuses() && !spaces().Locked(spaces().active()))
      open_desktop::RespondIntegrationOffer(window_.get(), service, accept);
  }
  void IntegrationOfferShown(const std::string& service) override {
    if (window_)
      open_desktop::IntegrationOfferShown(window_->GetProfile(), service);
  }
  // Fetch only the signed-in account and agenda for this exact anchor.
  // Never pass the account page or its credentials to the WebUI.
  struct Agenda {
    std::string id, context, dates, zone;
    FetchAgendaCallback reply;
    std::unique_ptr<network::SimpleURLLoader> loader;
  };
  std::map<std::string, std::unique_ptr<Agenda>> agendas_;

  tabs::TabInterface* EnabledAnchor(const std::string& id) {
    auto* tab = Find(id);
    if (!tab || tab->GetBrowserWindowInterface() != window_.get() ||
        !CalendarAnchor(tab) ||
        !window_->GetProfile()->GetPrefs()->GetBoolean(
            "open.integrations.google_calendar.prompted"))
      return nullptr;
    return tab;
  }
  // A tab whose events the page can read for reminders. It can belong to another
  // Space or window.
  tabs::TabInterface* ReminderTab(const std::string& id) {
    auto* profile = window_ ? window_->GetProfile() : nullptr;
    auto* tab = profile ? OpenTabData::Find(profile, id) : nullptr;
    return tab &&
                   profile->GetPrefs()->GetBoolean(
                       "open.integrations.google_calendar.prompted") &&
                   std::ranges::contains(CalendarReminderTabs(profile), tab)
               ? tab
               : nullptr;
  }
  GURL CalendarURL(tabs::TabInterface* tab, const std::string& suffix) {
    return GURL("https://calendar.google.com/calendar/u/" + CalendarSlot(tab) +
                suffix);
  }
  void OpenEvent(const std::string& id, const std::string& event_id) override {
    auto* tab = EnabledAnchor(id);
    if (!tab || spaces().calendar_anchor != id ||
        !base::ContainsOnlyChars(event_id,
                                 "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRS"
                                 "TUVWXYZ0123456789_=-"))
      return;
    auto url =
        CalendarURL(tab, event_id == "home" ? "/r/day"
                         : event_id.empty() ? "/r/eventedit"
                                            : "/r/eventedit/" + event_id);
    ActivateTab(tab);
    tab->GetContents()->GetController().LoadURL(
        url, content::Referrer(), ui::PAGE_TRANSITION_LINK, std::string());
  }
  void OpenMeeting(const std::string& id,
                   const std::string& meeting_url) override {
    auto* tab = EnabledAnchor(id);
    GURL url(meeting_url);
    if (!tab || spaces().calendar_anchor != id || !url.is_valid() ||
        !url.SchemeIs("https") || url.has_username() || url.has_password())
      return;
    if (auto* delegate =
            SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost())) {
      delegate->OpenMeetingUrl(id, url);
    }
  }
  void NotifyCalendarEvent(const std::string& id,
                           const std::string& event_key,
                           const std::string& title,
                           const std::string& body,
                           const std::string& event_id,
                           const std::string& meeting_url,
                           double start_ms) override {
    auto* tab = ReminderTab(id);
    if (!tab || event_key.empty() || title.empty() || !std::isfinite(start_ms))
      return;
    const int mins = window_->GetProfile()->GetPrefs()->GetInteger(
        "open.integrations.google_calendar.reminder_minutes");
    if (mins <= 0)
      return;
    if (!base::ContainsOnlyChars(
            event_id,
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_="
            "-")) {
      return;
    }
    GURL parsed_meeting;
    if (!meeting_url.empty()) {
      GURL candidate(meeting_url);
      if (candidate.is_valid() && candidate.SchemeIs("https") &&
          !candidate.has_username() && !candidate.has_password()) {
        parsed_meeting = std::move(candidate);
      }
    }
    if (auto* delegate =
            SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost())) {
      delegate->NotifyCalendarEvent(
          id, event_key, title, body, event_id, parsed_meeting,
          base::Time::FromMillisecondsSinceUnixEpoch(start_ms));
    }
  }

  void FetchAgenda(const std::string& id,
                   const std::string& dates,
                   const std::string& zone,
                   FetchAgendaCallback reply) override {
    auto* tab = ReminderTab(id);
    if (!tab || !RE2::FullMatch(dates, "[0-9]{8}/[0-9]{8}") ||
        !RE2::FullMatch(zone, "[A-Za-z0-9_+/-]{1,80}") ||
        agendas_.contains(CalendarContext(tab)))
      return std::move(reply).Run("failed", "");
    auto context = CalendarContext(tab);
    auto& pending = agendas_[context];
    pending = std::make_unique<Agenda>(
        Agenda{id, context, dates, zone, std::move(reply), nullptr});
    spaces().calendar_states[context] = "loading";
    Request(pending.get(), tab, CalendarURL(tab, "/r"), true);
  }

  void Finish(Agenda* pending, std::string status, std::string html = {}) {
    auto completed = agendas_.extract(pending->context);
    if (window_)
      spaces().calendar_states[pending->context] = status;
    std::move(pending->reply).Run(status, html);
  }

  void Request(Agenda* pending,
               tabs::TabInterface* tab,
               const GURL& url,
               bool lookup) {
    auto request = std::make_unique<network::ResourceRequest>();
    request->url = url;
    request->credentials_mode = network::mojom::CredentialsMode::kInclude;
    request->site_for_cookies = net::SiteForCookies::FromUrl(url);
    constexpr auto annotation =
        net::DefineNetworkTrafficAnnotation("open_calendar_agenda", R"(
      semantics {
        sender: "Open Desktop Calendar"
        description: "Shows the agenda, countdown and reminders of a pinned Calendar tab."
        trigger: "User enables Google Calendar integration for a pinned tab."
        data: "Account, time zone and dates for the selected calendar."
        destination: GOOGLE_OWNED_SERVICE
      }
      policy {
        cookies_allowed: YES
        cookies_store: "Calendar tab storage partition"
        setting: "Off until the user enables Calendar integration."
        policy_exception_justification: "Optional user-enabled integration."
      })");
    pending->loader =
        network::SimpleURLLoader::Create(std::move(request), annotation);
    pending->loader->SetTimeoutDuration(base::Seconds(15));
    pending->loader->SetOnRedirectCallback(base::BindRepeating(
        [](Handler* self, Agenda* job, const GURL& from,
           const net::RedirectInfo& info,
           const network::mojom::URLResponseHead&, std::vector<std::string>*) {
          if (!url::Origin::Create(from).IsSameOriginWith(info.new_url))
            self->Finish(job, info.new_url.host() == "accounts.google.com"
                                  ? "sign-in"
                                  : "failed");
        },
        base::Unretained(this), base::Unretained(pending)));
    auto* partition =
        tab->GetContents()->GetPrimaryMainFrame()->GetStoragePartition();
    pending->loader->DownloadToString(
        partition->GetURLLoaderFactoryForBrowserProcess().get(),
        base::BindOnce(&Handler::Received, base::Unretained(this),
                       base::Unretained(pending), lookup),
        lookup ? network::SimpleURLLoader::kMaxBoundedStringDownloadSize
               : 2 * 1024 * 1024);
  }

  void Received(Agenda* pending, bool lookup, std::optional<std::string> html) {
    auto* tab = ReminderTab(pending->id);
    if (!tab || CalendarContext(tab) != pending->context)
      return Finish(pending, "failed");
    auto* head = pending->loader->ResponseInfo();
    if (!head || !head->headers)
      return Finish(pending, "failed");
    int status = head->headers->response_code();
    if (status == 401 || status == 403)
      return Finish(pending, "sign-in");
    if (!html || status != 200 || !base::IsStringUTF8(*html))
      return Finish(pending, "failed");
    if (!lookup)
      return Finish(pending, "events", std::move(*html));
    std::string email;
    if (!RE2::PartialMatch(
            *html, R"EMAIL(aria-label="[^"]*\(([^)"@\s]+@[^)"\s]+)\))EMAIL",
            &email))
      return Finish(pending, "failed");
    auto url = CalendarURL(
        tab, "/htmlembed?mode=AGENDA&hl=en&dates=" + pending->dates);
    url = net::AppendQueryParameter(url, "ctz", pending->zone);
    Request(pending, tab, net::AppendQueryParameter(url, "src", email), false);
  }

  void SetPill(const std::string& id, bool enabled) override {
    if (auto* tab = Find(id);
        tab && tab->GetBrowserWindowInterface() == window_.get() &&
        OpenTabData::From(tab).kind() == TabKind::kEssential &&
        CalendarAnchor(tab))
      SetCalendarPill(tab, enabled);
  }
  void UnloadOtherSpaces() override {
    if (window_)
      open_desktop::UnloadOtherSpaces(window_.get());
  }
  void ImportFile(const std::string& source,
                  const std::string& json,
                  ImportFileCallback callback) override {
    if (!window_ || window_->GetProfile()->IsOffTheRecord() || Refuses())
      return std::move(callback).Run(false);
    auto doc = json.size() <= kMaxImportBytes
                   ? base::JSONReader::Read(json, base::JSON_PARSE_RFC)
                   : std::nullopt;
    bool accepted = false;
    if (doc && source == "arc" && doc->is_dict()) {
      auto imported = ImportArcSidebar(window_.get(), doc->GetDict(), nullptr);
      accepted = imported && (*imported->FindInt("spaces_imported") > 0 ||
                              *imported->FindInt("essentials_imported") > 0);
    } else if (doc && source == "bookmarks" && doc->is_list()) {
      accepted = ImportBookmarks(window_.get(), doc->GetList()).has_value();
    } else if (doc && source == "space" && doc->is_dict()) {
      accepted = ImportShare(window_.get(), doc->GetDict());
    }
    if (auto* delegate =
            SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost()))
      delegate->Toast(
          "import", accepted ? "Import complete" : "Could not import this file",
          {});
    std::move(callback).Run(accepted);
  }
  void ExportSpace(ExportSpaceCallback callback) override {
    std::string json;
    if (window_ && !window_->GetProfile()->IsOffTheRecord()) {
      auto doc = SerializeSpace(window_.get(), spaces().active());
      if (ValidateShare(doc))
        json = base::WriteJson(doc).value_or("");
    }
    std::move(callback).Run(json);
  }

  void Rendered(uint32_t revision) override {
    if (window_) {
      spaces().SidebarRendered(revision);
      if (!updates_started_) {
        updates_started_ = true;
        updates::StartInBackground();
      }
    }
  }

  void Activate(const std::string& id, bool toggle_selection) override {
    auto* tab = Find(id);
    if (!tab)
      return;
    auto* strip = window_->GetTabStripModel();
    const bool was_multiple = strip->selection_model().size() > 1;
    // Selection belongs to one strip. An unloaded mirror in another window
    // must first come to this window through normal activation.
    if (toggle_selection && tab->GetBrowserWindowInterface() == window_.get()) {
      auto* active = strip->GetActiveTab();
      const auto& data = OpenTabData::From(tab);
      if (spaces().Locked(spaces().active()) || data.lock_tab() ||
          data.Locked(spaces()) || !active ||
          OpenTabData::From(active).lock_tab()) {
        return;
      }
      if (tab->IsSelected()) {
        if (!tab->IsSplit() ||
            strip->selection_model().size() > SplitPanes(tab).size()) {
          strip->DeselectTab(tab->GetHandle());
        }
      } else {
        tabs::TabStripModelSelectionState selection = strip->selection_model();
        selection.AddTabToSelection(tab);
        selection.SetAnchorTab(tab);
        strip->SetSelectionFromModel(std::move(selection));
      }
    } else {
      ActivateInWindow(window_.get(), tab);
    }
    // A change to the selection alone need not send a tab activation event.
    if (toggle_selection || was_multiple)
      ScheduleUpdate();
    if (window_)
      spaces().SidebarActed(id);
  }

  void SelectRange(const std::vector<std::string>& ids,
                   bool additive) override {
    if (!window_ || spaces().Locked(spaces().active()))
      return;
    auto* strip = window_->GetTabStripModel();
    auto* active = strip->GetActiveTab();
    if (!active || OpenTabData::From(active).lock_tab() ||
        OpenTabData::From(active).Locked(spaces())) {
      return;
    }
    std::vector<tabs::TabInterface*> tabs;
    for (const auto& id : ids) {
      auto* tab = Find(id);
      if (!tab || tab->GetBrowserWindowInterface() != window_.get())
        continue;
      const auto& data = OpenTabData::From(tab);
      if (data.lock_tab() || data.Locked(spaces()))
        continue;
      tabs.push_back(tab);
    }
    if (tabs.empty())
      return;
    tabs::TabStripModelSelectionState selection = strip->selection_model();
    if (additive) {
      for (auto* tab : tabs)
        selection.AddTabToSelection(tab);
      selection.SetAnchorTab(tabs.front());
    } else {
      std::unordered_set<tabs::TabInterface*> selected(tabs.begin(),
                                                       tabs.end());
      selected.insert(active);
      selection.SetSelectedTabs(std::move(selected), active, tabs.front());
    }
    strip->SetSelectionFromModel(std::move(selection));
    ScheduleUpdate();
    if (window_)
      spaces().SidebarActed(ids.back());
  }

  void ToggleSplit(const std::string& id) override {
    if (auto* tab = Find(id)) {
      if (tab->GetBrowserWindowInterface() != window_.get()) {
        auto* active = window_->GetTabStripModel()->GetActiveTab();
        ActivateInWindow(window_.get(), tab, /*exchange_active=*/false);
        if (!tab->IsSplit() && active &&
            active->GetBrowserWindowInterface() == window_.get())
          ActivateTab(active);
      }
      open_desktop::ToggleSplit(tab);
      if (window_) {
        spaces().SidebarActed(id);
      }
    }
  }

  void Close(const std::string& id) override {
    if (auto* tab = Find(id)) {
      CloseTab(tab);
    }
  }

  void SetKind(const std::string& id,
               mojom::Kind kind,
               SetKindCallback done) override {
    auto* tab = Find(id);
    if (tab && tab->GetBrowserWindowInterface() != window_.get())
      ActivateInWindow(window_.get(), tab);
    std::move(done).Run(tab && SetTabKind(tab, LocalKind(kind)).empty());
  }

  static MoveTarget LocalTarget(const mojom::MoveTarget& target) {
    return {.section = LocalKind(target.section),
            .space = target.space.value_or(""),
            .folder = target.folder.value_or(""),
            .neighbor = target.neighbor.value_or(""),
            .before = target.before};
  }

  // An empty error is success. Then a model follows, also when nothing changed,
  // so that the page knows when it shows the result.
  void Report(MoveItemsCallback done, std::string error) {
    if (!error.empty())
      return std::move(done).Run(std::move(error), 0);
    ScheduleUpdate();
    std::move(done).Run(std::nullopt, serial_ + 1);
  }

  static TabKind LocalKind(mojom::Kind kind) {
    return kind == mojom::Kind::kEssential ? TabKind::kEssential
           : kind == mojom::Kind::kPinned  ? TabKind::kPinned
                                           : TabKind::kNormal;
  }

  void Move(const std::string& id, const std::string& space_id) override {
    auto* tab = Find(id);
    auto* space = window_ ? spaces().Find(space_id) : nullptr;
    if (tab && space && !tab->IsSplit() &&
        OpenTabData::From(tab).kind() != TabKind::kEssential) {
      MoveTab(tab, *space);
    }
  }

  void MoveItems(const std::vector<std::string>& ids,
                 mojom::MoveTargetPtr target,
                 MoveItemsCallback done) override {
    Report(std::move(done),
           window_ ? open_desktop::MoveItems(window_.get(), ids,
                                             LocalTarget(*target))
                   : "no-window");
  }

  void OpenDropped(mojom::MoveTargetPtr target,
                   OpenDroppedCallback done) override {
    auto* delegate = window_ ? SidebarOverlayDelegate::Get(
                                   window_->GetUnownedUserDataHost())
                             : nullptr;
    if (!delegate)
      return Report(std::move(done), "no-window");
    delegate->OpenDropped(LocalTarget(*target),
                          base::BindOnce(&Handler::Report,
                                         replies_.GetWeakPtr(),
                                         std::move(done)));
  }

  void DragOut(const std::vector<std::string>& ids,
               mojom::DragPicturePtr picture,
               DragOutCallback done) override {
    auto* delegate = window_ ? SidebarOverlayDelegate::Get(
                                   window_->GetUnownedUserDataHost())
                             : nullptr;
    const auto known = [&](const std::string& id) {
      return Find(id) || FindFolder(id);
    };
    if (!delegate || ids.empty() || !std::ranges::all_of(ids, known))
      return std::move(done).Run(mojom::DragEnd::kBack);
    delegate->DragOut(ids, std::move(picture), std::move(done));
  }

  void GetDrag(GetDragCallback done) override {
    auto* delegate = window_ ? SidebarOverlayDelegate::Get(
                                   window_->GetUnownedUserDataHost())
                             : nullptr;
    std::move(done).Run(delegate ? delegate->CurrentDrag() : nullptr);
  }

  void NewTab() override {
    if (window_ && !spaces().Locked(spaces().active())) {
      if (auto* delegate =
              SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost()))
        delegate->NewTab();
    }
  }

  void DismissUrlbar() override {
    if (window_) {
      if (auto* delegate =
              SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost()))
        delegate->DismissUrlbar();
    }
  }

  void SetHold(mojom::SidebarHold hold, bool enabled) override {
    if (window_) {
      if (auto* delegate =
              SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost()))
        delegate->SetSidebarHold(hold, enabled);
    }
  }

  void Dismiss() override {
    if (window_) {
      if (auto* delegate =
              SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost()))
        delegate->DismissSidebar();
    }
  }

  void CloseUnpinned() override {
    if (window_) {
      open_desktop::CloseUnpinned(window_.get());
    }
  }

  void ResetPinnedTab(const std::string& id, bool duplicate) override {
    if (auto* tab = Find(id)) {
      ResetPinFromSidebar(window_.get(), tab, duplicate);
    }
  }

  void UnloadTab(const std::string& id) override {
    // The trailing pin button follows Accel+W, including for Live Folder
    // items where an explicit Close would dismiss the item from the feed.
    auto* tab = Find(id);
    if (!tab || !tab->IsPinned() || HandlePinnedClose(tab))
      return;
    tab->GetBrowserWindowInterface()->GetTabStripModel()->CloseTab(
        tab->GetHandle(), CLOSE_USER_GESTURE | CLOSE_CREATE_HISTORICAL_TAB);
  }

  void ToggleFolder(const std::string& id, ToggleFolderCallback done) override {
    // A drag closes the folders that it opened, also from another Space.
    const auto* folder = window_ ? spaces().FindFolder(id) : nullptr;
    const bool accepted = folder && !spaces().Locked(folder->space);
    if (accepted)
      spaces().SetFolderCollapsed(window_.get(), id, !folder->collapsed);
    std::move(done).Run(accepted);
  }

  void UnloadFolder(const std::string& id) override {
    if (const auto* folder = FindFolder(id)) {
      open_desktop::UnloadFolder(window_.get(), *folder);
    }
  }

  const Folder* FindFolder(const std::string& id) {
    const auto* folder = window_ ? spaces().FindFolder(id) : nullptr;
    return folder && folder->space == spaces().active() &&
                   !spaces().Locked(folder->space)
               ? folder
               : nullptr;
  }

  void CreateFolder(const std::vector<std::string>& ids,
                    const std::string& name,
                    const std::optional<std::string>& parent_id) override {
    const auto* parent = parent_id ? FindFolder(*parent_id) : nullptr;
    if (!window_ || (parent_id && !parent) || name.size() > 400) {
      return;
    }
    std::vector<tabs::TabInterface*> tabs;
    base::flat_set<std::string> seen;
    for (const auto& id : ids) {
      auto* tab = Find(id);
      if (!tab || !seen.insert(id).second) {
        return;
      }
      tabs.push_back(tab);
    }
    static_cast<void>(
        open_desktop::CreateFolder(window_.get(), tabs, name, parent));
  }

  void RenameFolder(const std::string& id, const std::string& name) override {
    if (FindFolder(id) && name.size() <= 400 && !Refuses()) {
      spaces().RenameFolder(window_.get(), id, name.empty() ? "Folder" : name);
    }
  }

  void MoveToFolder(const std::string& id,
                    const std::optional<std::string>& folder_id) override {
    const auto* folder = folder_id ? FindFolder(*folder_id) : nullptr;
    if (auto* tab = Find(id); tab && (!folder_id || folder)) {
      MoveTabToFolder(tab, folder);
    }
  }

  void SwitchSpace(const std::string& id) override {
    if (auto* space = window_ ? spaces().Find(id) : nullptr) {
      if (id != spaces().active())
        RecordMove(window_->GetProfile(), kMoveSpace);
      ActivateSpace(window_.get(), *space);
    }
  }

  void SwipeSpace(int32_t direction) override {
    if (window_ && direction)
      CycleSpace(window_.get(), direction > 0);
  }

  void SettleSpace(const std::string& id, SettleSpaceCallback done) override {
    SwitchSpace(id);
    if (window_ && page_.is_bound()) {
      weak_.InvalidateWeakPtrs();
      SendModel();
    }
    std::move(done).Run();
  }

  void BlendSpaces(const std::string& from,
                   const std::string& to,
                   double progress) override {
    if (!(progress >= 0 && progress <= 1)) {
      receiver_.ReportBadMessage("Space blend out of range");
      return;
    }
    if (!window_)
      return;
    // The step is this page's. Without the page the frame shows the active
    // Space again.
    if (!end_blend_) {
      end_blend_ = base::ScopedClosureRunner(base::BindOnce(
          [](base::WeakPtr<BrowserWindowInterface> window) {
            if (auto* spaces =
                    window ? WindowSpaces::MaybeFrom(window.get()) : nullptr) {
              spaces->frame_blend.from.clear();
              spaces->frame_blend.to.clear();
              spaces->frame_blend.progress = 0;
            }
          },
          window_));
    }
    auto& blend = spaces().frame_blend;
    blend.from = from;
    blend.to = to;
    blend.progress = progress;
    blend.changed.Notify();
  }

  void PageGone() {
    if (end_blend_ && window_) {
      end_blend_.RunAndReset();
      spaces().frame_blend.changed.Notify();
    }
  }

  void ToggleSpaceLock(const std::string& id) override {
    if (window_ && spaces().lock())
      spaces().lock()->Toggle(window_.get(), id);
  }

  void LockSpacesNow() override {
    if (window_ && spaces().lock() && spaces().lock()->can_lock())
      spaces().lock()->LockNow();
  }

  void RequestSpaceUnlock() override {
    if (window_ && spaces().lock())
      spaces().lock()->Retry(window_.get());
  }

  void StopAgent(const std::string& space_id) override {
    if (window_)
      agents::Stop(window_->GetProfile(), space_id);
  }

  void ContinueAgent(const std::string& space_id) override {
    if (window_)
      agents::Continue(window_->GetProfile(), space_id);
  }

  void OpenSpaceMenu(const std::string& id) override {
    if (auto* space = window_ ? spaces().Find(id) : nullptr;
        page_.is_bound() && space && id == spaces().active()) {
      page_->EditSpace(
          mojom::Space::New(id, space->name, space->icon,
                            spaces().lock() && spaces().lock()->Enabled(id),
                            spaces().Locked(id), nullptr));
    }
  }

  void OpenSpaceColorPicker(const std::string& id,
                            int32_t anchor_x,
                            int32_t anchor_y) override {
    if (!window_ || Refuses() || window_->GetProfile()->IsOffTheRecord())
      return;
    const auto* space = spaces().Find(id);
    if (!space || spaces().Locked(id))
      return;
    if (auto* delegate =
            SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost())) {
      delegate->OpenSpaceColorPicker(id, gfx::Point(anchor_x, anchor_y));
    }
  }

  void OpenLibrary(OpenLibraryCallback done) override {
    auto* delegate =
        window_ ? SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost())
                : nullptr;
    if (delegate) {
      auto* downloads = DownloadTracker::For(window_->GetProfile());
      const DownloadSnapshot snap =
          downloads ? downloads->Snapshot() : DownloadSnapshot();
      if (snap.needs_answer && !snap.attention_guid.empty() &&
          delegate->OpenDownloadWarningBubble(snap.attention_guid)) {
        // Opened (or closed) Chromium's warning bubble for this item.
      } else if (snap.needs_answer) {
        delegate->ToggleLibrary("downloads", /*allow_hidden=*/true,
                                /*keep_open=*/true);
      } else if (snap.ring != mojom::DownloadRing::kNone ||
                 snap.badge != mojom::DownloadBadge::kNone) {
        delegate->ToggleLibrary("downloads", /*allow_hidden=*/true,
                                /*keep_open=*/false);
      } else {
        delegate->ToggleLibrary("", /*allow_hidden=*/false,
                                /*keep_open=*/false);
      }
    }
    std::move(done).Run(delegate != nullptr);
  }

  void CreateNew() override { NewSpace(); }

  void CreateSpace(const std::string& name,
                   const std::optional<std::string>& icon,
                   uint32_t color) override {
    if (window_ && ValidSpace(name, icon) && !Refuses() &&
        !window_->GetProfile()->IsOffTheRecord()) {
      auto id = spaces().Create(window_.get(), name, icon);
      auto* space = spaces().Find(id);
      space->theme_json = SpaceTheme(color);
      spaces().UpdateSpace(window_.get(), *space);
      SwitchSpace(id);
    }
  }

  void RenameSpace(const std::string& id, const std::string& name) override {
    if (auto* space = window_ ? spaces().Find(id) : nullptr;
        space && ValidSpace(name, std::nullopt) && !Refuses()) {
      spaces().Rename(window_.get(), *space, name);
    }
  }

  void OpenTabMenu(const std::string& id, int32_t x, int32_t y) override {
    if (!window_ || !Find(id))
      return;
    if (auto* delegate =
            SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost())) {
      delegate->OpenTabMenu(id, x, y);
    }
  }

  void ToggleMute(const std::string& id) override {
    if (auto* tab = Find(id)) {
      auto* contents = tab->GetContents();
      contents->SetAudioMuted(!contents->IsAudioMuted());
      ScheduleUpdate();
    }
  }

  void DropLink(const std::string& id,
                const std::string& url,
                DropLinkCallback callback) override {
    const GURL link(url);
    const auto* tab = Find(id);
    if (!tab || !link.is_valid() || !link.SchemeIsHTTPOrHTTPS()) {
      std::move(callback).Run(false);
      return;
    }
    auto* contents = tab->GetContents();
    content::NavigationController::LoadURLParams params(link);
    params.transition_type = ui::PAGE_TRANSITION_LINK;
    contents->GetController().LoadURLWithParams(params);
    std::move(callback).Run(true);
  }

  tabs::TabInterface* FindAnyTab(const std::string& id) {
    if (!window_) {
      return nullptr;
    }
    auto* tab = OpenTabData::Find(window_->GetProfile(), id);
    return tab && tab->GetBrowserWindowInterface() == window_.get() &&
                   !OpenTabData::From(tab).Locked(spaces()) &&
                   !OpenTabData::From(tab).lock_tab()
               ? tab
               : nullptr;
  }

  void MediaAction(const std::string& tab_id,
                   const std::string& action) override {
    if (!window_) {
      return;
    }
    auto* ctrl = media_controls::MediaControlsController::From(window_.get());
    auto* tab = FindAnyTab(tab_id);
    if (ctrl && tab) {
      ctrl->RunAction(tab, action);
    }
  }

  void MediaSeek(const std::string& tab_id, double position_seconds) override {
    if (!window_) {
      return;
    }
    auto* ctrl = media_controls::MediaControlsController::From(window_.get());
    auto* tab = FindAnyTab(tab_id);
    if (ctrl && tab) {
      ctrl->SeekTo(tab, position_seconds);
    }
  }

  void CreateLiveFolder(const std::string& type,
                        const std::string& url,
                        const std::string& name,
                        CreateLiveFolderCallback callback) override {
    const bool is_rss = type == "rss";
    const bool is_github_pr = type == "github:pull-requests";
    const bool is_github_issues = type == "github:issues";
    if (!window_ || window_->GetProfile()->IsOffTheRecord() ||
        (!is_rss && !is_github_pr && !is_github_issues) || Refuses()) {
      return std::move(callback).Run(std::nullopt);
    }
    std::string trimmed;
    base::TrimWhitespaceASCII(url, base::TRIM_ALL, &trimmed);
    if (trimmed.empty() && !is_rss) {
      trimmed = is_github_pr ? "https://github.com/pulls"
                             : "https://github.com/issues/assigned";
    }
    GURL parsed(trimmed);
    if (!parsed.is_valid() || !parsed.SchemeIsHTTPOrHTTPS()) {
      if (auto* delegate =
              SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost())) {
        delegate->Toast(
            "live-folder-invalid-url", "Failed to create the Live Folder",
            "The feed URL is invalid. Check the address and try again");
      }
      return std::move(callback).Run(std::nullopt);
    }
    std::move(callback).Run(
        live_folders::Create(window_.get(), type, parsed, name));
  }

  void RefreshLiveFolder(const std::string& id) override {
    const auto* folder = FindFolder(id);
    if (folder && folder->is_live_folder) {
      live_folders::Refresh(id, base::DoNothing());
    }
  }

  void UpdateLiveFolder(const std::string& id,
                        const std::optional<std::string>& url,
                        double interval_ms,
                        int32_t max_items,
                        double time_range_ms) override {
    const auto* folder = FindFolder(id);
    if (!folder || !folder->is_live_folder) {
      return;
    }
    std::optional<GURL> parsed_url;
    if (url.has_value()) {
      std::string trimmed;
      base::TrimWhitespaceASCII(*url, base::TRIM_ALL, &trimmed);
      GURL candidate(trimmed);
      if (!candidate.is_valid() || !candidate.SchemeIsHTTPOrHTTPS()) {
        if (auto* delegate = SidebarOverlayDelegate::Get(
                window_->GetUnownedUserDataHost())) {
          delegate->Toast(
              "live-folder-invalid-url", "Failed to update the Live Folder",
              "The feed URL is invalid. Check the address and try again");
        }
        return;
      }
      parsed_url = std::move(candidate);
    }
    live_folders::UpdateOptions(
        id, std::move(parsed_url),
        interval_ms > 0 ? std::make_optional(static_cast<int64_t>(interval_ms))
                        : std::nullopt,
        max_items > 0 ? std::make_optional(max_items) : std::nullopt,
        time_range_ms >= 0
            ? std::make_optional(static_cast<int64_t>(time_range_ms))
            : std::nullopt);
  }

  void RetryLiveFolder(const std::string& id) override {
    const auto* folder = FindFolder(id);
    if (folder && folder->is_live_folder) {
      live_folders::RetryErrorAction(window_.get(), id);
    }
  }

  void DeleteFolder(const std::string& id) override {
    if (FindFolder(id) && !Refuses()) {
      live_folders::DeleteFolder(window_.get(), id);
    }
  }

  void RestartToUpdate() override {
    if (updates::GetStatus().ready)
      chrome::AttemptRestart();
  }

  const base::WeakPtr<BrowserWindowInterface> window_;
  bool scheduled_ = false;
  uint32_t serial_ = 0;
  uint32_t sent_download_event_seq_ = 0;
  bool updates_started_ = false;
  std::optional<std::string> reveal_folder_;
  // What the page last got from ShowSpaces.
  std::map<std::string, mojom::SpacePagePtr> sent_pages_;
  std::optional<std::string> sent_single_theme_json_;
  std::optional<std::vector<mojom::EssentialsGroupPtr>> sent_essentials_;
  base::CallbackListSubscription changes_;
  base::CallbackListSubscription media_changes_;
  base::CallbackListSubscription move_selected_;
  base::CallbackListSubscription update_changes_;
  base::CallbackListSubscription download_changes_;
  PrefChangeRegistrar pref_registrar_;
  base::ScopedObservation<tabs_api::TabStripService,
                          tabs_api::observation::TabStripApiBatchedObserver>
      observation_{this};
  mojo::Remote<mojom::SidebarPage> page_;
  mojo::Receiver<mojom::Sidebar> receiver_;
  base::ScopedClosureRunner end_blend_;
  base::WeakPtrFactory<Handler> weak_{this};
  base::WeakPtrFactory<Handler> settled_{this};
  base::WeakPtrFactory<Handler> replies_{this};
};

WEB_UI_CONTROLLER_TYPE_IMPL(SidebarUI)

SidebarUI::SidebarUI(content::WebUI* web_ui) : ui::MojoWebUIController(web_ui) {
  auto* context = web_ui->GetWebContents()->GetBrowserContext();
  content::URLDataSource::Add(
      context,
      std::make_unique<FaviconSource>(Profile::FromBrowserContext(context),
                                      chrome::FaviconUrlFormat::kFavicon2));
  // Library shows each download with the icon that the system gives its file.
  content::URLDataSource::Add(context, std::make_unique<FileIconSource>());
  Serve(web_ui, "open-sidebar", IDR_OPEN_DESKTOP_SIDEBAR_HTML);
}

SidebarUI::~SidebarUI() = default;

bool SidebarUI::IsLabelUrlCurrent(content::WebContents* contents) {
  auto* label = static_cast<LabelUrl*>(contents->GetUserData(&LabelUrl::key));
  return !label || label->url == contents->GetLastCommittedURL();
}

SidebarUI* SidebarUI::ForContents(content::WebContents* contents) {
  auto* ui = contents ? contents->GetWebUI() : nullptr;
  auto* controller = ui ? ui->GetController() : nullptr;
  return controller ? controller->GetAs<SidebarUI>() : nullptr;
}

void SidebarUI::Attach(content::WebContents* contents,
                       BrowserWindowInterface* window) {
  contents->SetUserData(kHostKey, std::make_unique<Host>(window));
}

void SidebarUI::AllowMenus(content::WebContents* contents,
                           BrowserWindowInterface* window) {
  contents->SetUserData(kMenuHostKey, std::make_unique<Host>(window));
}

void SidebarUI::RevealFolder(const std::string& id) {
  if (handler_)
    handler_->RevealFolder(id);
}

void SidebarUI::SetImplicitHover(bool hovered) {
  if (handler_) {
    handler_->SetImplicitHover(hovered);
  }
}

void SidebarUI::SetPresentation(bool card, bool concealed) {
  if (handler_) {
    handler_->SetPresentation(card, concealed);
  }
}

void SidebarUI::SetFrameGeometry(int top, int height) {
  if (handler_) {
    handler_->SetFrameGeometry(top, height);
  }
}

void SidebarUI::NewSpace() {
  if (handler_)
    handler_->NewSpace();
}

void SidebarUI::BeginTabEdit(const std::string& id, bool new_folder) {
  if (handler_)
    handler_->BeginTabEdit(id, new_folder);
}

void SidebarUI::EditTab(const std::string& id,
                        const std::string& text,
                        bool commit,
                        mojom::SidebarPage::EditTabCallback callback) {
  if (!handler_)
    return std::move(callback).Run(false);
  handler_->EditTab(id, text, commit, std::move(callback));
}

void SidebarUI::GetRowBounds(
    mojom::SidebarPage::GetRowBoundsCallback callback) {
  if (handler_) {
    handler_->GetRowBounds(std::move(callback));
  } else {
    std::move(callback).Run(std::nullopt);
  }
}

void SidebarUI::BindInterface(mojo::PendingReceiver<mojom::Sidebar> receiver) {
  auto* host =
      static_cast<Host*>(web_ui()->GetWebContents()->GetUserData(kHostKey));
  // Typing the same URL in a tab grants no window access.
  if (host && host->window) {
    handler_ =
        std::make_unique<Handler>(host->window.get(), std::move(receiver));
  }
}

void SidebarUI::BindInterface(
    mojo::PendingReceiver<mojom::UrlbarHandler> receiver) {
  OverlayPipe<mojom::UrlbarHandler>::Bind(web_ui()->GetWebContents(),
                                          std::move(receiver));
}

void SidebarUI::BindInterface(
    mojo::PendingReceiver<mojom::PageSurfaceHandler> receiver) {
  OverlayPipe<mojom::PageSurfaceHandler>::Bind(web_ui()->GetWebContents(),
                                               std::move(receiver));
}

void SidebarUI::BindInterface(
    mojo::PendingReceiver<mojom::ToastHandler> receiver) {
  OverlayPipe<mojom::ToastHandler>::Bind(web_ui()->GetWebContents(),
                                         std::move(receiver));
}

void SidebarUI::BindInterface(
    mojo::PendingReceiver<mojom::TranslateBarHandler> receiver) {
  OverlayPipe<mojom::TranslateBarHandler>::Bind(web_ui()->GetWebContents(),
                                                std::move(receiver));
}

void SidebarUI::BindInterface(
    mojo::PendingReceiver<mojom::SpaceColorHandler> receiver) {
  OverlayPipe<mojom::SpaceColorHandler>::Bind(web_ui()->GetWebContents(),
                                              std::move(receiver));
}

void SidebarUI::BindInterface(
    mojo::PendingReceiver<mojom::SiteHandler> receiver) {
  OverlayPipe<mojom::SiteHandler>::Bind(web_ui()->GetWebContents(),
                                        std::move(receiver));
}

void SidebarUI::BindInterface(
    mojo::PendingReceiver<mojom::PanelHandler> receiver) {
  OverlayPipe<mojom::PanelHandler>::Bind(web_ui()->GetWebContents(),
                                        std::move(receiver));
}

void SidebarUI::BindInterface(
    mojo::PendingReceiver<mojom::ContextMenuHandler> receiver) {
  auto* page = web_ui()->GetWebContents();
  auto* host = static_cast<Host*>(page->GetUserData(kHostKey));
  if (!host)
    host = static_cast<Host*>(page->GetUserData(kMenuHostKey));
  auto* delegate = host && host->window
                       ? SidebarOverlayDelegate::Get(
                             host->window->GetUnownedUserDataHost())
                       : nullptr;
  if (delegate)
    delegate->BindMenu(std::move(receiver), page);
}

WEB_UI_CONTROLLER_TYPE_IMPL(OverlayUI)

OverlayUI::~OverlayUI() = default;

void OverlayUI::BindInterface(mojo::PendingReceiver<mojom::Glance> receiver) {
  if (web_ui()->GetWebContents()->GetUserData(kHostKey)) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }
}

void OverlayUI::Run(mojom::GlanceAction action) {
  auto* host =
      static_cast<Host*>(web_ui()->GetWebContents()->GetUserData(kHostKey));
  if (host->window) {
    RunGlance(host->window.get(),
              action == mojom::GlanceAction::kClose   ? GlanceCommand::kClose
              : action == mojom::GlanceAction::kSplit ? GlanceCommand::kSplit
                                                      : GlanceCommand::kExpand);
  }
}

OverlayUI::OverlayUI(content::WebUI* web_ui) : MojoWebUIController(web_ui) {
  Serve(web_ui, "open-overlay", IDR_OPEN_DESKTOP_OVERLAY_HTML);
}

void RegisterConfigs(content::WebUIConfigMap& map) {
  map.AddWebUIConfig(std::make_unique<content::DefaultWebUIConfig<SidebarUI>>(
      content::kChromeUIScheme, "open-sidebar"));
  map.AddWebUIConfig(std::make_unique<content::DefaultWebUIConfig<OverlayUI>>(
      content::kChromeUIScheme, "open-overlay"));
  map.AddWebUIConfig(std::make_unique<PagesUIConfig>());
}

}  // namespace open_desktop
