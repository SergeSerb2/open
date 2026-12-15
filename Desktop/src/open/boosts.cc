// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/boosts/nsZenBoostsStyle.cpp (commit a9b6d24f)
//   src/zen/boosts/ZenBoostsManager.sys.mjs (commit a9b6d24f)

#include "open/boosts.h"

#include <algorithm>
#include <utility>

#include "base/barrier_closure.h"
#include "base/functional/bind.h"
#include "base/json/string_escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/re2/src/re2/re2.h"
#include "url/gurl.h"

namespace open_desktop::boosts {
namespace {

constexpr std::string_view kFocusRules = R"CSS( {
  width: fit-content !important;
  max-width: 70vw !important;
  width: 100% !important;

  html:has(&) {
    overflow: auto !important;
    height: auto !important;

    body {
      display: flex !important;
      flex-direction: column !important;
      align-items: safe center !important;
      justify-content: safe center !important;
      box-sizing: border-box !important;
      min-height: 100vh !important;
      height: auto !important;
      overflow: visible !important;
      margin: 0 !important;
      padding: 48px 0 !important;
    }
  }

  html:has(&) body *:has(&) {
    display: contents !important;
  }

  html:has(&) body *:not(&, & *, :has(&)) {
    display: none !important;
  }
}

)CSS";

struct DomainStore {
  std::string active_id;
  std::vector<BoostEntry> entries;
};

base::ListValue ToStringList(const std::vector<std::string>& items) {
  base::ListValue list;
  for (const auto& item : items) {
    list.Append(item);
  }
  return list;
}

std::vector<std::string> FromStringList(const base::ListValue* list) {
  std::vector<std::string> items;
  if (!list) {
    return items;
  }
  for (const auto& value : *list) {
    if (value.is_string()) {
      items.push_back(value.GetString());
    }
  }
  return items;
}

base::DictValue SerializeBoost(const BoostEntry& entry) {
  return base::DictValue()
      .Set("id", entry.id)
      .Set("name", entry.name)
      .Set("custom_css", entry.custom_css)
      .Set("zap_selectors", ToStringList(entry.zap_selectors))
      .Set("focus_selectors", ToStringList(entry.focus_selectors))
      .Set("font_family", entry.font_family)
      .Set("text_case_override", entry.text_case_override)
      .Set("size_override", entry.size_override)
      .Set("enable_color_boost", entry.enable_color_boost)
      .Set("smart_invert", entry.smart_invert)
      .Set("auto_theme", entry.auto_theme)
      .Set("change_was_made", entry.change_was_made);
}

std::optional<BoostEntry> DeserializeBoost(const std::string& domain,
                                           const base::DictValue& dict) {
  const auto* id = dict.FindString("id");
  if (!id || id->empty()) {
    return std::nullopt;
  }
  BoostEntry entry;
  entry.id = *id;
  entry.domain = domain;
  if (const auto* name = dict.FindString("name")) {
    entry.name = *name;
  }
  if (const auto* css = dict.FindString("custom_css")) {
    entry.custom_css = *css;
  }
  entry.zap_selectors = FromStringList(dict.FindList("zap_selectors"));
  entry.focus_selectors = FromStringList(dict.FindList("focus_selectors"));
  if (const auto* font = dict.FindString("font_family")) {
    entry.font_family = *font;
  }
  if (const auto* text_case = dict.FindString("text_case_override")) {
    entry.text_case_override = *text_case;
  }
  entry.size_override = dict.FindDouble("size_override").value_or(1.0);
  entry.enable_color_boost =
      dict.FindBool("enable_color_boost").value_or(false);
  entry.smart_invert = dict.FindBool("smart_invert").value_or(false);
  entry.auto_theme = dict.FindBool("auto_theme").value_or(false);
  entry.change_was_made = dict.FindBool("change_was_made").value_or(false);
  return entry;
}

