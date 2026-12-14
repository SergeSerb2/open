#ifndef OPEN_URLBAR_H_
#define OPEN_URLBAR_H_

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
  void Open(const std::u16string& value);
  void Edit();
  void Update() override;
  bool Key(int code, int modifiers);
  void Dismiss() override;
  bool newtab() const { return model_->newtab; }
  base::DictValue State() const;
  static bool Implements(std::string_view id);
  static bool Run(BrowserView* owner, std::string_view id);

 private:
  OmniboxView* field() const;
  void OnResultChanged(AutocompleteController*, bool) override;
  void Refresh();
  void SelectResult(const std::string& id) override;
  void PickResult(const std::string& id) override;
  void FocusField(uint32_t start, uint32_t end) override;
  void ClearSearchMode() override;

  mojom::UrlbarModelPtr model_ = mojom::UrlbarModel::New();
  std::unique_ptr<AutocompleteController> autocomplete_;
  std::string selected_;
};

void CloseUrlbar(BrowserView* owner, bool save);
void ShowToast(BrowserView* owner,
               std::string id,
               std::string message,
               std::string keys = {});

}  // namespace open_desktop
#endif
