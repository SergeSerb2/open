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
#include "components/download/public/common/download_url_parameters.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "open/agents/agents.h"
#include "open/basics.h"
#include "open/little_window.h"
#include "open/peek.h"
#include "open/peek_stack.h"
#include "open/tab_actions.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom.h"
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

// The one rule for a Peek. The user clicked a link to `to` in `tab`, and `asked`
// for a Peek with the modifiers of the click or not. Forms, POST requests and
// navigations without a user gesture are no links and do not come here.
bool OpensPeek(tabs::TabInterface* tab, const GURL& to, bool asked) {
  auto* window = tab->GetBrowserWindowInterface();
  auto* page = tab->GetContents();
  const GURL& from = page->GetLastCommittedURL();
  return window->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
         !WindowSpaces::From(window).little() && tab->IsActivated() &&
         // A Peek is out of an agent's reach, and would open over the person's
         // tab.
         !agents::Controls(page) &&
         (IsBasicsPeek(from, to) ||
          (to.SchemeIsHTTPOrHTTPS() &&
           (asked || PeeksOtherSite(window->GetProfile(),
                                    OpenTabData::From(tab), from, to)) &&
           !NeedsTab(from) && !NeedsTab(to)));
}

// In a full stack the top page follows the link itself.
bool FullStack(tabs::TabInterface* tab) {
  auto* source = OpenTabData::From(tab).parent();
  return OpenTabData::From(source ? source : tab).peeks().size() >= kMaxPeeks;
}

// Loads `link` in `tab`, or in a Peek of it if the rule still allows one.
void Load(tabs::TabInterface* tab, const content::OpenURLParams& link,
          bool peek) {
  NavigateParams params(tab->GetBrowserWindowInterface(), link.url,
                        link.transition);
  params.FillNavigateParamsFromOpenURLParams(link);
  params.source_contents = tab->GetContents();
  params.frame_tree_node_id = content::FrameTreeNodeId();
  params.disposition = Disposition::kCurrentTab;
  params.open_peek = peek;
  Navigate(&params);
}

void OpenPeek(base::WeakPtr<tabs::TabInterface> source,
              content::OpenURLParams link) {
  if (source)
    Load(source.get(), link, /*peek=*/true);
}

// The Peek turned out to be a page that belongs in the tab with the link.
void ReturnToSource(base::WeakPtr<tabs::TabInterface> peek,
                    content::OpenURLParams link) {
  if (!peek)
    return;
  auto* window = peek->GetBrowserWindowInterface();
  auto* source =
      OpenTabData::Find(window->GetProfile(),
                        PeekOrigin::Of(peek->GetContents())->source);
  if (!source) {
    Load(peek.get(), link, /*peek=*/false);
    return;
  }
  window->GetTabStripModel()->CloseTab(peek->GetHandle(), CLOSE_NONE);
  Load(source, link, /*peek=*/false);
}

void Expand(base::WeakPtr<tabs::TabInterface> peek) {
  if (peek && OpenTabData::From(peek.get()).parent())
    ExpandPeek(peek.get());
}

class PeekThrottle : public content::NavigationThrottle {
 public:
  // `link` says that the user clicked a link which loads in its own tab. The
  // other navigations here are the first ones of a page.
  PeekThrottle(content::NavigationThrottleRegistry& registry, bool link)
      : content::NavigationThrottle(registry), link_(link) {}

  const char* GetNameForLogging() override { return "OpenPeekThrottle"; }

  ThrottleCheckResult WillStartRequest() override {
    auto* navigation = navigation_handle();
    auto* tab =
        tabs::TabInterface::MaybeGetFromContents(navigation->GetWebContents());
    if (!link_ || !tab || FullStack(tab) ||
        !OpensPeek(tab, navigation->GetURL(), /*asked=*/false)) {
      return PROCEED;
    }
    // Leave the navigation before a new tab starts one.
    Post(base::BindOnce(
        &OpenPeek, tab->GetWeakPtr(),
        content::OpenURLParams::FromNavigationHandle(navigation)));
    return CANCEL_AND_IGNORE;
  }

  // Only now it is known that the link of a new Peek leads to a sign-in or
  // payment page.
  ThrottleCheckResult WillRedirectRequest() override {
    auto* navigation = navigation_handle();
    auto* page = navigation->GetWebContents();
    const auto* origin = PeekOrigin::Of(page);
    if (link_ || !origin || !NeedsTab(navigation->GetURL()))
      return PROCEED;
    auto* tab = tabs::TabInterface::MaybeGetFromContents(page);
    if (!tab || !OpenTabData::From(tab).parent() ||
        OpenTabData::From(tab).dismissed()) {
      return PROCEED;
    }
    if (!origin->in_place) {
      Post(base::BindOnce(&Expand, tab->GetWeakPtr()));
      return PROCEED;
    }
    Post(base::BindOnce(
        &ReturnToSource, tab->GetWeakPtr(),
        content::OpenURLParams::FromNavigationHandle(navigation)));
    return CANCEL_AND_IGNORE;
  }

 private:
  static void Post(base::OnceClosure task) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                             std::move(task));
  }

  const bool link_;
};

