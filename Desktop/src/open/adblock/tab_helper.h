// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef OPEN_ADBLOCK_TAB_HELPER_H_
#define OPEN_ADBLOCK_TAB_HELPER_H_

#include "base/callback_list.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace open_desktop::adblock {

// What the Site Control Center says about the shown page (adblock-fork §7.5).
// UI thread only. The state itself belongs to each content::Page: it survives
// pushState and comes back with the page from the back/forward cache.
class TabHelper : public content::WebContentsUserData<TabHelper>,
                  public content::WebContentsObserver {
 public:
  static TabHelper* GetOrCreate(content::WebContents* web_contents);
  // Adds counts to the page with |page_source_id| in |main_frame_id|, or drops
  // them when that page is gone (§7.5: a lost count is fine, a count leaking
  // into the next page is not).
  static void AddStopsForPage(content::GlobalRenderFrameHostId main_frame_id,
                              ukm::SourceId page_source_id,
                              int blocked);
  // Adds counts to the page that holds |frame|.
  static void AddStops(content::RenderFrameHost* frame, int blocked);

  TabHelper(const TabHelper&) = delete;
  TabHelper& operator=(const TabHelper&) = delete;
  ~TabHelper() override;

  int total_count();
  // Whether blocking was on when the shown page started. Its hidden elements
  // stay as they are until a reload, whatever the switches say by now.
  bool started_blocking();
  base::CallbackListSubscription ObserveCount(base::RepeatingClosure change);

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

 private:
  explicit TabHelper(content::WebContents* web_contents);
  friend class content::WebContentsUserData<TabHelper>;

  base::RepeatingClosureList changes_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace open_desktop::adblock

#endif  // OPEN_ADBLOCK_TAB_HELPER_H_
