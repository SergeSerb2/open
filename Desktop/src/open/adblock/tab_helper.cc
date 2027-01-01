// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "open/adblock/tab_helper.h"

#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/page_user_data.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "open/adblock/service.h"

namespace open_desktop::adblock {
namespace {

class PageState : public content::PageUserData<PageState> {
 public:
  int blocked = 0;
  bool started_blocking = false;

 private:
  explicit PageState(content::Page& page) : PageUserData(page) {}
  friend PageUserData;
  PAGE_USER_DATA_KEY_DECL();
};
PAGE_USER_DATA_KEY_IMPL(PageState);

}  // namespace

// static
TabHelper* TabHelper::GetOrCreate(content::WebContents* web_contents) {
  CreateForWebContents(web_contents);
  return FromWebContents(web_contents);
}

// static
void TabHelper::AddStopsForPage(content::GlobalRenderFrameHostId main_frame_id,
                                ukm::SourceId page_source_id,
                                int blocked) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto* main = content::RenderFrameHost::FromID(main_frame_id);
  // A prerendered page has no source id yet, and its frame holds no other.
  if (main && (main->IsInLifecycleState(
                   content::RenderFrameHost::LifecycleState::kPrerendering) ||
               (page_source_id != ukm::kInvalidSourceId &&
                main->GetPageUkmSourceId() == page_source_id))) {
    AddStops(main, blocked);
  }
}

// static
void TabHelper::AddStops(content::RenderFrameHost* frame, int blocked) {
  auto* main = frame->GetOutermostMainFrame();
  auto& page = main->GetPage();
  PageState::GetOrCreateForPage(page)->blocked += blocked;
  if (page.IsPrimary()) {
    GetOrCreate(content::WebContents::FromRenderFrameHost(main))
        ->changes_.Notify();
  }
}

TabHelper::TabHelper(content::WebContents* web_contents)
    : content::WebContentsUserData<TabHelper>(*web_contents),
      content::WebContentsObserver(web_contents) {}

TabHelper::~TabHelper() = default;

base::CallbackListSubscription TabHelper::ObserveCount(
    base::RepeatingClosure change) {
  return changes_.Add(std::move(change));
}

int TabHelper::total_count() {
  auto* state = PageState::GetForPage(web_contents()->GetPrimaryPage());
  return state ? state->blocked : 0;
}

bool TabHelper::started_blocking() {
  auto* state = PageState::GetForPage(web_contents()->GetPrimaryPage());
  return state && state->started_blocking;
}

void TabHelper::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  const bool primary = navigation_handle->IsInPrimaryMainFrame();
  if ((!primary && !navigation_handle->IsInPrerenderedMainFrame()) ||
      !navigation_handle->HasCommitted() ||
      navigation_handle->IsSameDocument()) {
    return;
  }
  // A page from the back/forward cache or a prerender started before.
  if (!navigation_handle->IsServedFromBackForwardCache() &&
      !navigation_handle->IsPrerenderedPageActivation()) {
    auto* service = Service::Get(web_contents()->GetBrowserContext());
    PageState::GetOrCreateForPage(
        navigation_handle->GetRenderFrameHost()->GetPage())
        ->started_blocking =
        service && service->BlocksOn(navigation_handle->GetURL());
  }
  if (primary) {
    changes_.Notify();
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(TabHelper);

}  // namespace open_desktop::adblock
