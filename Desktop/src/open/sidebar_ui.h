#ifndef OPEN_SIDEBAR_UI_H_
#define OPEN_SIDEBAR_UI_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ui/gfx/geometry/point.h"

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/webui_config.h"
#include "content/public/browser/webui_config_map.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/overlays.mojom.h"
#include "open/sidebar.mojom.h"
#include "open/translate/translate.mojom.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/webui/mojo_web_ui_controller.h"

class BrowserWindowInterface;

namespace open_desktop {

struct MoveTarget;

// Only the embedded WebContents is given a pipe, and only for its own
// surface. A regular tab loading a chrome:// URL cannot bind a handler.
template <typename Interface>
class OverlayPipe : public base::SupportsUserData::Data {
 public:
  explicit OverlayPipe(Interface* handler) : receiver_(handler) {}
  static void Attach(content::WebContents* contents, Interface* handler) {
    contents->SetUserData(&key_, std::make_unique<OverlayPipe>(handler));
  }
  // Drops the pipe while the page finishes an exit animation.
  static void Detach(content::WebContents* contents) {
    contents->RemoveUserData(&key_);
  }
  static void Bind(content::WebContents* contents,
                   mojo::PendingReceiver<Interface> receiver) {
    if (auto* pipe = static_cast<OverlayPipe*>(contents->GetUserData(&key_))) {
      pipe->receiver_.reset();
      pipe->receiver_.Bind(std::move(receiver));
    }
  }

 private:
  inline static int key_;
  mojo::Receiver<Interface> receiver_;
};

// Installed by the browser for the lifetime of its overlay host.
class SidebarOverlayDelegate {
 public:
  DECLARE_USER_DATA(SidebarOverlayDelegate);
  virtual void Toast(std::string id, std::string text, std::string keys) = 0;
  virtual void NewTab() = 0;
  virtual bool IsNewTabOpen() = 0;
  virtual bool IsSetupOpen() = 0;
  virtual void ToggleLibrary(const std::string& section,
                             bool allow_hidden,
                             bool keep_open) = 0;
  virtual bool OpenDownloadWarningBubble(const std::string& guid) = 0;
  virtual void DismissUrlbar() = 0;
  virtual void OpenTabMenu(const std::string& id, int x, int y) = 0;
  virtual bool OpenSpaceColorPicker(
      const std::string& space_id,
      std::optional<gfx::Point> sidebar_point) = 0;
  virtual void SidebarPageAttached() = 0;
  virtual void SetSidebarHold(mojom::SidebarHold hold, bool enabled) = 0;
  virtual void DismissSidebar() = 0;
  // See tab_drag.h.
  virtual void DragOut(std::vector<std::string> ids,
                       mojom::DragPicturePtr picture,
                       base::OnceCallback<void(mojom::DragEnd)> done) = 0;
  virtual mojom::DragOfferPtr CurrentDrag() = 0;
  virtual void OpenDropped(const MoveTarget& target,
                           base::OnceCallback<void(std::string)> done) = 0;
  virtual void BindMenu(
      mojo::PendingReceiver<mojom::ContextMenuHandler> receiver,
      content::WebContents* page) = 0;
  // See basics.h.
  virtual void AttemptMove(std::string_view move,
                           content::WebContents* page) = 0;
  virtual void OpenMeetingUrl(const std::string& tab_id, const GURL& url) = 0;
  virtual void NotifyCalendarEvent(const std::string& tab_id,
                                   const std::string& event_key,
                                   const std::string& title,
                                   const std::string& body,
                                   const std::string& event_id,
                                   const GURL& meeting_url,
                                   base::Time start) = 0;
  virtual bool IsDeveloperMode(content::WebContents* contents) = 0;

 protected:
  virtual ~SidebarOverlayDelegate() = default;
};

class SidebarUI : public ui::MojoWebUIController {
 public:
  explicit SidebarUI(content::WebUI* web_ui);
  ~SidebarUI() override;

  static bool IsLabelUrlCurrent(content::WebContents* contents);
  static SidebarUI* ForContents(content::WebContents* contents);
  static void Attach(content::WebContents* contents,
                     BrowserWindowInterface* window);
  // Lets a page that is not a sidebar open native menus in this window.
  static void AllowMenus(content::WebContents* contents,
                         BrowserWindowInterface* window);
  void RevealFolder(const std::string& id);
  // Opens the dialog that creates a Space.
  void NewSpace();
  void SetImplicitHover(bool hovered);
  void SetPresentation(bool card, bool concealed);
  void SetFrameGeometry(int top, int height);
  void BeginTabEdit(const std::string& id, bool new_folder);
  void EditTab(const std::string& id,
               const std::string& text,
               bool commit,
               mojom::SidebarPage::EditTabCallback callback);
  void GetRowBounds(mojom::SidebarPage::GetRowBoundsCallback callback);
  void BindInterface(mojo::PendingReceiver<mojom::Sidebar> receiver);
  void BindInterface(mojo::PendingReceiver<mojom::UrlbarHandler> receiver);
  void BindInterface(mojo::PendingReceiver<mojom::SiteHandler> receiver);
  void BindInterface(mojo::PendingReceiver<mojom::PanelHandler> receiver);
  void BindInterface(mojo::PendingReceiver<mojom::ToastHandler> receiver);
  void BindInterface(
      mojo::PendingReceiver<mojom::TranslateBarHandler> receiver);
  void BindInterface(
      mojo::PendingReceiver<mojom::SpaceColorHandler> receiver);
  void BindInterface(mojo::PendingReceiver<mojom::PageSurfaceHandler> receiver);
  void BindInterface(
      mojo::PendingReceiver<mojom::ContextMenuHandler> receiver);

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
  void Run(mojom::GlanceAction action) override;

 private:
  mojo::Receiver<mojom::Glance> receiver_{this};
  WEB_UI_CONTROLLER_TYPE_DECL();
};

void RegisterConfigs(content::WebUIConfigMap& map);

}  // namespace open_desktop

#endif  // OPEN_SIDEBAR_UI_H_
