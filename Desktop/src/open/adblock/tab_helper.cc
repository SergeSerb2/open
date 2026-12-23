// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "open/adblock/tab_helper.h"

#include <string>

#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace open_desktop::adblock {

// static
TabHelper* TabHelper::GetOrCreate(content::WebContents* web_contents) {
  CreateForWebContents(web_contents);
  return FromWebContents(web_contents);
}

// static
void TabHelper::AddStopsForDocument(content::WeakDocumentPtr document,
                                    content::GlobalRenderFrameHostId frame_id,
                                    std::string top_host,
                                    int blocked) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  content::RenderFrameHost* rfh = document.AsRenderFrameHostIfValid();
  if (!rfh && frame_id) {
    // WillCreateURLLoaderFactory for kDocumentSubResource runs before commit,
    // so the WeakDocumentPtr captured there may belong to the previous
    // document on the same RenderFrameHost. Fall back to the active RFH when
    // its committed primary main frame matches the factory's top_host.
    content::RenderFrameHost* candidate =
        content::RenderFrameHost::FromID(frame_id);
    if (candidate && candidate->IsActive() &&
        candidate->GetPage().IsPrimary()) {
      const GURL committed = candidate->GetMainFrame()->GetLastCommittedURL();
      if (top_host.empty() || committed.host() == top_host) {
        rfh = candidate;
      }
    }
  }
  // Gone, or not the primary page (back/forward cache, prerender).
  if (!rfh || !rfh->GetPage().IsPrimary()) {
    return;
  }
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (web_contents) {
    GetOrCreate(web_contents)->AddStops(blocked);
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

void TabHelper::AddStops(int blocked) {
  blocked_ += blocked;
  changes_.Notify();
}

void TabHelper::ResetCounts() {
  blocked_ = 0;
  changes_.Notify();
}

void TabHelper::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted()) {
    return;
  }
  if (!navigation_handle->IsSameDocument()) {
    ResetCounts();
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(TabHelper);

}  // namespace open_desktop::adblock