DomainStore LoadDomainStore(Profile* profile, const std::string& domain) {
  DomainStore store;
  const auto* domain_dict =
      profile->GetPrefs()->GetDict(kBoostsDataPref).FindDict(domain);
  if (!domain_dict) {
    return store;
  }
  if (const auto* active = domain_dict->FindString("active_id")) {
    store.active_id = *active;
  }
  if (const auto* list = domain_dict->FindList("boosts")) {
    for (const auto& value : *list) {
      if (const auto* dict = value.GetIfDict()) {
        if (auto parsed = DeserializeBoost(domain, *dict)) {
          store.entries.push_back(std::move(*parsed));
        }
      }
    }
  }
  return store;
}

void SaveDomainStore(Profile* profile,
                     const std::string& domain,
                     const DomainStore& store) {
  base::ListValue list;
  for (const auto& entry : store.entries) {
    list.Append(SerializeBoost(entry));
  }
  auto* prefs = profile->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, kBoostsDataPref);
    update->Set(domain, base::DictValue()
                            .Set("active_id", store.active_id)
                            .Set("boosts", std::move(list)));
  }
  prefs->CommitPendingWrite();
}

std::string StripAtImports(std::string_view css) {
  std::string out(css);
  re2::RE2::Options opts;
  opts.set_case_sensitive(false);
  re2::RE2 re_import(R"(@import\b[^;{]*;?)", opts);
  re2::RE2::GlobalReplace(&out, re_import, " ");
  return out;
}

std::optional<BoostEntry> FindActiveBoost(Profile* profile,
                                          std::string_view raw_domain) {
  if (!IsEnabled(profile)) {
    return std::nullopt;
  }
  const std::string domain = NormalizeDomain(raw_domain);
  if (domain.empty()) {
    return std::nullopt;
  }
  const auto store = LoadDomainStore(profile, domain);
  if (store.active_id.empty()) {
    return std::nullopt;
  }
  for (const auto& entry : store.entries) {
    if (entry.id == store.active_id && entry.change_was_made) {
      return entry;
    }
  }
  return std::nullopt;
}

}  // namespace

bool IsEnabled(Profile* profile) {
  return profile->GetPrefs()->GetBoolean(kBoostsEnabledPref);
}

bool HasActiveBoostForDomain(Profile* profile, std::string_view domain) {
  return FindActiveBoost(profile, domain).has_value();
}

std::string NormalizeDomain(std::string_view domain) {
  std::string out =
      base::ToLowerASCII(base::TrimWhitespaceASCII(domain, base::TRIM_ALL));
  // Strip any port suffix if present.
  const size_t colon = out.find(':');
  if (colon != std::string::npos) {
    out.resize(colon);
  }
  return out;
}

std::string SanitizeSharedCSS(std::string_view css) {
  std::string out;
  out.reserve(css.size());
  for (char c : css) {
    if (c != '\\') {
      out.push_back(c);
    }
  }
  re2::RE2::Options opts;
  opts.set_case_sensitive(false);
  re2::RE2 re_import(R"(@import\b[^;{]*;?)", opts);
  re2::RE2::GlobalReplace(&out, re_import, " ");
  re2::RE2 re_url(R"(\b(?:url|src|image-set|image)\s*\([^)]*\)?)", opts);
  re2::RE2::GlobalReplace(&out, re_url, "none");
  return out;
}

bool IsSafeSharedSelector(std::string_view selector) {
  std::string_view trimmed = base::TrimWhitespaceASCII(selector, base::TRIM_ALL);
  return !trimmed.empty() && trimmed.find('{') == std::string_view::npos &&
         trimmed.find('}') == std::string_view::npos;
}

SanitizedSharedBoost ImportShared(
    std::string_view domain,
    std::string_view custom_css,
    const std::vector<std::string>& zap_selectors) {
  SanitizedSharedBoost result;
  result.sanitized_css = SanitizeSharedCSS(custom_css);
  for (const auto& sel : zap_selectors) {
    if (IsSafeSharedSelector(sel)) {
      result.zap_selectors.push_back(sel);
    }
  }
  return result;
}

