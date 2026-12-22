#ifndef OPEN_TRANSLATE_ENGINE_UI_H_
#define OPEN_TRANSLATE_ENGINE_UI_H_

#include "content/public/browser/webui_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "open/translate/translate.mojom.h"
#include "ui/webui/untrusted_web_ui_controller.h"

namespace content {
class BrowserContext;
class WebContents;
class WebUI;
}  // namespace content

namespace open_desktop::translate {

inline constexpr char kTranslateEngineHost[] = "open-translate-engine";
inline constexpr char kTranslateEngineUrl[] =
    "chrome-untrusted://open-translate-engine/";

// Sandboxed chrome-untrusted://open-translate-engine/ WebUI controller.
// Enforces a zero-network CSP and only binds TranslateEngineHost for the
// hidden background WebContents explicitly attached by TranslateEngineHost.
class TranslateEngineUI : public ui::UntrustedWebUIController {
 public:
  using EnabledCheck = bool (*)();

  explicit TranslateEngineUI(content::WebUI* web_ui);
  ~TranslateEngineUI() override;

  TranslateEngineUI(const TranslateEngineUI&) = delete;
  TranslateEngineUI& operator=(const TranslateEngineUI&) = delete;

  static void SetEnabledCheck(EnabledCheck check);
  static bool IsEnabled();

  static void AttachHost(content::WebContents* contents,
                         mojom::TranslateEngineHost* host);
  static void DetachHost(content::WebContents* contents);

  void BindInterface(
      mojo::PendingReceiver<mojom::TranslateEngineHost> receiver);

 private:
  WEB_UI_CONTROLLER_TYPE_DECL();
};

class TranslateEngineUIConfig
    : public content::DefaultWebUIConfig<TranslateEngineUI> {
 public:
  TranslateEngineUIConfig();
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
};

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_ENGINE_UI_H_
