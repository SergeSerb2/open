// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "open/adblock/service.h"

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "open/adblock/lists.h"
#include "url/gurl.h"

namespace open_desktop::adblock {
namespace {

// The setup is going to ask about blocking, or was closed before the answer.
// The answer, or a click on the switch in Settings, gives kEnabled a value.
constexpr char kAsks[] = "open.adblock.asks";
constexpr char kWelcomeSeen[] = "open.welcome.seen";

class Factory final : public ProfileKeyedServiceFactory {
 public:
  Factory()
      : ProfileKeyedServiceFactory(
            "OpenAdBlock",
            ProfileSelections::BuildForRegularAndIncognito()) {}

  static Factory& Instance() {
    static base::NoDestructor<Factory> factory;
    return *factory;
  }

  Service* Get(content::BrowserContext* context) {
    return static_cast<Service*>(GetServiceForBrowserContext(context, true));
  }

 private:
  bool ServiceIsCreatedWithBrowserContext() const override { return true; }

  void RegisterProfilePrefs(
      user_prefs::PrefRegistrySyncable* registry) override {
    registry->RegisterBooleanPref(kEnabled, true);
    registry->RegisterListPref(kExceptions);
    registry->RegisterBooleanPref(kAsks, false);
  }

  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override {
    return std::make_unique<Service>(Profile::FromBrowserContext(context));
  }
};

}  // namespace

void RegisterFactory() {
  Factory::Instance();
}

Service* Service::Get(content::BrowserContext* context) {
  return context ? Factory::Instance().Get(context) : nullptr;
}

Service::Service(Profile* profile)
    : profile_(profile), matcher_(base::MakeRefCounted<Matcher>()) {
  if (!profile_->IsOffTheRecord()) {
    // Panels::MaybeWelcome shows the setup on the same condition. It runs
    // after the first window, which can be later than the first list check.
    // The setup never comes back, so a start without it asks nothing.
    auto* prefs = profile_->GetPrefs();
    const auto* command = base::CommandLine::ForCurrentProcess();
    prefs->SetBoolean(kAsks, !prefs->GetBoolean(kWelcomeSeen) &&
                                 !command->HasSwitch("kiosk") &&
                                 (prefs->HasPrefPath(kWelcomeSeen) ||
                                  !command->HasSwitch("no-first-run")));
    lists_ = std::make_unique<Lists>(profile_);
  }
  auto* owner = lists_ ? this : Get(profile_->GetOriginalProfile());
  subscription_ = owner->lists_->Subscribe(matcher_);
  // Incognito reads the parent's choices until its first session-only edit.
  prefs_.Init(profile_->GetPrefs());
  prefs_.Add(kEnabled, base::BindRepeating(&Service::UpdateEnabled,
                                           base::Unretained(this)));
  prefs_.Add(kExceptions, base::BindRepeating(&Service::UpdateExclusions,
                                              base::Unretained(this)));
  UpdateExclusions();
  UpdateEnabled();
  initialized_ = true;
}

Service::~Service() = default;

void Service::Shutdown() {
  prefs_.RemoveAll();
  subscription_ = {};
  lists_.reset();
  AdBlockMatcherTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce(&Matcher::SetEnabled, matcher_, false));
}

bool Service::IsEnabled() const {
  return profile_->GetPrefs()->GetBoolean(kEnabled);
}

bool Service::MayDownloadLists() const {
  const auto* prefs = profile_->GetPrefs();
  return IsEnabled() &&
         (!prefs->GetBoolean(kAsks) || prefs->HasPrefPath(kEnabled));
}

void Service::UpdateEnabled() {
  const bool enabled = IsEnabled();
  AdBlockMatcherTaskRunner()->PostTask(
      FROM_HERE, base::BindOnce(&Matcher::SetEnabled, matcher_, enabled));
  if (enabled) {
    auto* owner = lists_ ? this : Get(profile_->GetOriginalProfile());
    owner->lists_->Start();
  }
  ResetFactories();
}

void Service::UpdateExclusions() {
  exclusions_.clear();
  for (const auto& entry : profile_->GetPrefs()->GetList(kExceptions)) {
    if (entry.is_string()) {
      exclusions_.insert(entry.GetString());
    }
  }
  AdBlockMatcherTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(&Matcher::SetExclusions, matcher_, exclusions_));
  ResetFactories();
}

void Service::ResetFactories() {
  if (!initialized_)
    return;
  profile_->ForEachLoadedStoragePartition(
      [](content::StoragePartition* part) { part->ResetURLLoaderFactories(); });
}

bool Service::IsExcludedOnUi(std::string_view host) const {
  return HostIsExcluded(exclusions_, host);
}

bool Service::BlocksOn(const GURL& url) const {
  return IsEnabled() && url.SchemeIsHTTPOrHTTPS() &&
         !IsExcludedOnUi(url.host());
}

void Service::SetSiteEnabled(content::WebContents* contents, bool enabled) {
  const auto& url = contents->GetLastCommittedURL();
  if (contents->GetBrowserContext() != profile_ || !url.SchemeIsHTTPOrHTTPS() ||
      !IsEnabled() || enabled == !IsExcludedOnUi(url.host())) {
    return;
  }
  auto site = net::registry_controlled_domains::GetDomainAndRegistry(
      url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  if (site.empty()) {
    site = url.host();
  }
  auto next = exclusions_;
  if (enabled) {
    next.erase(site);
  } else {
    next.insert(site);
  }
  base::ListValue entries;
  for (const auto& domain : next) {
    entries.Append(domain);
  }
  profile_->GetPrefs()->SetList(kExceptions, std::move(entries));
  contents->GetController().Reload(content::ReloadType::BYPASSING_CACHE, true);
}

}  // namespace open_desktop::adblock