MutationResult Create(Profile* profile, const CreateParams& params) {
  const std::string domain = NormalizeDomain(params.domain);
  auto store = LoadDomainStore(profile, domain);
  BoostEntry entry;
  entry.id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  entry.domain = domain;
  if (params.name.has_value()) {
    entry.name = *params.name;
  }
  if (params.custom_css.has_value()) {
    entry.custom_css = *params.custom_css;
  }
  if (params.enable_color_boost.has_value()) {
    entry.enable_color_boost = *params.enable_color_boost;
  }
  if (params.smart_invert.has_value()) {
    entry.smart_invert = *params.smart_invert;
  }
  if (params.zap_selectors.has_value()) {
    entry.zap_selectors = *params.zap_selectors;
  }
  entry.change_was_made = true;
  const std::string created_id = entry.id;
  store.entries.push_back(std::move(entry));
  if (params.active) {
    store.active_id = created_id;
  }
  SaveDomainStore(profile, domain, store);
  return {created_id, domain, store.active_id == created_id};
}

std::optional<MutationResult> Update(Profile* profile,
                                     const UpdateParams& params) {
  const std::string domain = NormalizeDomain(params.domain);
  auto store = LoadDomainStore(profile, domain);
  auto it = std::ranges::find(store.entries, params.id, &BoostEntry::id);
  if (it == store.entries.end()) {
    return std::nullopt;
  }
  if (params.custom_css.has_value()) {
    it->custom_css = *params.custom_css;
  }
  if (params.enable_color_boost.has_value()) {
    it->enable_color_boost = *params.enable_color_boost;
  }
  if (params.smart_invert.has_value()) {
    it->smart_invert = *params.smart_invert;
  }
  if (params.zap_selectors.has_value()) {
    it->zap_selectors = *params.zap_selectors;
  }
  it->change_was_made = true;
  if (params.active.has_value()) {
    if (*params.active) {
      store.active_id = it->id;
    } else if (store.active_id == it->id) {
      store.active_id.clear();
    }
  }
  SaveDomainStore(profile, domain, store);
  return MutationResult{it->id, domain, store.active_id == it->id};
}

base::DictValue GetState(Profile* profile, std::string_view raw_domain) {
  const std::string domain = NormalizeDomain(raw_domain);
  const auto store = LoadDomainStore(profile, domain);
  base::ListValue list;
  for (const auto& entry : store.entries) {
    list.Append(base::DictValue()
                    .Set("id", entry.id)
                    .Set("name", entry.name)
                    .Set("active", !store.active_id.empty() &&
                                       entry.id == store.active_id)
                    .Set("custom_css", entry.custom_css)
                    .Set("zap_selectors", ToStringList(entry.zap_selectors)));
  }
  return base::DictValue()
      .Set("enabled", IsEnabled(profile))
      .Set("active_id", store.active_id.empty() ? base::Value()
                                                : base::Value(store.active_id))
      .Set("boosts", std::move(list));
}

std::string BuildBoostCSS(const BoostEntry& boost) {
  std::string css;
  if (!boost.zap_selectors.empty()) {
    css.append("/* Open-Zaps */\n");
    for (const auto& selector : boost.zap_selectors) {
      css.append(selector);
      css.append(":not([open-zap-unhide]){ display: none !important; }\n");
    }
    css.push_back('\n');
  }
  if (!boost.focus_selectors.empty()) {
    css.append("/* Open-Focus */\n:is(");
    for (size_t i = 0; i < boost.focus_selectors.size(); ++i) {
      if (i > 0) {
        css.append(", ");
      }
      css.append(boost.focus_selectors[i]);
    }
    css.push_back(')');
    css.append(kFocusRules);
  }
  const bool has_font = !boost.font_family.empty();
  const bool has_case =
      !boost.text_case_override.empty() && boost.text_case_override != "none";
  if (has_font || has_case) {
    css.append(
        "/* Text Format */\n"
        "body *:not(.google-symbols, gf-load-icon-font, mat-icon, "
        ".google-material-icons) {\n");
    if (has_font) {
      css.append("font-family: ");
      css.append(boost.font_family);
      css.append(" !important;\n");
    }
    if (has_case) {
      css.append("text-transform: ");
      css.append(boost.text_case_override);
      css.append(" !important;\n");
    }
    css.append("}\n");
  }
  if (boost.smart_invert) {
    css.append(
        "/* Smart Invert */\n"
        "html { filter: invert(1) hue-rotate(180deg); }\n"
        "img, video, picture { filter: invert(1) hue-rotate(180deg); }\n");
  }
  if (!base::TrimWhitespaceASCII(boost.custom_css, base::TRIM_ALL).empty()) {
    css.append("/* USER CSS */\n");
    css.append(StripAtImports(boost.custom_css));
    css.push_back('\n');
  }
  return css;
}

