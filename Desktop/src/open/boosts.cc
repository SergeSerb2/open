// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/boosts/nsZenBoostsStyle.cpp (commit a9b6d24f)
//   src/zen/boosts/ZenBoostsManager.sys.mjs (commit a9b6d24f)

#include "open/boosts.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/barrier_closure.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/base/ip_address.h"
#include "open/tab_data.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/re2/src/re2/re2.h"
#include "ui/gfx/color_conversions.h"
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
      .Set("dot_distance", entry.dot_distance)
      .Set("dot_angle_deg", entry.dot_angle_deg)
      .Set("secondary_dot_angle_deg_delta", entry.secondary_dot_angle_deg_delta)
      .Set("brightness", entry.brightness)
      .Set("saturation", entry.saturation)
      .Set("contrast", entry.contrast)
      .Set("enable_color_boost", entry.enable_color_boost)
      .Set("smart_invert", entry.smart_invert)
      .Set("auto_theme", entry.auto_theme)
      .Set("change_was_made", entry.change_was_made);
}

void ApplyChanges(BoostEntry& entry, const StyleChanges& changes) {
  if (changes.custom_css)
    entry.custom_css = *changes.custom_css;
  if (changes.font_family)
    entry.font_family = *changes.font_family;
  if (changes.text_case_override)
    entry.text_case_override = *changes.text_case_override;
  if (changes.size_override)
    entry.size_override = *changes.size_override;
  if (changes.enable_color_boost)
    entry.enable_color_boost = *changes.enable_color_boost;
  if (changes.smart_invert)
    entry.smart_invert = *changes.smart_invert;
  if (changes.auto_theme)
    entry.auto_theme = *changes.auto_theme;
  if (changes.zap_selectors)
    entry.zap_selectors = *changes.zap_selectors;
  if (changes.focus_selectors)
    entry.focus_selectors = *changes.focus_selectors;
  if (changes.dot_distance)
    entry.dot_distance = *changes.dot_distance;
  if (changes.dot_angle_deg)
    entry.dot_angle_deg = *changes.dot_angle_deg;
  if (changes.secondary_dot_angle_deg_delta)
    entry.secondary_dot_angle_deg_delta =
        *changes.secondary_dot_angle_deg_delta;
  if (changes.brightness)
    entry.brightness = *changes.brightness;
  if (changes.saturation)
    entry.saturation = *changes.saturation;
  if (changes.contrast)
    entry.contrast = *changes.contrast;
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
  // Restored boosts go through the same validation as live edits. This
  // also accepts slider values saved as strings by older editors.
  StyleChanges changes;
  if (!ReadStyleChanges(dict, changes)) {
    LOG(ERROR) << "Invalid stored boost style for " << domain;
    return std::nullopt;
  }
  ApplyChanges(entry, changes);
  entry.change_was_made = dict.FindBool("change_was_made").value_or(false);
  return entry;
}

