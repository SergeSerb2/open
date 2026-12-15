#ifndef OPEN_URLBAR_H_
#define OPEN_URLBAR_H_

#include "base/callback_list.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "open/floating_view.h"
#include "ui/views/view_tracker.h"

class OmniboxView;

namespace open_desktop {

using UrlbarBase = FloatingPage<mojom::UrlbarHandler, mojom::UrlbarPage>;
class Urlbar : public UrlbarBase,
               public AutocompleteController::Observer,
               public TabStripModelObserver {
  METADATA_HEADER(Urlbar, FloatingView)
 public:
  Urlbar(BrowserView* owner, bool newtab, uint32_t session);
  ~Urlbar() override;
  static bool CanOpen(BrowserWindowInterface* window, bool newtab);
  static bool CanStage(BrowserWindowInterface* window);
  bool staged() const { return split_ != nullptr; }
  void Open(const std::u16string& value, std::string_view split_layout);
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
  void OnTabStripModelChanged(TabStripModel*,
                              const TabStripModelChange&,
                              const TabStripSelectionChange&) override;
  void OnTabStripModelDestroyed(TabStripModel*) override;
  void SpacesChanged();
  void Refresh();
  void SelectResult(const std::string& id) override;
  void PickResult(const std::string& id) override;
  void Accept(const std::string& id, int modifiers);
  void FocusField(uint32_t start, uint32_t end) override;
  void ClearSearchMode() override;
  void SearchSpaces() override;
  void ClickNotification(uint32_t revision, uint32_t index) override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;

  struct PendingSplit;
  std::unique_ptr<PendingSplit> split_;
  views::ViewTracker slot_;
  base::ScopedObservation<TabStripModel, TabStripModelObserver> strip_{this};
  base::OneShotTimer strip_changed_;
  const uint32_t session_;
  mojom::UrlbarModelPtr model_ = mojom::UrlbarModel::New();
  std::unique_ptr<AutocompleteController> autocomplete_;
  std::string selected_;
  bool select_default_ = false;
  uint32_t revision_ = 0;
  std::vector<Button> buttons_;
  base::CallbackListSubscription spaces_changed_;
};

void CloseUrlbar(BrowserView* owner, bool save, bool blur = false);
void ShowToast(BrowserView* owner,
               std::string id,
               std::string message,
               std::string keys = {});

}  // namespace open_desktop
#endif
