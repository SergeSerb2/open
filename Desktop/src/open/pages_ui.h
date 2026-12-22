#ifndef OPEN_PAGES_UI_H_
#define OPEN_PAGES_UI_H_

#include <memory>

#include "content/public/browser/webui_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "open/pages.mojom.h"
#include "ui/webui/mojo_web_ui_controller.h"

namespace content {
class BrowserContext;
class WebUI;
}

namespace open_desktop {

// chrome://open-pages: "Open basics", its Peek, and "What's new". These are
// ordinary tabs. They cannot reach the interfaces of the sidebar.
class PagesUI : public ui::MojoWebUIController {
 public:
  explicit PagesUI(content::WebUI* web_ui);
  ~PagesUI() override;
  void BindInterface(mojo::PendingReceiver<mojom::BasicsHandler> receiver);
  void BindInterface(mojo::PendingReceiver<mojom::NewsHandler> receiver);

 private:
  class Handler;
  Handler* Renew();
  void Drop();
  std::unique_ptr<Handler> handler_;
  WEB_UI_CONTROLLER_TYPE_DECL();
};

class PagesUIConfig : public content::DefaultWebUIConfig<PagesUI> {
 public:
  PagesUIConfig();
  // Never in a Private window.
  bool IsWebUIEnabled(content::BrowserContext* context) override;
};

}  // namespace open_desktop

#endif  // OPEN_PAGES_UI_H_