DomainStore LoadDomainStoreFromDict(const base::DictValue& all,
                                    const std::string& domain) {
  DomainStore store;
  const auto* domain_dict = all.FindDict(domain);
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

DomainStore LoadDomainStore(Profile* profile, const std::string& domain) {
  return LoadDomainStoreFromDict(profile->GetPrefs()->GetDict(kBoostsDataPref),
                                 domain);
}

void SaveDomainStore(Profile* profile,
                     const std::string& domain,
                     const DomainStore& store) {
  auto* prefs = profile->GetPrefs();
  {
    ScopedDictPrefUpdate update(prefs, kBoostsDataPref);
    if (store.entries.empty()) {
      update->Remove(domain);
    } else {
      base::ListValue list;
      for (const auto& entry : store.entries) {
        list.Append(SerializeBoost(entry));
      }
      update->Set(domain, base::DictValue()
                              .Set("active_id", store.active_id)
                              .Set("boosts", std::move(list)));
    }
  }
  prefs->CommitPendingWrite();
}

bool SafeFont(std::string_view font) {
  return font.find_first_of("{};@/\\\"'()") == std::string_view::npos &&
         !std::ranges::any_of(font, [](unsigned char c) { return c < 32; });
}

bool SafeTextCase(std::string_view value) {
  return value == "none" || value == "uppercase" || value == "lowercase" ||
         value == "capitalize";
}

class DocumentBoost : public content::DocumentUserData<DocumentBoost> {
 public:
  explicit DocumentBoost(content::RenderFrameHost* frame)
      : DocumentUserData(frame) {
    frame->GetRemoteAssociatedInterfaces()->GetInterface(&remote);
    // A renderer crash can leave the browser-side document alive. Drop its
    // outstanding callbacks now, so each wrapped completion runs exactly once.
    remote.reset_on_disconnect();
  }
  ~DocumentBoost() override {
    // HostZoomMap keys temporary levels by frame, not document. A live
    // frame reused by another document won't run RenderFrameDeleted.
    auto& frame = render_frame_host();
    if (zoomed && frame.IsRenderFrameLive()) {
      content::HostZoomMap::Get(frame.GetSiteInstance())
          ->ClearTemporaryZoomLevel(frame.GetGlobalId());
    }
  }
  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> remote;
  bool zoomed = false;
  DOCUMENT_USER_DATA_KEY_DECL();
};

DOCUMENT_USER_DATA_KEY_IMPL(DocumentBoost);

float ThemeHue(content::WebContents* contents) {
  auto* tab = tabs::TabInterface::GetFromContents(contents);
  auto& spaces = WindowSpaces::From(tab->GetBrowserWindowInterface());
  const auto* active = spaces.Find(spaces.active());
  CHECK(active);
  // nsZenBoostsBackend.cpp uses hue zero before a Space has an accent.
  if (active->theme_json.empty())
    return 0;
  auto theme =
      base::JSONReader::ReadDict(active->theme_json, base::JSON_PARSE_RFC);
  const auto* colors = theme ? theme->FindList("gradientColors") : nullptr;
  if (colors) {
    for (const auto& color : *colors) {
      if (!color.is_dict() ||
          !color.GetDict().FindBool("isPrimary").value_or(false))
        continue;
      const auto* rgb = color.GetDict().FindList("c");
      if (rgb && rgb->size() == 3 &&
          std::ranges::all_of(*rgb, [](const auto& c) {
            return c.is_int() || c.is_double();
          })) {
        return std::get<0>(gfx::SRGBToHSL((*rgb)[0].GetDouble() / 255.,
                                          (*rgb)[1].GetDouble() / 255.,
                                          (*rgb)[2].GetDouble() / 255.));
      }
    }
  }
  LOG(ERROR) << "Space theme has no primary gradient color";
  return 0;
}

std::optional<BoostEntry> FindActiveBoost(Profile* profile,
                                          std::string_view raw_domain) {
  if (!IsEnabled(profile)) {
    return std::nullopt;
  }
  const auto& all = profile->GetPrefs()->GetDict(kBoostsDataPref);
  if (all.empty()) {
    return std::nullopt;
  }
  const std::string domain = NormalizeDomain(raw_domain);
  if (domain.empty()) {
    return std::nullopt;
  }
  const auto store = LoadDomainStoreFromDict(all, domain);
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
  if (out.empty() || out.find_first_of("/?#@\\") != std::string::npos)
    return {};
  if (out.front() != '[' && std::ranges::count(out, ':') > 1)
    out = "[" + out + "]";
  GURL parsed("http://" + out);
  return parsed.is_valid() ? std::string(parsed.host()) : std::string();
}

std::string SanitizeSharedCSS(std::string_view css) {
  std::string out;
  out.reserve(css.size());
  for (char c : css) {
    if (c != '\\') {
      out.push_back(c);
    }
  }
  static const base::NoDestructor<re2::RE2> comments(R"(/\*(?s:.*?)\*/)");
  static const base::NoDestructor<re2::RE2> imports(R"((?i)@import\b[^;{]*;?)");
  static const base::NoDestructor<re2::RE2> loaders(
      R"((?i)(?:url|src|(?:-webkit-)?image-set|image|cross-fade|paint)\s*\([^)]*\)?)");
  re2::RE2::GlobalReplace(&out, *comments, " ");
  re2::RE2::GlobalReplace(&out, *imports, " ");
  re2::RE2::GlobalReplace(&out, *loaders, "none");
  return out;
}

bool IsSafeSharedSelector(std::string_view selector) {
  if (selector.size() > 4096)
    return false;
  std::string_view trimmed = base::TrimWhitespaceASCII(selector, base::TRIM_ALL);
  if (trimmed.empty() ||
      trimmed.find_first_of("{};@/\\") != std::string_view::npos)
    return false;
  // Each entry is interpolated into :is(...) or suffixed with :not(...).
  // Only a nested selector list may contain commas. Reject CSS escapes and
  // comments above so they cannot change how the delimiters are tokenized.
  std::string closers;
  char quote = 0;
  for (char c : trimmed) {
    if (c == '\0')
      return false;
    if (quote) {
      if (c == '\n' || c == '\r' || c == '\f')
        return false;
      if (c == quote)
        quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '(' || c == '[') {
      closers.push_back(c == '(' ? ')' : ']');
    } else if (c == ')' || c == ']') {
      if (closers.empty() || closers.back() != c)
        return false;
      closers.pop_back();
    } else if (c == ',' && closers.empty()) {
      return false;
    }
  }
  return !quote && closers.empty();
}

bool ReadStyleChanges(const base::DictValue& args, StyleChanges& changes) {
  for (const char* key : {"custom_css", "font_family", "text_case_override"}) {
    if (args.contains(key) && !args.FindString(key))
      return false;
  }
  for (const char* key : {"enable_color_boost", "smart_invert", "auto_theme"}) {
    if (args.contains(key) && !args.FindBool(key).has_value())
      return false;
  }
  if (auto* css = args.FindString("custom_css"))
    changes.custom_css = SanitizeSharedCSS(*css);
  if (auto* font = args.FindString("font_family")) {
    if (!SafeFont(*font))
      return false;
    changes.font_family = *font;
  }
  if (auto* text = args.FindString("text_case_override")) {
    if (!SafeTextCase(*text))
      return false;
    changes.text_case_override = *text;
  }
  changes.enable_color_boost = args.FindBool("enable_color_boost");
  changes.smart_invert = args.FindBool("smart_invert");
  changes.auto_theme = args.FindBool("auto_theme");
  auto number = [&](const char* name, std::optional<double>& dest, double min,
                    double max) {
    if (!args.contains(name))
      return true;
    dest = args.FindDouble(name);
    if (auto* text = args.FindString(name)) {
      double parsed;
      if (!base::StringToDouble(*text, &parsed))
        return false;
      dest = parsed;
    }
    return dest && std::isfinite(*dest) && *dest >= min && *dest <= max;
  };
  auto selectors = [&](const char* name, auto& dest) {
    if (args.contains(name) && !args.FindList(name))
      return false;
    if (const auto* list = args.FindList(name)) {
      dest.emplace();
      for (const auto& v : *list) {
        if (!v.is_string() || !IsSafeSharedSelector(v.GetString()))
          return false;
        dest->push_back(v.GetString());
      }
    }
    return true;
  };
  return selectors("zap_selectors", changes.zap_selectors) &&
         selectors("focus_selectors", changes.focus_selectors) &&
         number("size_override", changes.size_override, .9, 1.5) &&
         (!changes.size_override || *changes.size_override == .9 ||
          *changes.size_override == 1 || *changes.size_override == 1.1 ||
          *changes.size_override == 1.25 || *changes.size_override == 1.5) &&
         number("dot_distance", changes.dot_distance, 0, 1) &&
         number("dot_angle_deg", changes.dot_angle_deg, 0, 360) &&
         number("secondary_dot_angle_deg_delta",
                changes.secondary_dot_angle_deg_delta, -360, 360) &&
         number("brightness", changes.brightness, 0, 1) &&
         number("saturation", changes.saturation, 0, 1) &&
         number("contrast", changes.contrast, 0, 1);
}

std::optional<SanitizedSharedBoost> ImportShared(
    std::string_view domain,
    std::string_view custom_css,
    const std::vector<std::string>& zap_selectors) {
  if (domain.empty() || domain.size() > 253)
    return std::nullopt;
  net::IPAddress address;
  if (!net::ParseURLHostnameToAddress(domain, &address)) {
    const GURL parsed("http://" + std::string(domain));
    if (!parsed.is_valid() || parsed.host() != base::ToLowerASCII(domain))
      return std::nullopt;
    for (auto label : base::SplitStringPiece(domain, ".", base::KEEP_WHITESPACE,
                                             base::SPLIT_WANT_ALL)) {
      if (label.empty() || label.size() > 63 || label.front() == '-' ||
          label.back() == '-' || !std::ranges::all_of(label, [](char c) {
            return base::IsAsciiAlphaNumeric(c) || c == '-';
          })) {
        return std::nullopt;
      }
    }
  }
  SanitizedSharedBoost result;
  result.sanitized_css = SanitizeSharedCSS(custom_css);
  for (const auto& sel : zap_selectors) {
    if (!IsSafeSharedSelector(sel))
      return std::nullopt;
    result.zap_selectors.push_back(sel);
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
  ApplyChanges(entry, params);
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
  ApplyChanges(*it, params);
  if (params.name)
    it->name = *params.name;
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

base::DictValue EditorDefaults() {
  return SerializeBoost(BoostEntry());
}

bool Remove(Profile* profile,
            const std::string& domain,
            const std::string& id) {
  auto store = LoadDomainStore(profile, domain);
  auto it = std::ranges::find(store.entries, id, &BoostEntry::id);
  if (it == store.entries.end())
    return false;
  store.entries.erase(it);
  if (store.active_id == id)
    store.active_id.clear();
  SaveDomainStore(profile, domain, store);
  return true;
}

base::DictValue GetState(Profile* profile, std::string_view raw_domain) {
  const std::string domain = NormalizeDomain(raw_domain);
  const auto store = LoadDomainStore(profile, domain);
  base::ListValue list;
  for (const auto& entry : store.entries) {
    list.Append(
        SerializeBoost(entry).Set("active", entry.id == store.active_id));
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
      if (!IsSafeSharedSelector(selector))
        continue;
      css.append(selector);
      css.append(":not([open-zap-unhide]){ display: none !important; }\n");
    }
    css.push_back('\n');
  }
  if (!boost.focus_selectors.empty() &&
      std::ranges::all_of(boost.focus_selectors, IsSafeSharedSelector)) {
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
  const bool has_font =
      !boost.font_family.empty() && SafeFont(boost.font_family);
  const bool has_case = SafeTextCase(boost.text_case_override) &&
                        boost.text_case_override != "none";
  if (has_font || has_case) {
    css.append(
        "/* Text Format */\n"
        "body *:not(.google-symbols, gf-load-icon-font, mat-icon, "
        ".google-material-icons) {\n");
    if (has_font) {
      // Generic families are CSS keywords. Quoting one requests a face
      // literally named "serif" or "system-ui" and loses the user's choice.
      static constexpr std::string_view generic[] = {"system-ui", "sans-serif",
                                                     "serif",     "monospace",
                                                     "cursive",   "fantasy"};
      const bool keyword = std::ranges::contains(generic, boost.font_family);
      css.append(keyword ? "font-family: " : "font-family: \"");
      css.append(boost.font_family);
      css.append(keyword ? " !important;\n" : "\" !important;\n");
    }
    if (has_case) {
      css.append("text-transform: ");
      css.append(boost.text_case_override);
      css.append(" !important;\n");
    }
    css.append("}\n");
  }
  if (!base::TrimWhitespaceASCII(boost.custom_css, base::TRIM_ALL).empty()) {
    css.append("/* USER CSS */\n");
    css.append(boost.custom_css);
    css.push_back('\n');
  }
  return css;
}

namespace {

void ApplyToDocument(content::WebContents* contents,
                     content::RenderFrameHost* frame,
                     const BoostEntry* boost,
                     base::OnceClosure done) {
  base::ScopedClosureRunner completion(std::move(done));
  const bool main = frame == contents->GetPrimaryMainFrame();
  if (!main && boost && !boost->enable_color_boost && !boost->smart_invert)
    boost = nullptr;
  if (!boost && !DocumentBoost::GetForCurrentDocument(frame))
    return;
  auto* state = DocumentBoost::GetOrCreateForCurrentDocument(frame);
  if (!state->remote)
    return;
  if (main) {
    auto* zoom = content::HostZoomMap::GetForWebContents(contents);
    if (boost && boost->size_override != 1) {
      zoom->SetTemporaryZoomLevel(
          frame->GetGlobalId(),
          blink::ZoomFactorToZoomLevel(boost->size_override));
      state->zoomed = true;
    } else if (state->zoomed) {
      zoom->ClearTemporaryZoomLevel(frame->GetGlobalId());
      state->zoomed = false;
    }
  }
  const bool tint = boost && boost->enable_color_boost;
  const float hue = tint && boost->auto_theme ? ThemeHue(contents)
                    : tint                    ? boost->dot_angle_deg
                                              : 0;
  auto callback = completion.Release();
  if (!callback)
    callback = base::DoNothing();
  state->remote->ApplyOpenBoost(
      frame->GetDocumentToken(),
      main && boost ? BuildBoostCSS(*boost) : std::string(), hue,
      tint ? boost->secondary_dot_angle_deg_delta : 0,
      tint ? boost->brightness : 0, tint ? boost->saturation : 0,
      tint ? boost->contrast : 1, boost && boost->smart_invert,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback)));
}

std::optional<BoostEntry> TopBoost(content::WebContents* contents) {
  const GURL& url = contents->GetLastCommittedURL();
  if (!url.SchemeIsHTTPOrHTTPS())
    return std::nullopt;
  return FindActiveBoost(
      Profile::FromBrowserContext(contents->GetBrowserContext()), url.host());
}

}  // namespace

void ApplyToSubframe(content::RenderFrameHost* frame) {
  auto* contents = content::WebContents::FromRenderFrameHost(frame);
  auto boost = TopBoost(contents);
  if (boost && (boost->enable_color_boost || boost->smart_invert))
    ApplyToDocument(contents, frame, &*boost, {});
}

void ApplyToWebContents(content::WebContents* contents,
                        base::OnceClosure done) {
  base::ScopedClosureRunner completion(std::move(done));
  auto* main = contents->GetPrimaryMainFrame();
  if (!main->IsRenderFrameLive())
    return;
  auto boost = TopBoost(contents);
  if (!boost && !DocumentBoost::GetForCurrentDocument(main))
    return;
  std::vector<content::RenderFrameHost*> targets;
  main->ForEachRenderFrameHost([&](content::RenderFrameHost* frame) {
    if (frame->GetMainFrame() == main && frame->IsRenderFrameLive())
      targets.push_back(frame);
  });
  auto barrier =
      completion ? base::BarrierClosure(targets.size(), completion.Release())
                 : base::RepeatingClosure();
  for (auto* frame : targets)
    ApplyToDocument(contents, frame, boost ? &*boost : nullptr, barrier);
}

void ApplyAutoTheme(content::WebContents* contents) {
  if (!contents->GetLastCommittedURL().SchemeIsHTTPOrHTTPS())
    return;
  auto* profile = Profile::FromBrowserContext(contents->GetBrowserContext());
  auto boost = FindActiveBoost(profile, contents->GetLastCommittedURL().host());
  if (boost && boost->auto_theme && boost->enable_color_boost)
    ApplyToWebContents(contents);
}

std::vector<BoostSummary> ListAll(Profile* profile) {
  std::vector<BoostSummary> out;
  if (!profile) {
    return out;
  }
  const auto& all = profile->GetPrefs()->GetDict(kBoostsDataPref);
  for (const auto [domain, value] : all) {
    if (!value.is_dict()) {
      continue;
    }
    const auto store = LoadDomainStore(profile, domain);
    for (const auto& entry : store.entries) {
      if (!entry.change_was_made) {
        continue;
      }
      out.push_back(
          {entry.id, domain, entry.name, store.active_id == entry.id});
    }
  }
  std::sort(out.begin(), out.end(),
            [](const BoostSummary& a, const BoostSummary& b) {
              int cmp = base::CompareCaseInsensitiveASCII(a.name, b.name);
              if (cmp != 0)
                return cmp < 0;
              return base::CompareCaseInsensitiveASCII(a.domain, b.domain) < 0;
            });
  return out;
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
    if (window->GetProfile() != profile ||
        window->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
      continue;
    }
    for (auto* tab : *window->GetTabStripModel()) {
      auto* contents = tab->GetContents();
      if (!contents || !contents->GetLastCommittedURL().SchemeIsHTTPOrHTTPS() ||
          !contents->GetPrimaryMainFrame()->IsRenderFrameLive()) {
        continue;
      }
      if (domain_filter.has_value()) {
        const GURL& url = contents->GetLastCommittedURL();
        if (NormalizeDomain(url.host()) != normalized_filter) {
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
