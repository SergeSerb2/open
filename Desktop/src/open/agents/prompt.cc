#include "open/agents/prompt.h"

#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/dialog_model_field.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/views/widget/widget.h"

namespace open_desktop::agents {
namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kLevelField);

class NativePrompt : public Prompt {
 public:
  NativePrompt(Answer answer, base::OnceClosure gone)
      : answer_(std::move(answer)), gone_(std::move(gone)) {}
  ~NativePrompt() override {
    weak_.InvalidateWeakPtrs();
    if (widget_) {
      widget_->Close();
    }
  }

  void Open(BrowserWindowInterface* window,
            const std::string& name,
            const base::FilePath& program,
            const base::FilePath& parent) {
    std::vector<ui::SimpleComboboxModel::Item> levels;
    levels.emplace_back(u"Read pages");
    levels.emplace_back(u"Interact: also click, type and upload");
    levels.emplace_back(u"Full: also your other Spaces and cookies");
    auto model =
        ui::DialogModel::Builder()
            .SetInternalName("OpenAgentPrompt")
            .SetTitle(base::UTF8ToUTF16(
                base::StrCat({"Let “", name, "” use Open?"})))
            .AddParagraph(ui::DialogModelLabel(
                u"It gets its own Space and works there with your sign-ins. "
                u"You can watch it, take over or stop it at any time."))
            .AddParagraph(ui::DialogModelLabel(base::StrCat(
                {u"Program: ", program.LossyDisplayName(), u"\nStarted by: ",
                 parent.LossyDisplayName()})))
            .AddCombobox(
                kLevelField, u"It can",
                std::make_unique<ui::SimpleComboboxModel>(std::move(levels)))
            .AddParagraph(ui::DialogModelLabel(
                u"Any program can use any name. Allow this only if you just "
                u"started this agent. Open does not ask yet before an agent "
                u"sends, buys or deletes something with a button."))
            .AddOkButton(base::BindOnce(&NativePrompt::Allow,
                                        weak_.GetWeakPtr()),
                         ui::DialogModel::Button::Params().SetLabel(u"Allow"))
            .AddCancelButton(
                base::BindOnce(&NativePrompt::Refuse, weak_.GetWeakPtr()),
                ui::DialogModel::Button::Params().SetLabel(u"Don’t Allow"))
            .SetCloseActionCallback(
                base::BindOnce(&NativePrompt::Refuse, weak_.GetWeakPtr()))
            .SetDialogDestroyingCallback(
                base::BindOnce(&NativePrompt::Gone, weak_.GetWeakPtr()))
            .OverrideDefaultButton(ui::mojom::DialogButton::kNone)
            .SetEnableInputProtection(true)
            .SetIsAlertDialog()
            .DisableCloseOnDeactivate()
            .Build();
    model_ = model.get();
    widget_ =
        chrome::ShowBrowserModal(window, std::move(model))->GetWeakPtr();
  }

 private:
  void Allow() {
    const size_t index =
        model_->GetComboboxByUniqueId(kLevelField)->selected_index();
    level_ = static_cast<Level>(index + 1);
    answered_ = true;
  }
  void Refuse() { answered_ = true; }

  // Runs last, after the button's callback.
  void Gone() {
    model_ = nullptr;
    if (answered_) {
      std::move(answer_).Run(level_);
    } else {
      std::move(gone_).Run();
    }
  }

  Answer answer_;
  base::OnceClosure gone_;
  std::optional<Level> level_;
  bool answered_ = false;
  raw_ptr<ui::DialogModel> model_ = nullptr;
  base::WeakPtr<views::Widget> widget_;
  base::WeakPtrFactory<NativePrompt> weak_{this};
};

}  // namespace

std::unique_ptr<Prompt> Prompt::Show(BrowserWindowInterface* window,
                                     const std::string& name,
                                     const base::FilePath& program,
                                     const base::FilePath& parent,
                                     Answer answer,
                                     base::OnceClosure gone) {
  auto prompt =
      std::make_unique<NativePrompt>(std::move(answer), std::move(gone));
  prompt->Open(window, name, program, parent);
  return prompt;
}

}  // namespace open_desktop::agents
