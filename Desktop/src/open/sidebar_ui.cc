#include "open/sidebar_ui.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "components/prefs/pref_service.h"
#include "open/share.h"
#include "open/sidebar_import.h"

#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/browser_commands.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/escape.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_service_feature.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/grit/open_desktop_resources.h"
#include "chrome/grit/open_desktop_resources_map.h"
#include "components/browser_apis/tab_strip/observation/tab_strip_api_batched_observer.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/tab_actions.h"
#include "ui/webui/webui_util.h"

namespace open_desktop {
DEFINE_USER_DATA(SidebarOverlayDelegate);
namespace {

constexpr char kHostKey[] = "open.sidebar.window";

struct Host : base::SupportsUserData::Data {
  explicit Host(BrowserWindowInterface* browser)
      : window(browser->GetWeakPtr()) {}
  base::WeakPtr<BrowserWindowInterface> window;
};

std::optional<std::string> Favicon(const GURL& url) {
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return std::nullopt;
  }
  return "chrome://favicon2/?size=16&scale_factor=2x&page_url=" +
         base::EscapeQueryParamValue(url.spec(), false);
}

void Serve(content::WebUI* ui, const char* host, int html) {
  auto* source = content::WebUIDataSource::CreateAndAdd(
      ui->GetWebContents()->GetBrowserContext(), host);
  webui::SetupWebUIDataSource(source, kOpenDesktopResources, html);
}

mojom::RowPtr MakeRow(BrowserWindowInterface* window, tabs::TabInterface* tab) {
  const auto& data = OpenTabData::From(tab);
  auto* contents = tab->GetContents();
  auto row = mojom::Row::New();
  row->id = OpenTabData::Id(tab);
  auto title = data.Title(tab);
  row->name = title.empty() ? contents->GetVisibleURL().spec()
                            : base::UTF16ToUTF8(title);
  if (auto split = tab->GetSplit()) {
    row->split_id = split->ToString();
  }
  const bool local = tab->GetBrowserWindowInterface() == window;
  row->active = IsActiveInWindow(window, tab) ||
                (data.glance() && IsActiveInWindow(window, data.glance()));
  row->favicon_url = Favicon(tab->GetURL());
  row->unloaded =
      !local || !contents->GetPrimaryMainFrame()->IsRenderFrameLive();
  row->multiselected = local && tab->IsSelected() &&
                       window->GetTabStripModel()->selection_model().size() > 1;
  row->audible = contents->IsCurrentlyAudible();
  if (data.Changed(tab)) {
    const auto& pin = *data.pinned_entry();
    row->changed_url = mojom::ChangedUrl::New(
        Favicon(pin.virtual_url()), pin.title().empty()
                                        ? pin.virtual_url().spec()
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
  node->name = folder.name;
  node->collapsed = folder.collapsed;
  node->revealed.assign(folder.revealed.begin(), folder.revealed.end());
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
  }

  void SetImplicitHover(bool hovered) {
    if (page_.is_bound()) {
      page_->SetImplicitHover(hovered);
    }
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
    changes_ = spaces().Observe(
        base::BindRepeating(&Handler::ScheduleUpdate, base::Unretained(this)));
    SendModel();
  }

  WindowSpaces& spaces() { return WindowSpaces::From(window_.get()); }

  void OnTabEvents(const std::vector<tabs_api::mojom::TabsEventPtr>&) override {
    ScheduleUpdate();
    if (window_)
      spaces().NotifyPeers(window_.get());
  }

  void OnTabStripServiceDestroyed() override {
    observation_.Reset();
    changes_ = {};
    weak_.InvalidateWeakPtrs();
    receiver_.reset();
    scheduled_ = false;
    page_.reset();
  }

  // Pinning can move a tab and change selection within a single mutation.
  // Project the owning strip only after it has finished notifying observers.
  void ScheduleUpdate() {
    if (page_.is_bound() && !scheduled_) {
      scheduled_ = true;
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&Handler::SendModel, weak_.GetWeakPtr()));
    }
  }

