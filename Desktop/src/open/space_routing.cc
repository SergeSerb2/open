// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/space-routing/ZenSpaceRoutingManager.sys.mjs (commit a9b6d24f)

#include "open/space_routing.h"

#include <utility>

#include "base/logging.h"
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

bool IsValidMatchType(std::string_view match_type) {
  return match_type == "contains" || match_type == "equal-to" ||
         match_type == "regex";
}

RouteConfig LoadRules(Profile* profile) {
  RouteConfig config;
  const auto& dict = profile->GetPrefs()->GetDict(kSpaceRoutingPref);
  if (const auto* def = dict.FindString("default_external");
      def && !def->empty()) {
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
      if (!id || !ref || !open_in || !match_type ||
          !IsValidMatchType(*match_type)) {
        continue;
      }
      config.rules.push_back({*id, *ref, *open_in, *match_type});
    }
  }
  return config;
}

size_t SaveRules(Profile* profile,
                 std::vector<RouteRule> rules,
                 std::optional<std::string> default_external) {
  auto* prefs = profile->GetPrefs();
  std::string current_default = kDefaultExternalRoute;
  if (const auto* existing =
          prefs->GetDict(kSpaceRoutingPref).FindString("default_external");
      existing && !existing->empty()) {
    current_default = *existing;
  }
  if (default_external.has_value() && !default_external->empty()) {
    current_default = std::move(*default_external);
  }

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
    stored.Append(base::DictValue()
                      .Set("id", rule.id)
                      .Set("reference", rule.reference)
                      .Set("open_in", rule.open_in)
                      .Set("match_type", rule.match_type));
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
    re2::RE2::Options options;
    options.set_case_sensitive(false);
    options.set_log_errors(false);
    re2::RE2 pattern(rule.reference, options);
    if (!pattern.ok()) {
      LOG(ERROR) << "Space routing invalid regex '" << rule.reference
                 << "': " << pattern.error();
      return false;
    }
    return re2::RE2::PartialMatch(url, pattern);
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
    bool from_external) {
  if (!window || window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      window->GetProfile()->IsOffTheRecord() || !url.is_valid()) {
    return std::nullopt;
  }
  auto* spaces = WindowSpaces::MaybeFrom(window);
  if (!spaces) {
    return std::nullopt;
  }
  const std::string target =
      MatchRoute(window->GetProfile(), url.spec(), from_external);
  const auto* target_space = spaces->Find(target);
  if (!target_space) {
    return std::nullopt;
  }
  const auto* active_space = spaces->Find(spaces->active());
  const std::string source_container =
      active_space ? active_space->container : std::string();
  return ResolvedRoute{
      target_space->id,
      target_space->container,
      ShouldUseRouteContainer(explicit_container, source_container,
                              from_external),
  };
}

}  // namespace open_desktop::space_routing
