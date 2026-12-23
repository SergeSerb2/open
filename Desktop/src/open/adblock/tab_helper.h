// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef OPEN_ADBLOCK_TAB_HELPER_H_
#define OPEN_ADBLOCK_TAB_HELPER_H_

#include "base/callback_list.h"

#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"

namespace open_desktop::adblock {

// Per-WebContents blocked count for the Site Control Center
// (adblock-fork §7.5). Owned by the WebContents;
// UI thread only. A new primary main-frame document resets the count; a
// same-document navigation (pushState) keeps it.
class TabHelper : public content::WebContentsUserData<TabHelper>,
                  public content::WebContentsObserver {
 public:
  static TabHelper* GetOrCreate(content::WebContents* web_contents);
  // Adds counts for |document| when it still exists and belongs to its
  // tab's primary page; else drops them (§7.5: a lost count is fine, a
  // count of a closed document leaking into the next page is not).
  static void AddStopsForDocument(content::WeakDocumentPtr document,
                                  content::GlobalRenderFrameHostId frame_id,
                                  std::string top_host,
                                  int blocked);

  TabHelper(const TabHelper&) = delete;
  TabHelper& operator=(const TabHelper&) = delete;
  ~TabHelper() override;

  void AddStops(int blocked);
  int total_count() const { return blocked_; }
  void ResetCounts();
  base::CallbackListSubscription ObserveCount(base::RepeatingClosure change);

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

 private:
  explicit TabHelper(content::WebContents* web_contents);
  friend class content::WebContentsUserData<TabHelper>;

  base::RepeatingClosureList changes_;
  int blocked_ = 0;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace open_desktop::adblock

#endif  // OPEN_ADBLOCK_TAB_HELPER_H_
