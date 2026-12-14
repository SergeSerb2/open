#ifndef OPEN_SIDEBAR_UI_H_
#define OPEN_SIDEBAR_UI_H_

#include <memory>

#include "content/public/browser/webui_config.h"
#include "content/public/browser/webui_config_map.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "open/sidebar.mojom.h"
#include "ui/webui/mojo_web_ui_controller.h"

class BrowserWindowInterface;

namespace open_desktop {

class SidebarUI : public ui::MojoWebUIController {
 public:
  explicit SidebarUI(content::WebUI* web_ui);
  ~SidebarUI() override;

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

class OverlayUI : public content::WebUIController {
 public:
  explicit OverlayUI(content::WebUI* web_ui);
};

void RegisterConfigs(content::WebUIConfigMap& map);

}  // namespace open_desktop

#endif  // OPEN_SIDEBAR_UI_H_
