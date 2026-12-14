#ifndef OPEN_SIDEBAR_UI_H_
#define OPEN_SIDEBAR_UI_H_

#include <memory>

#include "base/callback_list.h"
#include "content/public/browser/webui_config.h"
#include "content/public/browser/webui_config_map.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/sidebar.mojom.h"
#include "ui/webui/mojo_web_ui_controller.h"

class BrowserWindowInterface;

namespace open_desktop {

class SidebarUI : public ui::MojoWebUIController {
 public:
  explicit SidebarUI(content::WebUI* web_ui);
  ~SidebarUI() override;

  static SidebarUI* ForContents(content::WebContents* contents);
  static void Attach(content::WebContents* contents,
                     BrowserWindowInterface* window);
  void SetImplicitHover(bool hovered);
  void GetRowBounds(mojom::SidebarPage::GetRowBoundsCallback callback);
  void BindInterface(mojo::PendingReceiver<mojom::Sidebar> receiver);

 private:
  class Handler;
  std::unique_ptr<Handler> handler_;
  WEB_UI_CONTROLLER_TYPE_DECL();
};

class OverlayUI : public ui::MojoWebUIController, public mojom::Glance {
 public:
  explicit OverlayUI(content::WebUI* web_ui);
  ~OverlayUI() override;
  void BindInterface(mojo::PendingReceiver<mojom::Glance> receiver);
  void Observe(mojo::PendingRemote<mojom::GlancePage> page) override;
  void Run(mojom::GlanceAction action) override;

 private:
  void UpdateConfirmation();
  base::CallbackListSubscription changes_;
  mojo::Remote<mojom::GlancePage> page_;
  mojo::Receiver<mojom::Glance> receiver_{this};
  WEB_UI_CONTROLLER_TYPE_DECL();
};

void RegisterConfigs(content::WebUIConfigMap& map);

}  // namespace open_desktop

#endif  // OPEN_SIDEBAR_UI_H_
