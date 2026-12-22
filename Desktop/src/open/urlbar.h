#ifndef OPEN_URLBAR_H_
#define OPEN_URLBAR_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "open/floating_view.h"

class OmniboxView;

namespace open_desktop {

// One result. The page draws `shown`. Enter and Delete use `match` of the same
// row, so they cannot act on another result that has the same ID.
struct UrlbarRow {
  mojom::UrlbarResultPtr shown;
  // Null when the row does not come from autocomplete.
  std::unique_ptr<AutocompleteMatch> match;

  mojom::UrlbarResult& operator*() const { return *shown; }
  mojom::UrlbarResult* operator->() const { return shown.get(); }
};

using UrlbarBase = FloatingPage<mojom::UrlbarHandler, mojom::UrlbarPage>;
class Urlbar : public UrlbarBase, public AutocompleteController::Observer {
  METADATA_HEADER(Urlbar, FloatingView)
 public:
  // A site or an extension that has its own search.
  struct Site {
    std::u16string name;
    // Pages of this host belong to the site. Empty for an extension.
    std::string host;
    // A URL with %s. Empty when `keyword` names a search engine.
    std::string search;
    std::u16string keyword;
    bool extension = false;
  };

  Urlbar(BrowserView* owner, bool newtab);
  ~Urlbar() override;
  static bool CanOpen(BrowserWindowInterface* window, bool newtab);
  void Open(const std::u16string& value);
  void Edit();
  void Update() override;
  bool Key(int code, int modifiers);
  void Dismiss() override;
  // Ends the bar: its results, pending callbacks, edit menu, buttons and page
  // input stop here, and nothing can show it again. The view stays until its
  // exit has played, and a new bar can open before that. Each way to close the
  // bar comes through here. Use only copies of its data afterwards.
  void Retire();
  bool newtab() const { return model_->newtab; }
  bool in_search_mode() const {
    return model_->mode != mojom::SearchMode::kNone;
  }
  // The text the user typed, without an inline completion.
  const std::u16string& typed() const { return typed_; }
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
  using Rows = std::vector<UrlbarRow>;

  OmniboxView* field() const;
  void OnResultChanged(AutocompleteController*, bool) override;
  void SpacesChanged();
  // Starts the results for `typed_`. The first pass is synchronous.
  void Search(bool complete);
  void Refresh();
  // Says where results come from, the first time this profile sees some.
  void ExplainOnce();
  Rows BuildRows();
  // The autocomplete matches that the current mode shows.
  Rows Suggestions();
  // Shows the rest of the first result's address in the field, selected.
  void Complete();
  void DropCompletion();
  // The site that Tab searches for the current text.
  std::optional<Site> FindSite() const;
  GURL SiteSearchUrl() const;
  void SetText(const std::u16string& text);
  void EnterMode(mojom::SearchMode mode);
  bool DeleteSelected();
  void SelectResult(const std::string& id) override;
  void PickResult(const std::string& id, bool background) override;
  void Accept(const std::string& id, int modifiers);
  void FocusField(uint32_t start, uint32_t end) override;
  void ShowEditMenu(int32_t x, int32_t y) override;
  void RunEditMenu(const gfx::Point& screen);
  void SearchSite() override;
  void ClearSearchMode() override;
  void ClickNotification(uint32_t revision, uint32_t index) override;

  // Without the results, which are in `rows_`.
  mojom::UrlbarModelPtr model_ = mojom::UrlbarModel::New();
  std::unique_ptr<AutocompleteController> autocomplete_;
  base::ScopedObservation<AutocompleteController,
                          AutocompleteController::Observer>
      autocomplete_observation_{this};
  // The matches point to providers of `autocomplete_`.
  Rows rows_;
  std::u16string typed_;
  // The query to restore when Backspace leaves a search mode.
  std::u16string before_mode_;
  std::optional<Site> site_;
  // The field still shows the text that the bar opened with.
  bool untouched_ = true;
  bool complete_ = false;
  // The next results belong to a new query and replace all rows.
  bool new_query_ = true;
  std::string selected_;
  // The first result becomes the selection as soon as there is one.
  bool select_first_ = false;
  bool starting_ = false;
  uint32_t revision_ = 0;
  std::vector<Button> buttons_;
  base::CallbackListSubscription spaces_changed_;
  base::OneShotTimer exit_;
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
