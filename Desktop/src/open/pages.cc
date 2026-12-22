#include "open/pages.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "open/basics.h"
#include "open/news.h"
#include "open/overlays.h"
#include "open/sidebar_store.h"
#include "open/start_page.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace open_desktop {
namespace {

using Disposition = ui::mojom::WindowOpenDisposition;

content::WebContents* Load(BrowserWindowInterface* window,
                           const char* url,
                           Disposition disposition) {
  NavigateParams params(window, GURL(url), ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  params.disposition = disposition;
  Navigate(&params);
  return params.navigated_or_inserted_contents;
}

tabs::TabInterface* FindTab(BrowserWindowInterface* window, const char* url) {
  for (auto* tab : *window->GetTabStripModel()) {
    if (tab->GetContents()->GetVisibleURL() == url)
      return tab;
  }
  return nullptr;
}

void ShowPage(BrowserWindowInterface* window, const char* url) {
  if (auto* tab = FindTab(window, url))
    ActivateInWindow(window, tab);
  else
    Load(window, url, Disposition::kNewForegroundTab);
}

// True if the window shows the start page, or a new tab that nobody has used.
bool HasBlankTab(BrowserWindowInterface* window) {
  auto* tab = window->GetTabStripModel()->GetActiveTab();
  if (!tab)
    return false;
  return OpenTabData::From(tab).lock_tab()
             ? ShowsStartPage(window, tab->GetContents())
             : OpenTabData::UnusedNewTab(tab);
}

void OpenNews(base::WeakPtr<BrowserWindowInterface> window) {
  // Another window can have opened the page in the meantime.
  if (!window || !HasNews())
    return;
  SkipNews();
  if (HasBlankTab(window.get())) {
    Load(window.get(), kNewsUrl, Disposition::kCurrentTab);
    return;
  }
  if (auto* page =
          Load(window.get(), kNewsUrl, Disposition::kNewBackgroundTab)) {
    MarkUnread(page);
  }
}

}  // namespace

void ShowBasics(BrowserWindowInterface* window) {
  ShowPage(window, kBasicsUrl);
}

void ShowNews(BrowserWindowInterface* window) {
  // The pages of the app do not open in a Private or Guest window.
  if (window->GetProfile()->IsOffTheRecord() || ReleaseNotes().empty())
    Load(window, kReleasesUrl, Disposition::kNewForegroundTab);
  else
    ShowPage(window, kNewsUrl);
}

void PrepareBasics(BrowserWindowInterface* window) {
  if (HasBlankTab(window))
    Load(window, kBasicsUrl, Disposition::kCurrentTab);
}

void FileBasics(BrowserWindowInterface* window) {
  auto* tab = FindTab(window, kBasicsUrl);
  // The first launch came with a link, and its page is the person's own.
  if (!tab) {
    if (auto* page =
            Load(window, kBasicsUrl, Disposition::kNewBackgroundTab)) {
      tab = tabs::TabInterface::GetFromContents(page);
    }
  }
  if (tab && !tab->IsPinned())
    (void)CreateFolder(window, {tab}, "Open basics", nullptr);
}

void ShowNewsAfterUpdate(BrowserWindowInterface* window) {
  auto* profile = window->GetProfile();
  if (!profile->GetPrefs()->GetBoolean(kNewsPref) || !HasNews())
    return;
  auto open = base::BindOnce(&OpenNews, window->GetWeakPtr());
  // The tabs of the last session come first.
  if (auto* store = SidebarStore::For(profile))
    store->WhenSettled(std::move(open));
  else
    std::move(open).Run();
}

void AttemptMove(BrowserWindowInterface* window,
                 std::string_view move,
                 content::WebContents* page) {
  if (move == kMovePeek) {
    NavigateParams params(window, GURL(kBasicsPeekUrl),
                          ui::PAGE_TRANSITION_LINK);
    params.disposition = Disposition::kNewForegroundTab;
    params.source_contents = page;
    params.user_gesture = true;
    params.open_peek = true;
    Navigate(&params);
    return;
  }
  if (move == kMoveSpace && WindowSpaces::From(window).all().size() < 2) {
    RunAction(window, "space-create");
    return;
  }
  if (move == kMoveSplit &&
      tabs::TabInterface::GetFromContents(page)->IsPinned()) {
    // Split View takes no tab from a folder. The page comes along in a normal
    // tab.
    Load(window, kBasicsUrl, Disposition::kNewForegroundTab);
  }
  RunAction(window, MoveShortcut(window, move));
}

}  // namespace open_desktop
