#include "open/translate/engine_ui.h"

#include <memory>
#include <utility>

#include "base/supports_user_data.h"
#include "chrome/grit/open_translate_engine_resources.h"
#include "chrome/grit/open_translate_engine_resources_map.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "ui/webui/webui_util.h"

namespace open_desktop::translate {
namespace {

TranslateEngineUI::EnabledCheck g_enabled_check = nullptr;

class EnginePipe : public base::SupportsUserData::Data {
 public:
  explicit EnginePipe(mojom::TranslateEngineHost* host) : receiver_(host) {}

  static void Attach(content::WebContents* contents,
                     mojom::TranslateEngineHost* host) {
    if (!contents) {
      return;
    }
    contents->SetUserData(&key_, std::make_unique<EnginePipe>(host));
  }

  static void Detach(content::WebContents* contents) {
    if (!contents) {
      return;
    }
    contents->RemoveUserData(&key_);
  }

  static void Bind(content::WebContents* contents,
                   mojo::PendingReceiver<mojom::TranslateEngineHost> receiver) {
    if (!contents) {
      return;
    }
    if (auto* pipe =
            static_cast<EnginePipe*>(contents->GetUserData(&key_))) {
      pipe->receiver_.reset();
      pipe->receiver_.Bind(std::move(receiver));
    }
  }

 private:
  inline static int key_ = 0;
  mojo::Receiver<mojom::TranslateEngineHost> receiver_;
};

}  // namespace

WEB_UI_CONTROLLER_TYPE_IMPL(TranslateEngineUI)

TranslateEngineUI::TranslateEngineUI(content::WebUI* web_ui)
    : ui::UntrustedWebUIController(web_ui) {
  auto* source = content::WebUIDataSource::CreateAndAdd(
      web_ui->GetWebContents()->GetBrowserContext(), kTranslateEngineUrl);
  webui::SetupWebUIDataSource(source, kOpenTranslateEngineResources,
                              IDR_OPEN_TRANSLATE_ENGINE_INDEX_HTML);

  // Strict zero-network sandbox CSP. WASM and models are streamed over Mojo
  // BigBuffer so even same-origin fetch() stays blocked by connect-src 'none'.
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::DefaultSrc, "default-src 'none';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ScriptSrc,
      "script-src chrome-untrusted://resources 'self' 'wasm-unsafe-eval';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::WorkerSrc, "worker-src 'self';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ConnectSrc, "connect-src 'none';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::StyleSrc, "style-src 'none';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ImgSrc, "img-src 'none';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::FontSrc, "font-src 'none';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::FrameSrc, "frame-src 'none';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ObjectSrc, "object-src 'none';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::TrustedTypes,
      "trusted-types open-translate-worker;");
}

TranslateEngineUI::~TranslateEngineUI() = default;

// static
void TranslateEngineUI::SetEnabledCheck(EnabledCheck check) {
  g_enabled_check = check;
}

// static
bool TranslateEngineUI::IsEnabled() {
  return g_enabled_check && g_enabled_check();
}

// static
void TranslateEngineUI::AttachHost(content::WebContents* contents,
                                   mojom::TranslateEngineHost* host) {
  EnginePipe::Attach(contents, host);
}

// static
void TranslateEngineUI::DetachHost(content::WebContents* contents) {
  EnginePipe::Detach(contents);
}

void TranslateEngineUI::BindInterface(
    mojo::PendingReceiver<mojom::TranslateEngineHost> receiver) {
  if (!IsEnabled()) {
    return;
  }
  EnginePipe::Bind(web_ui()->GetWebContents(), std::move(receiver));
}

TranslateEngineUIConfig::TranslateEngineUIConfig()
    : DefaultWebUIConfig(content::kChromeUIUntrustedScheme,
                         kTranslateEngineHost) {}

bool TranslateEngineUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  return browser_context != nullptr && TranslateEngineUI::IsEnabled();
}

}  // namespace open_desktop::translate
