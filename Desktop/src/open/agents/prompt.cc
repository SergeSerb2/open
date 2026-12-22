#include "open/agents/prompt.h"

#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/values.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/dialog_model_field.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"

namespace open_desktop::agents {
namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kLevelField);

class NativePrompt : public Prompt {
 public:
  NativePrompt(Answer answer, base::OnceClosure gone)
      : answer_(std::move(answer)), gone_(std::move(gone)) {
    open_ = this;
  }
  ~NativePrompt() override {
    if (open_ == this) {
      open_ = nullptr;
    }
    weak_.InvalidateWeakPtrs();
    if (widget_) {
      widget_->Close();
    }
  }

  void Show(BrowserWindowInterface* window,
            const std::string& name,
            const base::FilePath& program,
            const base::FilePath& parent) {
    std::vector<ui::SimpleComboboxModel::Item> levels;
    levels.emplace_back(u"Read pages");
    if (MostLevel() > Level::kRead) {
      levels.emplace_back(u"Interact: also click, type and upload");
      levels.emplace_back(u"Full: also your other Spaces and cookies");
    }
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

  // Null after the answer.
  static NativePrompt* Open() {
    return open_ && open_->model_ && open_->widget_ ? open_ : nullptr;
  }
  views::DialogDelegate* dialog() {
    return widget_->widget_delegate()->AsDialogDelegate();
  }
  views::Combobox* levels() {
    return views::ElementTrackerViews::GetInstance()
        ->GetFirstMatchingViewAs<views::Combobox>(
            kLevelField, views::ElementTrackerViews::GetContextForWidget(
                             widget_.get()));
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

  static inline NativePrompt* open_ = nullptr;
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
  prompt->Show(window, name, program, parent);
  return prompt;
}

base::Value Prompt::Read() {
  auto* prompt = NativePrompt::Open();
  if (!prompt) {
    return base::Value();
  }
  return base::Value(
      base::DictValue()
          .Set("title", prompt->dialog()->GetWindowTitle())
          .Set("level", LevelName(static_cast<Level>(
                            *prompt->levels()->GetSelectedIndex() + 1))));
}

bool Prompt::Respond(const std::string& button, Level level) {
  auto* prompt = NativePrompt::Open();
  if (!prompt) {
    return false;
  }
  if (button == "cancel") {
    prompt->dialog()->CancelDialog();
    return true;
  }
  if (button != "accept" || level == Level::kOff || level > MostLevel()) {
    return false;
  }
  prompt->levels()->SetSelectedIndex(static_cast<size_t>(level) - 1);
  prompt->dialog()->AcceptDialog();
  return true;
}

}  // namespace open_desktop::agents