  void SendModel() {
    scheduled_ = false;
    if (!window_) {
      return;
    }
    auto model = mojom::SidebarModel::New();
    model->revision = spaces().requested_revision();
    model->split_limit = spaces().split_limit();
    model->active_space_id = spaces().active();
    model->library_open = spaces().library_open();
    model->can_rename =
        window_->GetProfile()->GetPrefs()->GetBoolean("open.tabs.rename_tabs");
    auto panel = CalendarPanel(window_.get(), "");
    model->calendar_anchor = spaces().calendar_anchor;
    model->calendar_prompt =
        panel.FindBool("open").value() && !panel.FindBool("prompted").value();
    model->folders_available = !window_->GetProfile()->IsOffTheRecord();
    for (const auto& space : spaces().all()) {
      model->spaces.push_back(
          mojom::Space::New(space.id, space.name, space.icon));
    }
    for (auto* tab : SidebarTabs(window_.get())) {
      auto& data = OpenTabData::From(tab);
      if (data.parent() || !data.Visible(spaces())) {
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
    for (const auto& item :
         PinnedItems(window_.get(), model->active_space_id)) {
      model->pinned.push_back(MakeItem(window_.get(), item));
    }
    for (auto* tab : SidebarTabs(window_.get())) {
      if (CalendarAnchor(tab) && OpenTabData::From(tab).Visible(spaces())) {
        model->calendar_tabs.push_back(OpenTabData::Id(tab));
        if (CalendarPill(tab))
          model->calendar_pills.push_back(OpenTabData::Id(tab));
      }
    }
    page_->ShowSidebar(std::move(model));
  }

  tabs::TabInterface* Find(const std::string& id) {
    auto* tab = OpenTabData::Find(id);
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
        !window_->GetProfile()->GetPrefs()->GetBoolean(
            "open.tabs.rename_tabs")) {
      return std::move(callback).Run(false);
    }
    auto& data = OpenTabData::From(tab);
    auto previous = data.custom_title();
    data.Rename(tab, text);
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
    if (action == "show" || action == "close" || action == "dismiss" ||
        action == "enable")
      CalendarPanel(window_.get(), action, Find(id));
  }
  void SetPill(const std::string& id, bool enabled) override {
    if (auto* tab = Find(id); tab && CalendarAnchor(tab))
      SetCalendarPill(tab, enabled);
  }
  void UnloadOtherSpaces() override {
    if (window_)
      open_desktop::UnloadOtherSpaces(window_.get());
  }
  void ImportFile(const std::string& source,
                  const std::string& json,
                  ImportFileCallback callback) override {
    if (!window_ || window_->GetProfile()->IsOffTheRecord())
      return std::move(callback).Run(false);
    auto doc = base::JSONReader::Read(json, base::JSON_PARSE_RFC);
    bool accepted = false;
    if (doc && source == "arc" && doc->is_dict()) {
      auto imported = ImportArcSidebar(window_.get(), doc->GetDict(), nullptr);
      accepted = imported.FindInt("spaces_imported").value_or(0) > 0 ||
                 imported.FindInt("essentials_imported").value_or(0) > 0;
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
    }
  }

  void Activate(const std::string& id) override {
    auto* tab = OpenTabData::Find(id);
    if (window_ && tab && !OpenTabData::From(tab).parent() &&
        std::ranges::contains(SidebarTabs(window_.get()), tab) &&
        OpenTabData::From(tab).Visible(spaces())) {
      ActivateInWindow(window_.get(), tab);
      if (window_) {
        spaces().SidebarActed(id);
      }
    }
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
    const TabKind target = kind == mojom::Kind::kEssential ? TabKind::kEssential
                           : kind == mojom::Kind::kPinned  ? TabKind::kPinned
                                                           : TabKind::kNormal;
    if (tab && tab->GetBrowserWindowInterface() != window_.get())
      ActivateInWindow(window_.get(), tab);
    std::move(done).Run(tab && SetTabKind(tab, target).empty());
  }

  void Move(const std::string& id, const std::string& space_id) override {
    auto* tab = Find(id);
    auto* space = window_ ? spaces().Find(space_id) : nullptr;
    if (tab && space && !tab->IsSplit() &&
        OpenTabData::From(tab).kind() != TabKind::kEssential) {
      MoveTab(tab, *space);
    }
  }

  void NewTab() override {
    if (window_) {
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

  void CloseUnpinned() override {
    if (window_) {
      open_desktop::CloseUnpinned(window_.get());
    }
  }

  void ResetPinnedTab(const std::string& id) override {
    if (auto* tab = Find(id); tab && tab->IsPinned()) {
      ResetPin(tab, false);
    }
  }

  void UnloadTab(const std::string& id) override {
    if (auto* tab = Find(id); tab && tab->IsPinned()) {
      ResetPin(tab, true);
    }
  }

  void ToggleFolder(const std::string& id, ToggleFolderCallback done) override {
    const auto* folder = FindFolder(id);
    if (folder) {
      spaces().SetFolderCollapsed(window_.get(), id, !folder->collapsed);
    }
    std::move(done).Run(!!folder);
  }

  void UnloadFolder(const std::string& id) override {
    if (const auto* folder = FindFolder(id)) {
      open_desktop::UnloadFolder(window_.get(), *folder);
    }
  }

  const Folder* FindFolder(const std::string& id) {
    const auto* folder = window_ ? spaces().FindFolder(id) : nullptr;
    return folder && folder->space == spaces().active() ? folder : nullptr;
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
    if (FindFolder(id) && name.size() <= 400) {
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
      ActivateSpace(window_.get(), *space);
    }
  }

  void OpenSpaceMenu(const std::string& id) override {
    if (auto* space = window_ ? spaces().Find(id) : nullptr;
        page_.is_bound() && space && id == spaces().active()) {
      page_->EditSpace(mojom::Space::New(id, space->name, space->icon));
    }
  }

  void OpenLibrary(OpenLibraryCallback done) override {
    auto* delegate =
        window_ ? SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost())
                : nullptr;
    if (delegate)
      delegate->ToggleLibrary();
    std::move(done).Run(delegate != nullptr);
  }

  void OpenLibraryPage(bool history) override {
    if (!window_ || !spaces().library_open())
      return;
    SidebarOverlayDelegate::Get(window_->GetUnownedUserDataHost())
        ->ToggleLibrary();
    chrome::ExecuteCommand(window_.get(),
                           history ? IDC_SHOW_HISTORY : IDC_SHOW_DOWNLOADS);
  }

  void CreateNew() override {
    if (page_.is_bound()) {
      page_->EditSpace(nullptr);
    }
  }

  void CreateSpace(const std::string& name,
                   const std::optional<std::string>& icon) override {
    if (window_ && ValidSpace(name, icon) &&
        !window_->GetProfile()->IsOffTheRecord()) {
      auto id = spaces().Create(window_.get(), name, icon);
      SwitchSpace(id);
    }
  }

  void RenameSpace(const std::string& id, const std::string& name) override {
    if (auto* space = window_ ? spaces().Find(id) : nullptr;
        space && ValidSpace(name, std::nullopt)) {
      spaces().Rename(window_.get(), *space, name);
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

  const base::WeakPtr<BrowserWindowInterface> window_;
  bool scheduled_ = false;
  base::CallbackListSubscription changes_;
  base::ScopedObservation<tabs_api::TabStripService,
                          tabs_api::observation::TabStripApiBatchedObserver>
      observation_{this};
  mojo::Remote<mojom::SidebarPage> page_;
  mojo::Receiver<mojom::Sidebar> receiver_;
  base::WeakPtrFactory<Handler> weak_{this};
};

WEB_UI_CONTROLLER_TYPE_IMPL(SidebarUI)

SidebarUI::SidebarUI(content::WebUI* web_ui) : ui::MojoWebUIController(web_ui) {
  auto* context = web_ui->GetWebContents()->GetBrowserContext();
  content::URLDataSource::Add(
      context,
      std::make_unique<FaviconSource>(Profile::FromBrowserContext(context),
                                      chrome::FaviconUrlFormat::kFavicon2));
  Serve(web_ui, "open-sidebar", IDR_OPEN_DESKTOP_SIDEBAR_HTML);
}

SidebarUI::~SidebarUI() = default;

SidebarUI* SidebarUI::ForContents(content::WebContents* contents) {
  auto* ui = contents ? contents->GetWebUI() : nullptr;
  auto* controller = ui ? ui->GetController() : nullptr;
  return controller ? controller->GetAs<SidebarUI>() : nullptr;
}

void SidebarUI::Attach(content::WebContents* contents,
                       BrowserWindowInterface* window) {
  contents->SetUserData(kHostKey, std::make_unique<Host>(window));
}

void SidebarUI::SetImplicitHover(bool hovered) {
  if (handler_) {
    handler_->SetImplicitHover(hovered);
  }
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
    mojo::PendingReceiver<mojom::CompactOverlayHandler> receiver) {
  OverlayPipe<mojom::CompactOverlayHandler>::Bind(web_ui()->GetWebContents(),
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

WEB_UI_CONTROLLER_TYPE_IMPL(OverlayUI)

OverlayUI::~OverlayUI() = default;

void OverlayUI::BindInterface(mojo::PendingReceiver<mojom::Glance> receiver) {
  if (web_ui()->GetWebContents()->GetUserData(kHostKey)) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }
}

void OverlayUI::Observe(mojo::PendingRemote<mojom::GlancePage> page) {
  auto* host =
      static_cast<Host*>(web_ui()->GetWebContents()->GetUserData(kHostKey));
  if (host->window) {
    page_.reset();
    page_.Bind(std::move(page));
    changes_ = WindowSpaces::From(host->window.get())
                   .Observe(base::BindRepeating(&OverlayUI::UpdateConfirmation,
                                                base::Unretained(this)));
    UpdateConfirmation();
  }
}

void OverlayUI::UpdateConfirmation() {
  auto* host =
      static_cast<Host*>(web_ui()->GetWebContents()->GetUserData(kHostKey));
  if (host->window) {
    auto* active = host->window->GetTabStripModel()->GetActiveTab();
    page_->ConfirmClose(active && OpenTabData::From(active).confirming());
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
}

}  // namespace open_desktop
