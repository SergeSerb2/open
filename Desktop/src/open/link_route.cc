#include "open/link_route.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "open/agents/agents.h"
#include "open/little_window.h"
#include "open/peek.h"
#include "open/tab_actions.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"

namespace open_desktop {
namespace {

using Disposition = ui::mojom::WindowOpenDisposition;

bool OpensLittleWindow(int modifiers) {
  using Input = blink::WebInputEvent;
#if BUILDFLAG(IS_MAC)
  return modifiers == (Input::kMetaKey | Input::kAltKey);
#else
  return modifiers == (Input::kControlKey | Input::kAltKey);
#endif
}

const OpenTabData& Root(const OpenTabData& data) {
  return data.parent() ? OpenTabData::From(data.parent()) : data;
}

void OpenPeek(base::WeakPtr<tabs::TabInterface> source,
              content::OpenURLParams link) {
  if (!source || !source->IsActivated())
    return;
  NavigateParams params(source->GetBrowserWindowInterface(), link.url,
                        link.transition);
  params.FillNavigateParamsFromOpenURLParams(link);
  params.source_contents = source->GetContents();
  params.disposition = Disposition::kNewBackgroundTab;
  params.open_peek = true;
  Navigate(&params);
}

class PeekThrottle : public content::NavigationThrottle {
 public:
  explicit PeekThrottle(content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}

  const char* GetNameForLogging() override { return "OpenPeekThrottle"; }

  ThrottleCheckResult WillStartRequest() override {
    auto* navigation = navigation_handle();
    auto* page = navigation->GetWebContents();
    auto* tab = tabs::TabInterface::MaybeGetFromContents(page);
    if (!tab || !tab->IsActivated())
      return PROCEED;
    auto* window = tab->GetBrowserWindowInterface();
    const auto& data = OpenTabData::From(tab);
    if (window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
        WindowSpaces::From(window).little() ||
        Root(data).peeks().size() >= kMaxPeeks ||
        !PeeksOtherSite(window->GetProfile(), data,
                        page->GetLastCommittedURL(), navigation->GetURL()))
      return PROCEED;
    // Leave the navigation before a new tab starts one.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&OpenPeek, tab->GetWeakPtr(),
                       content::OpenURLParams::FromNavigationHandle(navigation)));
    return CANCEL_AND_IGNORE;
  }
};

}  // namespace

LinkRoute::LinkRoute() = default;
LinkRoute::LinkRoute(const LinkRoute&) = default;
LinkRoute::~LinkRoute() = default;

LinkRoute RouteLink(NavigateParams& params) {
  LinkRoute route;
  auto* window = params.browser.get();
  const bool new_page = params.disposition == Disposition::kNewWindow ||
                        params.disposition == Disposition::kNewForegroundTab ||
                        params.disposition == Disposition::kNewBackgroundTab ||
                        params.disposition == Disposition::kNewSplitView;
  if (!window || window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      !new_page || params.window_features.is_split || !params.source_contents ||
      !params.url.SchemeIsHTTPOrHTTPS() || !params.user_gesture)
    return route;
  auto* tab = window->GetTabStripModel()->GetActiveTab();
  if (!tab || tab->GetContents() != params.source_contents)
    return route;

  auto& data = OpenTabData::From(tab);
  const LinkPress press = data.TakeLinkPress();
  // A script can open a page with any disposition. Only a real click asks for
  // a Peek or the Little window.
  const bool clicked = press.pending && params.original_user_gesture;
  const bool little = WindowSpaces::From(window).little();
  if (clicked && OpensLittleWindow(press.modifiers) && !little &&
      !params.contents_to_insert) {
    route.handled = OpenLittleWindow(window->GetProfile(), params.url,
                                     data.container()) != nullptr;
    return route;
  }

  const bool asked =
      clicked && PeeksWithModifiers(window->GetProfile(), press.modifiers);
  if (asked && little) {
    OpenLittleLinkInBrowser(window, params.url);
    route.handled = true;
    return route;
  }
  // A link with its own target opens a new page on a plain click. Leave a page
  // with an opener alone: the two pages talk to each other.
  const bool other_site =
      params.disposition == Disposition::kNewForegroundTab &&
      params.original_user_gesture && !press.modifiers && !little &&
      (!params.contents_to_insert || !params.contents_to_insert->HasOpener()) &&
      PeeksOtherSite(window->GetProfile(), data,
                     params.source_contents->GetLastCommittedURL(), params.url);
  if (!asked && !other_site && !params.open_peek)
    return route;

  if (Root(data).peeks().size() >= kMaxPeeks) {
    // The stack is full. The top Peek shows the link itself.
    if (!other_site && !params.contents_to_insert)
      params.disposition = Disposition::kCurrentTab;
    return route;
  }
  route.peek_from = tab->GetWeakPtr();
  route.link = press.link;
  params.disposition = Disposition::kNewBackgroundTab;
  // A Peek belongs to its source tab, also for a site with a Space of its own.
  params.open_skip_space_routing = true;
  return route;
}

void AttachPeek(const LinkRoute& route, content::WebContents* page) {
  auto* from = route.peek_from.get();
  auto* peek = tabs::TabInterface::GetFromContents(page);
  auto* source = OpenTabData::From(from).parent();
  PeekOrigin::Set(page, OpenTabData::Id(from), route.link);
  OpenTabData::From(peek).Attach(source ? source : from, peek);
  ActivateTab(peek);
}

void AddPeekThrottle(content::NavigationThrottleRegistry& registry) {
  auto& navigation = registry.GetNavigationHandle();
  if (navigation.IsInPrimaryMainFrame() && navigation.IsRendererInitiated() &&
      navigation.WasInitiatedByLinkClick() && navigation.HasUserGesture() &&
      !navigation.IsPost() && !navigation.IsFormSubmission() &&
      // A Peek is out of an agent's reach, and would open over the person's tab.
      !agents::Controls(navigation.GetWebContents())) {
    registry.AddThrottle(std::make_unique<PeekThrottle>(registry));
  }
}

}  // namespace open_desktop
