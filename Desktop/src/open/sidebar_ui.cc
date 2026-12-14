#include "open/sidebar_ui.h"

#include <utility>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_service_feature.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/grit/open_desktop_resources.h"
#include "chrome/grit/open_desktop_resources_map.h"
#include "components/browser_apis/tab_strip/observation/tab_strip_api_batched_observer.h"
#include "components/browser_apis/tab_strip/tab_strip_service_view.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/tab_data.h"
#include "ui/webui/webui_util.h"

namespace open_desktop {
namespace {

constexpr char kHostKey[] = "open.sidebar.window";

struct Host : base::SupportsUserData::Data {
  explicit Host(BrowserWindowInterface* browser)
      : window(browser->GetWeakPtr()) {}
  base::WeakPtr<BrowserWindowInterface> window;
};

void Serve(content::WebUI* ui, const char* host, int html) {
  auto* source = content::WebUIDataSource::CreateAndAdd(
      ui->GetWebContents()->GetBrowserContext(), host);
  webui::SetupWebUIDataSource(source, kOpenDesktopResources, html);
}

}  // namespace

class SidebarUI::Handler
    : public mojom::Sidebar,
      public tabs_api::observation::TabStripApiBatchedObserver {
 public:
  Handler(BrowserWindowInterface* window,
          mojo::PendingReceiver<mojom::Sidebar> receiver)
      : window_(window->GetWeakPtr()), receiver_(this, std::move(receiver)) {}

 private:
  void Observe(mojo::PendingRemote<mojom::SidebarPage> page) override {
    if (page_.is_bound()) {
      receiver_.ReportBadMessage("Sidebar already observing");
      return;
    }
    page_.Bind(std::move(page));
    view_ = TabStripServiceFeature::GetTabStripServiceView(window_.get());
    observation_.Observe(
        TabStripServiceFeature::From(window_.get())->GetTabStripService());
    SendRows();
  }

  void OnTabEvents(const std::vector<tabs_api::mojom::TabsEventPtr>&) override {
    SendRows();
  }

  void OnTabStripServiceDestroyed() override {
    observation_.Reset();
    view_ = nullptr;
    receiver_.reset();
  }

  void SendRows() {
    std::vector<mojom::RowPtr> rows;
    // A removal batch may still refer to a tab whose TabFeatures are gone.
    // Project the owning strip at commit, never a stale service snapshot.
    for (tabs::TabInterface* tab : *window_->GetTabStripModel()) {
      const auto title = tab->GetTitle();
      rows.push_back(mojom::Row::New(
          OpenTabData::Id(tab),
          title.empty() ? tab->GetURL().spec() : base::UTF16ToUTF8(title),
          tab->IsActivated()));
    }
    page_->ShowTabs(std::move(rows));
  }

  // A tab may have closed or moved to another window since ShowTabs.
  const tabs_api::Tab* Find(const std::string& id) {
    if (!view_ || !window_) {
      return nullptr;
    }
    auto* tab = OpenTabData::Find(id);
    return tab && window_->GetTabStripModel()->ContainsTab(tab->GetHandle())
               ? view_->GetTab(tab->GetHandle())
               : nullptr;
  }

  void Activate(const std::string& id) override {
    if (auto* tab = Find(id)) {
      window_->GetTabStripModel()->ActivateTab(tab->ToTabHandle());
    }
  }

  void Close(const std::string& id) override {
    if (auto* tab = Find(id)) {
      CHECK(observation_.GetSource()->CloseNodes({tab->id}).has_value());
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
    auto* contents = tab->ToTabHandle().Get()->GetContents();
    content::NavigationController::LoadURLParams params(link);
    params.transition_type = ui::PAGE_TRANSITION_LINK;
    contents->GetController().LoadURLWithParams(params);
    std::move(callback).Run(true);
  }

  const base::WeakPtr<BrowserWindowInterface> window_;
  raw_ptr<tabs_api::TabStripServiceView> view_ = nullptr;
  base::ScopedObservation<tabs_api::TabStripService,
                          tabs_api::observation::TabStripApiBatchedObserver>
      observation_{this};
  mojo::Remote<mojom::SidebarPage> page_;
  mojo::Receiver<mojom::Sidebar> receiver_;
};

WEB_UI_CONTROLLER_TYPE_IMPL(SidebarUI)

SidebarUI::SidebarUI(content::WebUI* web_ui) : ui::MojoWebUIController(web_ui) {
  Serve(web_ui, "open-sidebar", IDR_OPEN_DESKTOP_SIDEBAR_HTML);
}

SidebarUI::~SidebarUI() = default;

void SidebarUI::Attach(content::WebContents* contents,
                       BrowserWindowInterface* window) {
  contents->SetUserData(kHostKey, std::make_unique<Host>(window));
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

OverlayUI::OverlayUI(content::WebUI* web_ui) : WebUIController(web_ui) {
  Serve(web_ui, "open-overlay", IDR_OPEN_DESKTOP_OVERLAY_HTML);
}

void RegisterConfigs(content::WebUIConfigMap& map) {
  map.AddWebUIConfig(std::make_unique<content::DefaultWebUIConfig<SidebarUI>>(
      content::kChromeUIScheme, "open-sidebar"));
  map.AddWebUIConfig(std::make_unique<content::DefaultWebUIConfig<OverlayUI>>(
      content::kChromeUIScheme, "open-overlay"));
}

}  // namespace open_desktop
