// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef OPEN_ADBLOCK_SERVICE_H_
#define OPEN_ADBLOCK_SERVICE_H_

#include <memory>
#include <string_view>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "open/adblock/matcher.h"

class GURL;
class Profile;
namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace open_desktop::adblock {

inline constexpr char kEnabled[] = "open.adblock.enabled";
inline constexpr char kExceptions[] = "open.adblock.exceptions";

class Lists;
void RegisterFactory();

// UI thread. The matcher and the immutable engine outlive in-flight requests.
class Service final : public KeyedService {
 public:
  static Service* Get(content::BrowserContext* context);
  explicit Service(Profile* profile);
  ~Service() override;
  void Shutdown() override;

  bool IsEnabled() const;
  bool IsExcludedOnUi(std::string_view host) const;
  // Whether a page at |url| is blocked on: both switches are on for it.
  bool BlocksOn(const GURL& url) const;
  // Blocking is on and the setup does not wait for an answer about it.
  bool MayDownloadLists() const;
  void SetSiteEnabled(content::WebContents* contents, bool enabled);
  scoped_refptr<Matcher> matcher() const { return matcher_; }

 private:
  void UpdateEnabled();
  void UpdateExclusions();
  void ResetFactories();

  const raw_ptr<Profile> profile_;
  const scoped_refptr<Matcher> matcher_;
  base::flat_set<std::string> exclusions_;
  // Only the original profile downloads and publishes engines.
  std::unique_ptr<Lists> lists_;
  base::CallbackListSubscription subscription_;
  PrefChangeRegistrar prefs_;
  bool initialized_ = false;
};

}  // namespace open_desktop::adblock

#endif  // OPEN_ADBLOCK_SERVICE_H_
