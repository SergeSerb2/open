#ifndef OPEN_TRANSLATE_BAR_OVERLAY_H_
#define OPEN_TRANSLATE_BAR_OVERLAY_H_

#include <memory>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "components/prefs/pref_change_registrar.h"
#include "open/translate/bar_entry.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/views/view_tracker.h"

class BrowserView;
class BrowserWindowInterface;

namespace content {
class WebContents;
}  // namespace content

namespace open_desktop::translate {

// Owns on-demand translate bar overlays for one browser window: at most one
// overlay per visible page pane, created on first ShowBar() and removed after
// leaving. Follows each pane in Split View and Peek, and closes when a tab
// switches away or navigates.
class TranslateBarHost {
 public:
  DECLARE_USER_DATA(TranslateBarHost);

  explicit TranslateBarHost(BrowserView* owner);
  ~TranslateBarHost();
  TranslateBarHost(const TranslateBarHost&) = delete;
  TranslateBarHost& operator=(const TranslateBarHost&) = delete;

  static TranslateBarHost* From(BrowserWindowInterface* window);

  void SyncPanes();
  void ShowFor(content::WebContents* contents, bool focus);
  bool IsOpenFor(content::WebContents* contents) const;
  bool HandleEscape();
  void DismissAll();

#if BUILDFLAG(IS_MAC)
  void AppendNativeViews(std::vector<content::WebContents*>& front) const;
#endif

  void OnBarRequested(content::WebContents* contents);
  void OnBarDismissed(content::WebContents* contents);

 private:
  class PageWatcher;

  struct Entry {
    Entry();
    Entry(const Entry&) = delete;
    Entry& operator=(const Entry&) = delete;
    ~Entry();

    base::WeakPtr<content::WebContents> page;
    views::ViewTracker view;
  };

  void OnSidebarSideChanged();
  void OnWatcherDestroyed(PageWatcher* watcher);
  void PruneDeadEntries();
  views::View* FindPaneView(content::WebContents* contents) const;
  Entry* FindEntry(content::WebContents* contents);
  const Entry* FindEntry(content::WebContents* contents) const;
  void ObserveController(content::WebContents* contents);

  raw_ptr<BrowserView> owner_;
  base::WeakPtr<content::WebContents> pending_focus_page_;
  std::vector<std::unique_ptr<Entry>> entries_;
  std::vector<std::unique_ptr<PageWatcher>> watchers_;
  PrefChangeRegistrar pref_registrar_;
  ui::ScopedUnownedUserData<TranslateBarHost> registration_;
};

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_BAR_OVERLAY_H_
