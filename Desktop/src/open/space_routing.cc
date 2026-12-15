// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/space-routing/ZenSpaceRoutingManager.sys.mjs (commit a9b6d24f)

#include "open/space_routing.h"

#include <utility>

#include "base/containers/lru_cache.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "open/tab_data.h"
#include "third_party/re2/src/re2/re2.h"

namespace open_desktop::space_routing {
namespace {

LittleWindowOpener g_little_window_opener = nullptr;

std::string NormalizeUrl(std::string_view input) {
  std::string clean =
      base::ToLowerASCII(base::TrimWhitespaceASCII(input, base::TRIM_ALL));
  if (clean.starts_with("https://")) {
    clean.erase(0, 8);
  } else if (clean.starts_with("http://")) {
    clean.erase(0, 7);
  }
  if (clean.starts_with("www.")) {
    clean.erase(0, 4);
  }
  if (!clean.empty() && clean.back() == '/') {
    clean.pop_back();
  }
  return clean;
}

}  // namespace

void SetLittleWindowOpener(LittleWindowOpener opener) {
  g_little_window_opener = opener;
}

BrowserWindowInterface* OpenInLittleWindow(Profile* profile,
                                           const GURL& url,
                                           const std::string& container) {
  return g_little_window_opener
             ? g_little_window_opener(profile, url, container)
             : nullptr;
}

bool IsValidMatchType(std::string_view match_type) {
  return match_type == "contains" || match_type == "equal-to" ||
         match_type == "regex";
}

RouteConfig LoadRules(Profile* profile) {
  RouteConfig config;
  const auto& dict = profile->GetPrefs()->GetDict(kSpaceRoutingPref);
  if (const auto* def = dict.FindString("default_external")) {
    CHECK(!def->empty());
    config.default_external = *def;
  }
  if (const auto* list = dict.FindList("rules")) {
    for (const auto& entry : *list) {
      const auto* item = entry.GetIfDict();
      if (!item) {
        continue;
      }
      const auto* id = item->FindString("id");
      const auto* ref = item->FindString("reference");
      const auto* open_in = item->FindString("open_in");
      const auto* match_type = item->FindString("match_type");
      const auto* container = item->FindString("container");
      if (!id || !ref || !open_in || !match_type ||
          !IsValidMatchType(*match_type)) {
        continue;
      }
      config.rules.push_back(
          {*id, *ref, *open_in, *match_type, container ? *container : ""});
    }
  }
  return config;
}

size_t SaveRules(Profile* profile,
                 std::vector<RouteRule> rules,
                 std::optional<std::string> default_external) {
  auto* prefs = profile->GetPrefs();
  std::string current_default = default_external
                                    ? std::move(*default_external)
                                    : LoadRules(profile).default_external;
  CHECK(!current_default.empty());

  base::ListValue stored;
  for (auto& rule : rules) {
    std::string trimmed;
    base::TrimWhitespaceASCII(rule.reference, base::TRIM_ALL, &trimmed);
    if (trimmed.empty()) {
      continue;
    }
    if (rule.id.empty()) {
      rule.id = base::Uuid::GenerateRandomV4().AsLowercaseString();
    }
    base::DictValue entry = base::DictValue()
                                .Set("id", rule.id)
                                .Set("reference", rule.reference)
                                .Set("open_in", rule.open_in)
                                .Set("match_type", rule.match_type);
    if (!rule.container.empty()) {
      entry.Set("container", rule.container);
    }
    stored.Append(std::move(entry));
  }
  const size_t count = stored.size();
  {
    ScopedDictPrefUpdate update(prefs, kSpaceRoutingPref);
    update->Set("rules", std::move(stored));
    update->Set("default_external", std::move(current_default));
  }
  prefs->CommitPendingWrite();
  return count;
}

bool IsRouteMatching(std::string_view url, const RouteRule& rule) {
  std::string_view trimmed_ref =
      base::TrimWhitespaceASCII(rule.reference, base::TRIM_ALL);
  if (url.empty() || trimmed_ref.empty()) {
    return false;
  }
  if (rule.match_type == "contains") {
    return base::ToLowerASCII(url).find(base::ToLowerASCII(rule.reference)) !=
           std::string::npos;
  }
  if (rule.match_type == "equal-to") {
    return NormalizeUrl(url) == NormalizeUrl(rule.reference);
  }
  if (rule.match_type == "regex") {
    // UI sequence only. Match by pattern so edits cannot reuse stale rules.
    static base::NoDestructor<
        base::LRUCache<std::string, std::unique_ptr<re2::RE2>>>
        cache(128);
    auto it = cache->Get(rule.reference);
    if (it == cache->end()) {
      re2::RE2::Options options;
      options.set_case_sensitive(false);
      options.set_log_errors(false);
      auto pattern = std::make_unique<re2::RE2>(rule.reference, options);
      if (!pattern->ok())
        LOG(ERROR) << "Invalid Space routing regex: " << pattern->error();
      it = cache->Put(rule.reference, std::move(pattern));
    }
    return it->second->ok() && re2::RE2::PartialMatch(url, *it->second);
  }
  return false;
}

std::string MatchRoute(Profile* profile,
                       std::string_view url,
                       bool from_external) {
  const auto config = LoadRules(profile);
  for (const auto& rule : config.rules) {
    if (IsRouteMatching(url, rule)) {
      return rule.open_in;
    }
  }
  return from_external ? config.default_external : kMostRecentSpaceRoute;
}

bool ShouldUseRouteContainer(
    const std::optional<std::string>& explicit_container,
    const std::string& source_space_container,
    bool from_external) {
  if (!explicit_container.has_value() || from_external) {
    return true;
  }
  return *explicit_container == source_space_container;
}

std::optional<ResolvedRoute> ResolveNewTabRoute(
    BrowserWindowInterface* window,
    const GURL& url,
    const std::optional<std::string>& explicit_container,
    bool from_external,
    std::string_view source_space_id) {
  if (!window || window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      window->GetProfile()->IsOffTheRecord() || !url.is_valid()) {
    return std::nullopt;
  }
  auto* spaces = WindowSpaces::MaybeFrom(window);
  if (!spaces || spaces->little()) {
    return std::nullopt;
  }
  const auto config = LoadRules(window->GetProfile());
  std::string target =
      from_external ? config.default_external : kMostRecentSpaceRoute;
  std::string rule_container;
  for (const auto& rule : config.rules) {
    if (IsRouteMatching(url.spec(), rule)) {
      target = rule.open_in;
      rule_container = rule.container;
      break;
    }
  }
  const std::string src_id =
      source_space_id.empty() ? spaces->active() : std::string(source_space_id);
  const auto* source_space = spaces->Find(src_id);
  if (!source_space) {
    source_space = spaces->Find(spaces->active());
  }
  CHECK(source_space);
  if (target == kDefaultExternalRoute) {
    const std::string resolved_container =
        !rule_container.empty() &&
                HasContainer(window->GetProfile(), rule_container)
            ? rule_container
            : source_space->container;
    return ResolvedRoute{
        "",
        resolved_container,
        ShouldUseRouteContainer(explicit_container, source_space->container,
                                from_external),
        /*open_in_little_window=*/true,
    };
  }
  if (target == kMostRecentSpaceRoute) {
    return std::nullopt;
  }
  const auto* target_space = spaces->Find(target);
  if (!target_space) {
    return std::nullopt;
  }
  const std::string resolved_container =
      !rule_container.empty() &&
              HasContainer(window->GetProfile(), rule_container)
          ? rule_container
          : target_space->container;
  return ResolvedRoute{
      target_space->id,
      resolved_container,
      ShouldUseRouteContainer(explicit_container, source_space->container,
                              from_external),
      /*open_in_little_window=*/false,
  };
}

}  // namespace open_desktop::space_routing
