#include "open/automation/extensions.h"

#include <memory>
#include <utility>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "base/timer/timer.h"
#include "base/uuid.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/extensions/webstore_install_with_prompt.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/extensions/extension_action_view_model.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/views/extensions/extension_install_dialog_view.h"
#include "components/devtools/simple_devtools_protocol_client/simple_devtools_protocol_client.h"
#include "components/sessions/content/session_tab_helper.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_action.h"
#include "extensions/browser/extension_action_manager.h"
#include "extensions/browser/extension_host.h"
#include "extensions/browser/extension_host_registry.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/unpacked_installer.h"
#include "extensions/common/api/extension_action/action_info.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest.h"
#include "extensions/common/mojom/view_type.mojom.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "ui/base/base_window.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace open_desktop::automation {
namespace {

using Dict = base::DictValue;
using Value = base::Value;
using Window = BrowserWindowInterface;

Dict ListExtensions(Profile* profile) {
  auto* registry = extensions::ExtensionRegistry::Get(profile);
  base::ListValue list;
  for (const auto& extension : registry->GenerateInstalledExtensionsSet()) {
    const bool unpacked =
        extensions::Manifest::IsUnpackedLocation(extension->location());
    if (!extension->is_extension() ||
        (!unpacked && !extension->from_webstore())) {
      continue;
    }
    auto* action =
        extensions::ActionInfo::GetExtensionActionInfo(extension.get());
    list.Append(Dict()
                    .Set("id", extension->id())
                    .Set("name", extension->name())
                    .Set("version", extension->version().GetString())
                    .Set("enabled", registry->enabled_extensions().Contains(
                                        extension->id()))
                    .Set("source", unpacked ? "unpacked" : "store")
                    .Set("has_action", action && !action->synthesized));
  }
  return Success(Value(std::move(list)));
}

void LoadUnpacked(Profile* profile, const std::string& path, Reply reply) {
  // The automation profile starts fresh. Use the same developer-mode
  // transition as the Load unpacked control in chrome://extensions.
  extensions::util::SetDeveloperModeForProfile(profile, true);
  auto installer = extensions::UnpackedInstaller::Create(profile);
  installer->set_be_noisy_on_failure(false);
  installer->set_completion_callback(base::BindOnce(
      [](Reply done, const extensions::Extension* extension,
         const base::FilePath&, const std::u16string& error) {
        if (!extension) {
          return std::move(done).Run(Error("rejected", base::UTF16ToUTF8(error),
                                           Dict().Set("reason", "unpacked")));
        }
        std::move(done).Run(Success(Value(Dict().Set("id", extension->id()))));
      },
      std::move(reply)));
  installer->Load(base::FilePath::FromUTF8Unsafe(path));
}

std::string PopupId(content::WebContents* contents) {
  return contents->GetUniqueToken().ToString();
}

// Evaluate in the loaded popup's main world so the extension bindings and
// currentWindow belong to that popup. Await the async body before replying.
class PopupEvaluation final
    : public simple_devtools_protocol_client::SimpleDevToolsProtocolClient {
 public:
  explicit PopupEvaluation(Reply reply) : reply_(std::move(reply)) {}

  void Run(content::WebContents* contents, const std::string& script) {
    AttachToWebContents(contents);
    timeout_.Start(FROM_HERE, base::Seconds(30), this,
                   &PopupEvaluation::Timeout);
    SendCommand(
        "Runtime.evaluate",
        Dict()
            .Set("expression", "(async () => {\n" + script + "\n})()")
            .Set("awaitPromise", true)
            .Set("returnByValue", true),
        base::BindOnce(&PopupEvaluation::Result, base::Unretained(this)));
  }

 private:
  void AgentHostClosed(content::DevToolsAgentHost* host) override {
    SimpleDevToolsProtocolClient::AgentHostClosed(host);
    Finish(Error("no_such_element", "Popup closed"));
  }

  void Timeout() {
    Finish(Error("timeout", "Popup script", Dict().Set("what", "page.eval")));
  }

  void Result(Dict response) {
    if (response.contains("error") ||
        response.FindByDottedPath("result.exceptionDetails")) {
      return Finish(Error("rejected", "Popup script failed",
                          Dict().Set("reason", "javascript")));
    }
    if (response.FindByDottedPath("result.result.unserializableValue")) {
      return Finish(Error("rejected", "Popup result is not JSON",
                          Dict().Set("reason", "unserializable")));
    }
    auto* value = response.FindByDottedPath("result.result.value");
    Finish(Success(value ? std::move(*value) : Value()));
  }

  void Finish(Dict response) {
    DetachClient();
    std::move(reply_).Run(std::move(response));
    delete this;
  }

  Reply reply_;
  base::OneShotTimer timeout_;
};

void OpenPopup(Window* window, const std::string& id, Reply reply) {
  auto* profile = window->GetProfile();
  auto* extension =
      extensions::ExtensionRegistry::Get(profile)->enabled_extensions().GetByID(id);
  if (!extension) {
    return std::move(reply).Run(Error("no_such_extension", id));
  }
  auto* container = ExtensionsContainer::From(*window);
  if (!container) {
    return std::move(reply).Run(
        Error("rejected", id, Dict().Set("reason", "no-extensions-container")));
  }
  auto* action =
      static_cast<ExtensionActionViewModel*>(container->GetActionForId(id));
  auto* button =
      extensions::ExtensionActionManager::Get(profile)->GetExtensionAction(*extension);
  auto* contents = action ? action->GetCurrentWebContents() : nullptr;
  if (!contents || !button || action->GetExtension() != extension ||
      !action->IsEnabled(contents) ||
      !button->HasPopup(sessions::SessionTabHelper::IdForTab(contents).id())) {
    return std::move(reply).Run(
        Error("rejected", id, Dict().Set("reason", "no-popup")));
  }
  auto shown = base::BindOnce(
      [](Reply done, extensions::ExtensionHost* host) {
        if (!host) {
          return std::move(done).Run(Error("rejected", "Popup did not open",
                                           Dict().Set("reason", "popup")));
        }
        std::move(done).Run(Success(
            Value(Dict().Set("popup", PopupId(host->host_contents())))));
      },
      std::move(reply));
  action->ExecuteUserActionWithPopupCallback(
      ToolbarActionViewModel::InvocationSource::kToolbarButton,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(shown), nullptr));
}

