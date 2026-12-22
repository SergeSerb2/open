#include "open/agents/prompt.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/timer/timer.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_occlusion_observer.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/picture_in_picture/scoped_picture_in_picture_occlusion_observation.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "content/public/browser/browser_thread.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/dialog_model_field.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"

namespace open_desktop::agents {
namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kLevelField);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kRememberField);

class NativePrompt : public Prompt, public PictureInPictureOcclusionObserver {
 public:
  explicit NativePrompt(Callback callback) : callback_(std::move(callback)) {
    open_ = this;
  }
  ~NativePrompt() override {
    Close();
  }

  void Close() override {
    if (open_ == this) {
      open_ = nullptr;
    }
    weak_.InvalidateWeakPtrs();
    limit_.Stop();
    // After an answer the dialog closes by itself.
    if (std::exchange(model_, nullptr) && widget_) {
      widget_->Close();
    }
  }

  void Show(BrowserWindowInterface* window, const Question& question) {
    text_ = base::JoinString(question.text, "\n");
    ui::DialogModel::Builder builder;
    builder.SetInternalName("OpenAgentPrompt")
        .SetTitle(base::UTF8ToUTF16(question.title));
    for (const auto& line : question.text) {
      builder.AddParagraph(ui::DialogModelLabel(base::UTF8ToUTF16(line)));
    }
    if (question.levels) {
      std::vector<ui::SimpleComboboxModel::Item> levels;
      levels.emplace_back(u"Read pages");
      if (MostLevel() > Level::kRead) {
        levels.emplace_back(u"Interact: also click, type and upload");
        levels.emplace_back(u"Full: also your other Spaces and cookies");
      }
      builder.AddCombobox(
          kLevelField, u"It can",
          std::make_unique<ui::SimpleComboboxModel>(std::move(levels)));
    }
    if (!question.remember.empty()) {
      builder.AddCheckbox(
          kRememberField,
          ui::DialogModelLabel(base::UTF8ToUTF16(question.remember)));
    }
    auto model =
        builder
            .AddOkButton(
                base::BindRepeating(
                    [](base::WeakPtr<NativePrompt> prompt) {
                      return !prompt || prompt->Allow();
                    },
                    weak_.GetWeakPtr()),
                ui::DialogModel::Button::Params().SetLabel(u"Allow"))
            .AddCancelButton(
                base::BindOnce(&NativePrompt::Refuse, weak_.GetWeakPtr()),
                ui::DialogModel::Button::Params().SetLabel(u"Don’t Allow"))
            .SetCloseActionCallback(
                base::BindOnce(&NativePrompt::Closed, weak_.GetWeakPtr()))
            .SetDialogDestroyingCallback(
                base::BindOnce(&NativePrompt::Gone, weak_.GetWeakPtr()))
            .OverrideDefaultButton(ui::mojom::DialogButton::kCancel)
            .SetEnableInputProtection(true)
            .SetIsAlertDialog()
            .DisableCloseOnDeactivate()
            .Build();
    model_ = model.get();
    widget_ = chrome::ShowBrowserModal(window, std::move(model))->GetWeakPtr();
    // A video window floats over every other window, and a page draws in it.
    PictureInPictureWindowManager::GetInstance()->ExitPictureInPicture();
    cover_.Observe(widget_.get());
    limit_.Start(FROM_HERE, base::Minutes(2),
                 base::BindOnce(&views::Widget::Close, widget_));
  }

  // Null after the answer.
  static NativePrompt* Open() {
    return open_ && open_->model_ && open_->widget_ ? open_ : nullptr;
  }
  const std::string& text() const { return text_; }
  views::DialogDelegate* dialog() {
    return widget_->widget_delegate()->AsDialogDelegate();
  }
  template <typename View>
  View* Find(ui::ElementIdentifier id) {
    return views::ElementTrackerViews::GetInstance()
        ->GetFirstMatchingViewAs<View>(
            id, views::ElementTrackerViews::GetContextForWidget(widget_.get()));
  }

 private:
  bool Allow() {
    if (covered_) {
      return false;  // The person cannot see the question.
    }
    answer_.allowed = answer_.given = true;
    if (auto* levels = Find<views::Combobox>(kLevelField)) {
      answer_.level = static_cast<Level>(*levels->GetSelectedIndex() + 1);
    }
    auto* remember = Find<views::Checkbox>(kRememberField);
    answer_.remember = remember && remember->GetChecked();
    return true;
  }
  void Refuse() { answer_.given = true; }
  void Closed() {
    // The time limit and the end of the window are no answer.
    answer_.given = widget_ && widget_->closed_reason() !=
                                   views::Widget::ClosedReason::kUnspecified;
  }

  // Runs last, after the button's callback.
  void Gone() {
    model_ = nullptr;
    limit_.Stop();
    std::move(callback_).Run(answer_);
  }

  // PictureInPictureOcclusionObserver:
  void OnOcclusionStateChanged(bool occluded) override {
    covered_ = occluded;
    if (occluded) {
      PictureInPictureWindowManager::ExitPictureInPictureSoon();
    }
  }

  static inline NativePrompt* open_ = nullptr;
  Callback callback_;
  Answer answer_;
  std::string text_;
  bool covered_ = false;
  raw_ptr<ui::DialogModel> model_ = nullptr;
  base::WeakPtr<views::Widget> widget_;
  ScopedPictureInPictureOcclusionObservation cover_{this};
  base::OneShotTimer limit_;
  base::WeakPtrFactory<NativePrompt> weak_{this};
};

}  // namespace

std::unique_ptr<Prompt> Prompt::Show(BrowserWindowInterface* window,
                                     const Question& question,
                                     Callback answer) {
  auto prompt = std::make_unique<NativePrompt>(std::move(answer));
  prompt->Show(window, question);
  return prompt;
}

void Prompt::End(std::unique_ptr<Prompt> prompt) {
  prompt->Close();
  content::GetUIThreadTaskRunner({})->DeleteSoon(FROM_HERE, std::move(prompt));
}

base::Value Prompt::Read() {
  auto* prompt = NativePrompt::Open();
  if (!prompt) {
    return base::Value();
  }
  base::DictValue state;
  state.Set("title", prompt->dialog()->GetWindowTitle());
  state.Set("text", prompt->text());
  state.Set("default", prompt->dialog()->GetDefaultDialogButton() ==
                               static_cast<int>(
                                   ui::mojom::DialogButton::kCancel)
                           ? "cancel"
                           : "other");
  if (auto* levels =
          prompt->Find<views::Combobox>(kLevelField)) {
    state.Set("level", LevelName(static_cast<Level>(
                           *levels->GetSelectedIndex() + 1)));
  }
  if (auto* remember =
          prompt->Find<views::Checkbox>(kRememberField)) {
    state.Set("remember", remember->GetText());
  }
  return base::Value(std::move(state));
}

bool Prompt::Respond(const std::string& button, Level level, bool remember) {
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
  if (auto* levels =
          prompt->Find<views::Combobox>(kLevelField)) {
    levels->SetSelectedIndex(static_cast<size_t>(level) - 1);
  }
  if (remember) {
    auto* box = prompt->Find<views::Checkbox>(kRememberField);
    if (!box) {
      return false;
    }
    box->SetChecked(true);
  }
  prompt->dialog()->AcceptDialog();
  return true;
}

}  // namespace open_desktop::agents