void ApplyToWebContents(content::WebContents* contents,
                        base::OnceClosure done) {
  if (!contents || !contents->GetPrimaryMainFrame() ||
      !contents->GetPrimaryMainFrame()->IsRenderFrameLive()) {
    if (done) {
      std::move(done).Run();
    }
    return;
  }
  auto* profile = Profile::FromBrowserContext(contents->GetBrowserContext());
  const GURL& url = contents->GetLastCommittedURL();
  std::string css;
  if (url.SchemeIsHTTPOrHTTPS()) {
    if (auto boost = FindActiveBoost(profile, url.host())) {
      css = BuildBoostCSS(*boost);
    }
  }
  std::string script = base::StrCat(
      {"(() => { const css = ", base::GetQuotedJSONString(css),
       "; let sheet = globalThis.__openBoostSheet; "
       "if (!css) { "
       "  if (sheet) { "
       "    document.adoptedStyleSheets = "
       "      document.adoptedStyleSheets.filter(s => s !== sheet); "
       "    sheet.replaceSync(''); "
       "  } "
       "  return true; "
       "} "
       "if (!sheet) { "
       "  sheet = new CSSStyleSheet(); "
       "  globalThis.__openBoostSheet = sheet; "
       "} "
       "sheet.replaceSync(css); "
       "if (!document.adoptedStyleSheets.includes(sheet)) { "
       "  document.adoptedStyleSheets = [...document.adoptedStyleSheets, sheet]; "
       "} "
       "return true; "
       "})()"});
  auto callback = done ? base::BindOnce(
                             [](base::OnceClosure cb, base::Value) {
                               std::move(cb).Run();
                             },
                             std::move(done))
                       : content::RenderFrameHost::JavaScriptResultCallback();
  contents->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      base::UTF8ToUTF16(script), std::move(callback),
      ISOLATED_WORLD_ID_OPEN_BOOSTS);
}

void ApplyToProfileTabs(Profile* profile,
                        std::optional<std::string> domain_filter,
                        base::OnceClosure done) {
  std::string normalized_filter;
  if (domain_filter.has_value()) {
    normalized_filter = NormalizeDomain(*domain_filter);
  }
  std::vector<content::WebContents*> targets;
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetProfile() != profile) {
      continue;
    }
    for (auto* tab : *window->GetTabStripModel()) {
      auto* contents = tab->GetContents();
      if (!contents || !contents->GetPrimaryMainFrame()->IsRenderFrameLive()) {
        continue;
      }
      if (domain_filter.has_value()) {
        const GURL& url = contents->GetLastCommittedURL();
        if (!url.SchemeIsHTTPOrHTTPS() ||
            NormalizeDomain(url.host()) != normalized_filter) {
          continue;
        }
      }
      targets.push_back(contents);
    }
  }
  if (targets.empty()) {
    if (done) {
      std::move(done).Run();
    }
    return;
  }
  auto barrier = done ? base::BarrierClosure(targets.size(), std::move(done))
                      : base::RepeatingClosure();
  for (auto* contents : targets) {
    ApplyToWebContents(contents, barrier);
  }
}

}  // namespace open_desktop::boosts