// The installer owns this transaction through its completion callback. The
// first request waits for the native prompt. The second waits for CRX install.
class StoreInstall {
 public:
  StoreInstall(std::string id, Window* window, Reply reply)
      : id_(std::move(id)),
        window_(window->GetWeakPtr()),
        reply_(std::move(reply)),
        ready_(ExtensionInstallDialogView::InstallReadyCallbacks().Add(
            base::BindRepeating(&StoreInstall::Ready,
                                base::Unretained(this)))) {
    current_ = this;
  }
  ~StoreInstall() {
    current_ = nullptr;
    if (reply_) {
      std::move(reply_).Run(Error("rejected", "Store installation interrupted",
                                  Dict().Set("reason", "interrupted")));
    }
  }

  static StoreInstall* current() { return current_; }

  static void Start(const std::string& id, Reply reply) {
    if (current_) {
      return std::move(reply).Run(Error("busy", "Install in progress"));
    }
    auto* profile = ProfileManager::GetLastUsedProfile();
    auto* window = ProfileBrowserCollection::GetForProfile(profile)
                       ->FindTabbedBrowser();
    if (!window) {
      return std::move(reply).Run(Error("no_such_window", "Install parent"));
    }
    auto install = std::make_unique<StoreInstall>(id, window, std::move(reply));
    auto installer =
        base::MakeRefCounted<extensions::WebstoreInstallWithPrompt>(
            id, profile, window->GetWindow()->GetNativeWindow(),
            base::BindOnce(&StoreInstall::Complete, std::move(install)));
    installer->BeginInstall();
  }

  void Ready(const std::string& id,
             gfx::NativeWindow parent,
             views::Widget* widget) {
    if (id != id_ || !window_ ||
        parent != window_->GetWindow()->GetNativeWindow()) {
      return;
    }
    ready_ = {};
    widget_ = widget->GetWeakPtr();
    dialog_ = base::Uuid::GenerateRandomV4().AsLowercaseString();
    InstallPrompts().Notify(dialog_, window_->GetSessionID().id());
    std::move(reply_).Run(Success(Value(Dict().Set("dialog", dialog_))));
  }

  views::DialogDelegate* Dialog() const {
    if (!window_ || !widget_ || widget_->IsClosed() || !widget_->IsVisible() ||
        !widget_->widget_delegate()) {
      return nullptr;
    }
    return widget_->widget_delegate()->AsDialogDelegate();
  }

