#ifndef OPEN_URLBAR_H_
#define OPEN_URLBAR_H_

#include "base/callback_list.h"
#include "base/memory/weak_ptr.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "open/floating_view.h"

class OmniboxView;

namespace open_desktop {

using UrlbarBase = FloatingPage<mojom::UrlbarHandler, mojom::UrlbarPage>;
class Urlbar : public UrlbarBase, public AutocompleteController::Observer {
  METADATA_HEADER(Urlbar, FloatingView)
 public:
  Urlbar(BrowserView* owner, bool newtab);
  ~Urlbar() override;
  static bool CanOpen(BrowserWindowInterface* window, bool newtab);
  void Open(const std::u16string& value);
  void Edit();
  void Update() override;
  bool Key(int code, int modifiers);
  void Dismiss() override;
  bool newtab() const { return model_->newtab; }
  bool in_search_mode() const {
    return model_->mode != mojom::SearchMode::kNone;
  }
  struct Button {
    std::string label;
    base::OnceClosure callback;
  };
  void ShowNotification(std::string title,
                        std::string description,
                        std::vector<Button> buttons);
  base::DictValue State() const;
  static bool Implements(std::string_view id);
  static bool Run(BrowserView* owner, std::string_view id);

 private:
  OmniboxView* field() const;
  void OnResultChanged(AutocompleteController*, bool) override;
  void SpacesChanged();
  void Refresh();
  void SelectResult(const std::string& id) override;
  void PickResult(const std::string& id) override;
  void Accept(const std::string& id, int modifiers);
  void FocusField(uint32_t start, uint32_t end) override;
  void ShowEditMenu(int32_t x, int32_t y) override;
  void RunEditMenu(const gfx::Point& screen);
  void ClearSearchMode() override;
  void SearchSpaces() override;
  void ClickNotification(uint32_t revision, uint32_t index) override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;

  mojom::UrlbarModelPtr model_ = mojom::UrlbarModel::New();
  std::unique_ptr<AutocompleteController> autocomplete_;
  std::string selected_;
  bool select_default_ = false;
  // The selection is the automatic one, not the user's choice.
  bool default_selected_ = false;
  uint32_t revision_ = 0;
  std::vector<Button> buttons_;
  base::CallbackListSubscription spaces_changed_;
  base::WeakPtrFactory<Urlbar> weak_{this};
};

enum class UrlbarClose { kDiscard, kDismiss, kBlur, kReplace };
void CloseUrlbar(BrowserView* owner, UrlbarClose reason);
void ShowToast(BrowserView* owner,
               std::string id,
               std::string message,
               std::string keys = {});

}  // namespace open_desktop
#endif