// Chromium's use of Alt+click. The renderer sends every Alt+click here, because
// only the browser knows whether Alt asks for a Peek.
void Download(const NavigateParams& params) {
  auto* frame =
      params.initiator_frame_token
          ? content::RenderFrameHost::FromFrameToken(
                content::GlobalRenderFrameHostToken(
                    params.initiator_process_id, *params.initiator_frame_token))
          : nullptr;
  if (!frame ||
      frame->IsSandboxed(network::mojom::WebSandboxFlags::kDownloads)) {
    return;
  }
  auto download = frame->CreateDownloadUrlParameters(
      params.url,
      net::DefineNetworkTrafficAnnotation("open_alt_click_download", R"(
        semantics {
          sender: "Alt+click on a link"
          description: "Saves the target of a link to a file."
          trigger: "The user clicks a link while Alt (Option) is down."
          data: "None."
          destination: WEBSITE
        }
        policy {
          cookies_allowed: YES
          cookies_store: "user"
          setting: "This feature cannot be disabled by settings."
          policy_exception_justification: "Not implemented."
        })"));
  download->set_content_initiated(true);
  download->set_has_user_gesture(true);
  download->set_referrer(params.referrer.url);
  download->set_referrer_policy(
      content::Referrer::ReferrerPolicyForUrlRequest(params.referrer.policy));
  download->set_initiator(params.initiator_origin);
  download->set_download_source(download::DownloadSource::FROM_RENDERER);
  frame->GetBrowserContext()->GetDownloadManager()->DownloadUrl(
      std::move(download));
}

}  // namespace

LinkRoute::LinkRoute() = default;
LinkRoute::LinkRoute(const LinkRoute&) = default;
LinkRoute::~LinkRoute() = default;

LinkRoute RouteLink(NavigateParams& params) {
  LinkRoute route;
  const bool new_page = params.disposition == Disposition::kNewWindow ||
                        params.disposition == Disposition::kNewForegroundTab ||
                        params.disposition == Disposition::kNewBackgroundTab ||
                        params.disposition == Disposition::kNewSplitView;
  auto* tab = params.source_contents ? tabs::TabInterface::MaybeGetFromContents(
                                           params.source_contents)
                                     : nullptr;
  // The data of a form would be lost on the way to another page.
  if (!tab || (!new_page && !params.open_peek) || params.post_data ||
      params.window_features.is_form_submission ||
      params.window_features.is_split || !params.user_gesture ||
      (!params.url.SchemeIsHTTPOrHTTPS() &&
       !IsBasicsPeek(params.source_contents->GetLastCommittedURL(),
                     params.url))) {
    return route;
  }
  auto* window = tab->GetBrowserWindowInterface();
  if (!window || params.browser != window)
    return route;

  auto& data = OpenTabData::From(tab);
  const LinkPress press = data.TakeLinkPress();
  const bool active = window->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
                      tab->IsActivated();
  // A script can open a page with any disposition. Only a real click asks for
  // a Peek or the Little window.
  const bool clicked =
      active && press.pending && params.original_user_gesture;
  const bool little = active && WindowSpaces::From(window).little();
  if (clicked && OpensLittleWindow(press.modifiers) && !little &&
      !params.contents_to_insert) {
    route.handled = OpenLittleWindow(window->GetProfile(), params.url,
                                     data.container()) != nullptr;
    return route;
  }

  // Leave a page with an opener alone: the two pages talk to each other.
  const bool alone =
      !params.contents_to_insert || !params.contents_to_insert->HasOpener();
  const bool asked = clicked && alone &&
                     PeeksWithModifiers(window->GetProfile(), press.modifiers);
  if (asked && little) {
    OpenLittleLinkInBrowser(window, params.url);
    route.handled = true;
    return route;
  }
  // A link with its own target opens a new page on a plain click. Every other
  // click and key has a meaning of its own.
  const bool plain =
      params.open_peek ||
      (alone && params.disposition == Disposition::kNewForegroundTab &&
       params.original_user_gesture && !press.modifiers);
  if ((!asked && !plain) || !OpensPeek(tab, params.url, asked)) {
    if (params.disposition == Disposition::kNewSplitView &&
        press.modifiers == blink::WebInputEvent::kAltKey) {
      Download(params);
      route.handled = true;
    }
    return route;
  }

  if (FullStack(tab)) {
    if (params.contents_to_insert) {
      // Chromium loads the link in the page that it gets back.
      params.contents_to_insert.reset();
      params.navigated_or_inserted_contents = params.source_contents;
      route.handled = true;
    }
    params.disposition = Disposition::kCurrentTab;
    return route;
  }
  route.peek_from = tab->GetWeakPtr();
  route.link = press.link;
  route.in_place = params.open_peek;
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
  PeekOrigin::Of(page)->in_place = route.in_place;
  PeekStack::Push(source ? source : from, peek);
  RecordMove(from->GetBrowserWindowInterface()->GetProfile(), kMovePeek);
  PeekStack::HideOffers(peek->GetBrowserWindowInterface());
  ActivateTab(peek);
}

void AddPeekThrottle(content::NavigationThrottleRegistry& registry) {
  auto& navigation = registry.GetNavigationHandle();
  if (!navigation.IsInPrimaryMainFrame() || !navigation.IsRendererInitiated() ||
      !navigation.HasUserGesture() || navigation.IsPost() ||
      navigation.IsFormSubmission()) {
    return;
  }
  const bool link = navigation.WasInitiatedByLinkClick();
  if (link || navigation.GetWebContents()
                  ->GetController()
                  .IsInitialNavigation()) {
    registry.AddThrottle(std::make_unique<PeekThrottle>(registry, link));
  }
}

}  // namespace open_desktop