  views::Widget* AppendDialog(Window* window, base::ListValue& list) const {
    auto* dialog = Dialog();
    if (!dialog || (window && window_.get() != window)) {
      return nullptr;
    }
    list.Append(Dict()
        .Set("id", dialog_)
        .Set("kind", "extension-install")
        .Set("title", dialog->GetAccessibleWindowTitle()));
    return widget_.get();
  }

  static void Respond(const Dict& args, Reply reply) {
    const auto& id = *args.FindString("dialog");
    const auto& button = *args.FindString("button");
    if (button != "accept" && button != "cancel") {
      return std::move(reply).Run(Error("invalid_args", "Unknown button"));
    }
    auto* dialog = current_ ? current_->Dialog() : nullptr;
    if (!dialog || current_->dialog_ != id || current_->reply_) {
      return std::move(reply).Run(Error("no_such_dialog", id));
    }
    const bool cancel = button == "cancel";
    if (!dialog->IsDialogButtonEnabled(cancel ? ui::mojom::DialogButton::kCancel
                                               : ui::mojom::DialogButton::kOk)) {
      return std::move(reply).Run(Error("rejected", "Button disabled",
                                        Dict().Set("reason", "disabled")));
    }
    // Cancel can complete the installer and destroy the transaction inline.
    auto install = current_->weak_.GetWeakPtr();
    current_->reply_ = std::move(reply);
    current_->cancel_ = cancel;
    if (cancel) {
      dialog->CancelDialog();
    } else {
      dialog->AcceptDialog();
    }
    if (install && install->Dialog()) {
      std::move(install->reply_).Run(Error("rejected", "Dialog stayed open",
                                           Dict().Set("reason", "dialog")));
    }
  }

  void Complete(bool success,
                const std::string& error,
                extensions::webstore_install::Result result) {
    if (!reply_) {
      return;
    }
    if (success && dialog_.empty()) {
      return std::move(reply_).Run(Error("rejected", "No install prompt",
                                        Dict().Set("reason", "no-prompt")));
    }
    if (success ||
        (cancel_ && result == extensions::webstore_install::USER_CANCELLED)) {
      return std::move(reply_).Run(Success());
    }
    std::move(reply_).Run(
        Error("rejected", error, Dict().Set("reason", "webstore")));
  }

 private:
  static inline StoreInstall* current_ = nullptr;
  const std::string id_;
  base::WeakPtr<Window> window_;
  Reply reply_;
  base::CallbackListSubscription ready_;
  base::WeakPtr<views::Widget> widget_;
  std::string dialog_;
  bool cancel_ = false;
  base::WeakPtrFactory<StoreInstall> weak_{this};
};

}  // namespace

views::Widget* AppendInstallDialog(Window* window, base::ListValue& list) {
  auto* install = StoreInstall::current();
  return install ? install->AppendDialog(window, list) : nullptr;
}

void ExtensionCommand(std::string_view command,
                      Window* window,
                      const Dict& args,
                      Reply reply) {
  if (command == "dialog.respond") {
    return StoreInstall::Respond(args, std::move(reply));
  }
  if (command == "extensions.open_popup") {
    return OpenPopup(window, *args.FindString("id"), std::move(reply));
  }
  if (command == "extensions.install_from_store") {
    return StoreInstall::Start(*args.FindString("id"), std::move(reply));
  }
  auto* profile = ProfileManager::GetLastUsedProfile();
  if (command == "extensions.load_unpacked") {
    return LoadUnpacked(profile, *args.FindString("path"), std::move(reply));
  }
  std::move(reply).Run(ListExtensions(profile));
}

base::RepeatingCallbackList<void(const std::string&, int)>& InstallPrompts() {
  static base::NoDestructor<
      base::RepeatingCallbackList<void(const std::string&, int)>>
      prompts;
  return *prompts;
}

void EvaluatePopup(const std::string& popup,
                   const std::string& script,
                   Reply reply) {
  // A popup belongs to the window that opened it, even after a profile switch.
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    auto* registry = extensions::ExtensionHostRegistry::Get(window->GetProfile());
    for (const auto& host : registry->extension_hosts()) {
      if (host->extension_host_type() ==
              extensions::mojom::ViewType::kExtensionPopup &&
          PopupId(host->host_contents()) == popup) {
        return (new PopupEvaluation(std::move(reply)))
            ->Run(host->host_contents(), script);
      }
    }
  }
  std::move(reply).Run(Error("no_such_element", "Popup closed"));
}

}  // namespace open_desktop::automation
