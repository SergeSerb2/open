// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/live-folders/ZenLiveFoldersManager.sys.mjs (commit a9b6d24f)
//   src/zen/live-folders/providers/RssLiveFolder.sys.mjs (commit a9b6d24f)

#include "open/live_folders.h"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/task/bind_post_task.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/uuid.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sessions/content/content_serialized_navigation_builder.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/url_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "open/sidebar_store.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "services/data_decoder/public/cpp/data_decoder.h"
#include "services/data_decoder/public/cpp/safe_xml_parser.h"
#include "services/data_decoder/public/mojom/xml_parser.mojom.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/re2/src/re2/re2.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/origin.h"

namespace open_desktop::live_folders {

FolderMetadata::FolderMetadata() = default;
FolderMetadata::FolderMetadata(const FolderMetadata&) = default;
FolderMetadata::FolderMetadata(FolderMetadata&&) = default;
FolderMetadata& FolderMetadata::operator=(const FolderMetadata&) = default;
FolderMetadata& FolderMetadata::operator=(FolderMetadata&&) = default;
FolderMetadata::~FolderMetadata() = default;

namespace {

constexpr char kServiceKey[] = "open.live_folders.service";
constexpr size_t kMaxResponseBytes = 5 * 1024 * 1024;
constexpr size_t kMaxIconBytes = 64 * 1024;
constexpr int kDefaultMaxItems = 10;
constexpr int64_t kDefaultIntervalMs = 30 * 60 * 1000;

constexpr net::NetworkTrafficAnnotationTag kLiveFolderTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("open_live_folder_fetch", R"(
        semantics {
          sender: "Open Desktop Live Folders"
          description:
            "Fetches RSS or Atom feeds configured by the user as Live Folders."
          trigger:
            "User creates a Live Folder, manually refreshes it, or the "
            "periodic refresh interval elapses."
          data: "Feed URL and container cookies for the folder's Space."
          destination: OTHER
          destination_other: "User-configured feed URL."
          internal {
            contacts {
              owners: "//open/OWNERS"
            }
          }
          user_data {
            type: USER_CONTENT
          }
          last_reviewed: "2026-12-14"
        }
        policy {
          cookies_allowed: YES
          cookies_store: "Space container storage partition"
          setting: "Users can delete the Live Folder to stop fetching."
          policy_exception_justification: "Not enterprise managed."
        })");

struct FeedItem {
  std::string id;
  std::string title;
  std::string sublabel;
  GURL url;
};

struct FeedInfo {
  std::string title;
  std::string link;
  std::string icon_url;
};

struct LiveFolderEntry {
  std::string id;
  std::string type;
  std::string url;
  std::string icon_url;
  int max_items = kDefaultMaxItems;
  int64_t time_range_ms = 0;
  int64_t interval_ms = kDefaultIntervalMs;
  int64_t last_fetched_ms = 0;
  std::optional<std::string> last_error;
  std::unique_ptr<network::SimpleURLLoader> loader;
  std::unique_ptr<network::SimpleURLLoader> icon_loader;
  uint64_t fetch_generation = 0;
  uint64_t icon_generation = 0;
  // A fetch was due while the Space was locked, or no window showed the folder.
  bool fetch_waits = false;
  base::OneShotTimer timer;
  std::vector<base::OnceCallback<void(bool)>> pending_callbacks;
};

std::string LocalTagName(const std::string& tag) {
  const size_t colon = tag.rfind(':');
  return colon == std::string::npos ? tag : tag.substr(colon + 1);
}

std::string ExtractText(const base::Value& element) {
  std::string out;
  const auto* children = data_decoder::GetXmlElementChildren(element);
  if (!children) {
    return out;
  }
  for (const auto& child : *children) {
    if (!child.is_dict()) {
      continue;
    }
    if (data_decoder::IsXmlElementOfType(
            child, data_decoder::mojom::XmlParser::kTextNodeType) ||
        data_decoder::IsXmlElementOfType(
            child, data_decoder::mojom::XmlParser::kCDataNodeType)) {
      if (const auto* text = child.GetDict().FindString(
              data_decoder::mojom::XmlParser::kTextKey)) {
        out.append(*text);
      }
    }
  }
  base::TrimWhitespaceASCII(out, base::TRIM_ALL, &out);
  return out;
}

const base::Value* FindChildByLocalName(const base::Value& element,
                                        std::string_view local_name) {
  const auto* children = data_decoder::GetXmlElementChildren(element);
  if (!children) {
    return nullptr;
  }
  for (const auto& child : *children) {
    std::string tag;
    if (data_decoder::GetXmlElementTagName(child, &tag) &&
        LocalTagName(tag) == local_name) {
      return &child;
    }
  }
  return nullptr;
}

std::vector<const base::Value*> FindChildrenByLocalName(
    const base::Value& element,
    std::string_view local_name) {
  std::vector<const base::Value*> matches;
  const auto* children = data_decoder::GetXmlElementChildren(element);
  if (!children) {
    return matches;
  }
  for (const auto& child : *children) {
    std::string tag;
    if (data_decoder::GetXmlElementTagName(child, &tag) &&
        LocalTagName(tag) == local_name) {
      matches.push_back(&child);
    }
  }
  return matches;
}

bool IsAllowedIconMime(std::string_view mime) {
  return mime == "image/png" || mime == "image/x-icon" ||
         mime == "image/vnd.microsoft.icon" || mime == "image/jpeg" ||
         mime == "image/gif" || mime == "image/webp" || mime == "image/svg+xml";
}

bool IsGitHubType(std::string_view type) {
  return type == "github:pull-requests" || type == "github:issues";
}

bool IsOfflineNetError(int net_error) {
  return net_error == net::ERR_INTERNET_DISCONNECTED ||
         net_error == net::ERR_NETWORK_CHANGED ||
         net_error == net::ERR_NAME_NOT_RESOLVED ||
         net_error == net::ERR_CONNECTION_REFUSED ||
         net_error == net::ERR_CONNECTION_FAILED ||
         net_error == net::ERR_ADDRESS_UNREACHABLE ||
         net_error == net::ERR_TIMED_OUT ||
         net_error == net::ERR_CONNECTION_TIMED_OUT;
}

// The entity for "&" goes last, so that text that shows an entity stays text.
std::string UnescapeHtml(std::string text) {
  base::ReplaceSubstringsAfterOffset(&text, 0, "&lt;", "<");
  base::ReplaceSubstringsAfterOffset(&text, 0, "&gt;", ">");
  base::ReplaceSubstringsAfterOffset(&text, 0, "&quot;", "\"");
  base::ReplaceSubstringsAfterOffset(&text, 0, "&#39;", "'");
  base::ReplaceSubstringsAfterOffset(&text, 0, "&#x27;", "'");
  base::ReplaceSubstringsAfterOffset(&text, 0, "&amp;", "&");
  base::TrimWhitespaceASCII(text, base::TRIM_ALL, &text);
  return text;
}

// The text inside an element, without the tags in it.
std::string TextOfHtml(std::string html) {
  static const base::NoDestructor<re2::RE2> tag(
      R"RE(<(?:[^>"]|"[^"]*")*>)RE", re2::RE2::Latin1);
  re2::RE2::GlobalReplace(&html, *tag, "");
  return base::CollapseWhitespaceASCII(UnescapeHtml(std::move(html)), false);
}

std::string RepoFromGitHubUrl(const GURL& url) {
  std::string_view path = url.path();
  if (!path.empty() && path.front() == '/')
    path.remove_prefix(1);
  const size_t first = path.find('/');
  if (first == std::string_view::npos)
    return {};
  const size_t second = path.find('/', first + 1);
  if (second == std::string_view::npos)
    return {};
  return std::string(path.substr(0, second));
}

bool LooksLikeGitHubLoginPage(const std::string& html) {
  return html.contains("action=\"/session\"") ||
         html.contains("id=\"login_field\"") ||
         html.contains("name=\"login\"");
}

// The words must be near the start of the box: a page can hold other boxes.
bool SaysNoResults(std::string_view html) {
  static const base::NoDestructor<re2::RE2> box(
      R"RE((?i)\bclass="[^"]*blankslate[^"]*")RE", re2::RE2::Latin1);
  static const base::NoDestructor<re2::RE2> words(R"RE((?i)\bno results\b)RE",
                                                  re2::RE2::Latin1);
  while (re2::RE2::FindAndConsume(&html, *box)) {
    if (re2::RE2::PartialMatch(html.substr(0, 800), *words))
      return true;
  }
  return false;
}

// The results of a GitHub page. An empty list means that GitHub said there are
// none. Without a value we do not know the page, and nothing may close.
std::optional<std::vector<FeedItem>> ParseGitHubHtml(std::string html,
                                                     const GURL& base_url,
                                                     int max_items) {
  // Scripts and templates are not on the page, and can hold any markup.
  static const base::NoDestructor<re2::RE2> script(
      R"RE((?is)<script\b.*?</script>)RE", re2::RE2::Latin1);
  static const base::NoDestructor<re2::RE2> hidden(
      R"RE((?is)<template\b.*?</template>)RE", re2::RE2::Latin1);
  re2::RE2::GlobalReplace(&html, *script, "");
  re2::RE2::GlobalReplace(&html, *hidden, "");

  static const base::NoDestructor<re2::RE2> link(
      R"RE((?is)<a\b((?:[^>"]|"[^"]*")*)>(.*?)</a>)RE", re2::RE2::Latin1);
  static const base::NoDestructor<re2::RE2> title_link(
      R"RE((?i)(?:^|\s)(?:data-testid="issue-listitem-title-link"|id="issue_[^"]*"))RE",
      re2::RE2::Latin1);
  static const base::NoDestructor<re2::RE2> href(
      R"RE((?i)(?:^|\s)href="([^"]+)")RE", re2::RE2::Latin1);
  std::vector<FeedItem> items;
  base::flat_set<std::string> seen;
  std::string_view input(html);
  std::string attributes;
  std::string inner;
  while (static_cast<int>(items.size()) < max_items &&
         re2::RE2::FindAndConsume(&input, *link, &attributes, &inner)) {
    std::string raw_href;
    if (!re2::RE2::PartialMatch(attributes, *title_link) ||
        !re2::RE2::PartialMatch(attributes, *href, &raw_href)) {
      continue;
    }
    GURL resolved = base_url.Resolve(UnescapeHtml(std::move(raw_href)));
    if (!resolved.is_valid() || !resolved.SchemeIsHTTPOrHTTPS())
      continue;
    std::string id(resolved.path());
    if (!seen.insert(id).second)
      continue;
    std::string title = TextOfHtml(inner);
    if (title.empty())
      title = resolved.spec();
    std::string sublabel = RepoFromGitHubUrl(resolved);
    items.push_back({std::move(id), std::move(title), std::move(sublabel),
                     std::move(resolved)});
  }
  if (items.empty() && !SaysNoResults(html))
    return std::nullopt;
  return items;
}

// The same for GitHub's JSON answer.
std::optional<std::vector<FeedItem>> ParseGitHubJson(const base::Value& root,
                                                     const GURL& base_url,
                                                     int max_items) {
  const auto* dict = root.GetIfDict();
  if (!dict)
    return std::nullopt;
  const base::ListValue* results = nullptr;
  if (const auto* payload = dict->FindDict("payload")) {
    if (const auto* route =
            payload->FindDict("pullsDashboardSurfaceContentRoute")) {
      results = route->FindList("results");
    }
    if (!results)
      results = payload->FindList("results");
  }
  if (!results)
    results = dict->FindList("results");
  if (!results)
    results = dict->FindList("items");
  if (!results)
    return std::nullopt;

  std::vector<FeedItem> items;
  base::flat_set<std::string> seen;
  for (const auto& entry_val : *results) {
    if (static_cast<int>(items.size()) >= max_items)
      break;
    const auto* item = entry_val.GetIfDict();
    if (!item)
      continue;
    // The pull request dashboard calls it "permalink".
    const auto* raw_url = item->FindString("permalink");
    if (!raw_url)
      raw_url = item->FindString("url");
    if (!raw_url)
      raw_url = item->FindString("html_url");
    if (!raw_url)
      raw_url = item->FindString("path");
    if (!raw_url || raw_url->empty())
      continue;
    GURL resolved = base_url.Resolve(*raw_url);
    if (!resolved.is_valid() || !resolved.SchemeIsHTTPOrHTTPS())
      continue;
    std::string id;
    if (const auto* str_id = item->FindString("id")) {
      id = *str_id;
    } else if (auto num_id = item->FindInt("id")) {
      id = base::NumberToString(*num_id);
    } else if (auto number = item->FindInt("number")) {
      id = RepoFromGitHubUrl(resolved) + "#" + base::NumberToString(*number);
    }
    if (id.empty())
      id = std::string(resolved.path());
    if (!seen.insert(id).second)
      continue;
    std::string title;
    if (const auto* t = item->FindString("title")) {
      base::TrimWhitespaceASCII(*t, base::TRIM_ALL, &title);
    }
    if (title.empty())
      title = resolved.spec();
    std::string sublabel;
    if (const auto* repo = item->FindString("repo")) {
      sublabel = *repo;
    } else if (const auto* repo_dict = item->FindDict("repository")) {
      if (const auto* nwo = repo_dict->FindString("nameWithOwner"))
        sublabel = *nwo;
    }
    if (sublabel.empty())
      sublabel = RepoFromGitHubUrl(resolved);
    items.push_back({std::move(id), std::move(title), std::move(sublabel),
                     std::move(resolved)});
  }
  if (items.empty() && !results->empty())
    return std::nullopt;
  return items;
}

// False for a document that is not a feed, or whose items we cannot read.
bool ParseFeedXml(const base::Value& root,
                  int max_items,
                  int64_t time_range_ms,
                  std::vector<FeedItem>* out_items,
                  FeedInfo* out_info) {
  std::string raw_root;
  if (!data_decoder::GetXmlElementTagName(root, &raw_root)) {
    return false;
  }
  const std::string root_name = LocalTagName(raw_root);
  if (root_name != "rss" && root_name != "feed" && root_name != "RDF") {
    return false;
  }

  const bool is_atom = root_name == "feed";
  std::vector<const base::Value*> nodes;
  if (is_atom) {
    if (const auto* title_el = FindChildByLocalName(root, "title")) {
      out_info->title = ExtractText(*title_el);
    }
    for (const auto* link_el : FindChildrenByLocalName(root, "link")) {
      std::string href = data_decoder::GetXmlElementAttribute(*link_el, "href");
      base::TrimWhitespaceASCII(href, base::TRIM_ALL, &href);
      if (href.empty()) {
        continue;
      }
      const std::string rel =
          data_decoder::GetXmlElementAttribute(*link_el, "rel");
      if (out_info->link.empty() || rel == "alternate") {
        out_info->link = href;
        if (rel == "alternate") {
          break;
        }
      }
    }
    if (const auto* icon_el = FindChildByLocalName(root, "icon")) {
      out_info->icon_url = ExtractText(*icon_el);
    } else if (const auto* logo_el = FindChildByLocalName(root, "logo")) {
      out_info->icon_url = ExtractText(*logo_el);
    }
    nodes = FindChildrenByLocalName(root, "entry");
  } else if (root_name == "rss") {
    if (const auto* channel = FindChildByLocalName(root, "channel")) {
      if (const auto* title_el = FindChildByLocalName(*channel, "title")) {
        out_info->title = ExtractText(*title_el);
      }
      if (const auto* link_el = FindChildByLocalName(*channel, "link")) {
        out_info->link = ExtractText(*link_el);
      }
      if (const auto* image_el = FindChildByLocalName(*channel, "image")) {
        if (const auto* url_el = FindChildByLocalName(*image_el, "url")) {
          out_info->icon_url = ExtractText(*url_el);
        }
      }
      nodes = FindChildrenByLocalName(*channel, "item");
    } else {
      return false;
    }
  } else {
    if (const auto* channel = FindChildByLocalName(root, "channel")) {
      if (const auto* title_el = FindChildByLocalName(*channel, "title")) {
        out_info->title = ExtractText(*title_el);
      }
      if (const auto* link_el = FindChildByLocalName(*channel, "link")) {
        out_info->link = ExtractText(*link_el);
      }
    }
    if (const auto* image_el = FindChildByLocalName(root, "image")) {
      if (const auto* url_el = FindChildByLocalName(*image_el, "url")) {
        out_info->icon_url = ExtractText(*url_el);
      }
    }
    nodes = FindChildrenByLocalName(root, "item");
    // Other RDF documents have neither.
    if (nodes.empty() && !FindChildByLocalName(root, "channel")) {
      return false;
    }
  }

  const base::Time now = base::Time::Now();
  const base::Time cutoff = now - base::Milliseconds(time_range_ms);
  std::vector<std::pair<base::Time, FeedItem>> dated_items;
  bool readable = nodes.empty();

  for (const auto* node : nodes) {
    std::string title;
    if (const auto* title_el = FindChildByLocalName(*node, "title")) {
      title = ExtractText(*title_el);
    }

    std::string raw_url;
    if (is_atom) {
      for (const auto* link_el : FindChildrenByLocalName(*node, "link")) {
        std::string href =
            data_decoder::GetXmlElementAttribute(*link_el, "href");
        base::TrimWhitespaceASCII(href, base::TRIM_ALL, &href);
        if (!href.empty()) {
          raw_url = std::move(href);
          break;
        }
      }
    } else if (const auto* link_el = FindChildByLocalName(*node, "link")) {
      raw_url = ExtractText(*link_el);
    }

    std::string item_id;
    if (const auto* id_el =
            FindChildByLocalName(*node, is_atom ? "id" : "guid")) {
      item_id = ExtractText(*id_el);
    }
    if (item_id.empty()) {
      item_id = raw_url;
    }

    std::string date_str;
    if (const auto* date_el =
            FindChildByLocalName(*node, is_atom ? "updated" : "pubDate")) {
      date_str = ExtractText(*date_el);
    }
    if (date_str.empty() && !is_atom) {
      if (const auto* dc_date_el = FindChildByLocalName(*node, "date")) {
        date_str = ExtractText(*dc_date_el);
      }
    }

    std::string sublabel;
    if (const auto* author_el = FindChildByLocalName(*node, "author")) {
      if (const auto* name_el = FindChildByLocalName(*author_el, "name")) {
        sublabel = ExtractText(*name_el);
      } else {
        sublabel = ExtractText(*author_el);
      }
    } else if (const auto* creator_el =
                   FindChildByLocalName(*node, "creator")) {
      sublabel = ExtractText(*creator_el);
    }

    if (raw_url.empty() || date_str.empty()) {
      continue;
    }
    GURL parsed(raw_url);
    if (!parsed.is_valid() || !parsed.SchemeIsHTTPOrHTTPS()) {
      continue;
    }
    base::Time item_time;
    if (!base::Time::FromString(date_str.c_str(), &item_time)) {
      continue;
    }
    readable = true;
    if (time_range_ms > 0 && item_time < cutoff) {
      continue;
    }

    dated_items.emplace_back(
        item_time, FeedItem{std::move(item_id), std::move(title),
                            std::move(sublabel), std::move(parsed)});
  }

  std::stable_sort(dated_items.begin(), dated_items.end(),
                   [](const auto& a, const auto& b) {
                     return a.first > b.first;
                   });
  for (auto& [time, item] : dated_items) {
    if (static_cast<int>(out_items->size()) >= max_items) {
      break;
    }
    out_items->push_back(std::move(item));
  }
  return readable;
}

BrowserWindowInterface* FindWindowForFolder(Profile* profile,
                                            const std::string& folder_id) {
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
        window->GetProfile() != profile) {
      continue;
    }
    auto* spaces = WindowSpaces::MaybeFrom(window);
    if (spaces && !spaces->little() && !spaces->closing() &&
        spaces->FindFolder(folder_id)) {
      return window;
    }
  }
  return nullptr;
}

// A person looks at this tab, hears it, or has work in it. A refresh leaves it
// open, and a later one removes it.
bool InUse(Profile* profile, tabs::TabInterface* tab) {
  auto* contents = tab->GetContents();
  if (tab->IsSplit() || contents->IsCurrentlyAudible() ||
      contents->NeedToFireBeforeUnloadOrUnloadEvents()) {
    return true;
  }
  auto* peek = OpenTabData::From(tab).glance();
  for (auto* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetProfile() != profile || !WindowSpaces::MaybeFrom(window))
      continue;
    if (IsActiveInWindow(window, tab) ||
        (peek && IsActiveInWindow(window, peek))) {
      return true;
    }
  }
  return false;
}

class LiveFoldersService : public base::SupportsUserData::Data {
 public:
  explicit LiveFoldersService(Profile* profile) : profile_(profile) {
    pref_registrar_.Init(profile_->GetPrefs());
    pref_registrar_.Add(
        "open.integrations.github.enabled",
        base::BindRepeating(&LiveFoldersService::OnGitHubPrefChanged,
                            base::Unretained(this)));
    Load();
  }
  ~LiveFoldersService() override = default;

  static LiveFoldersService& From(Profile* profile) {
    auto* existing =
        static_cast<LiveFoldersService*>(profile->GetUserData(kServiceKey));
    if (!existing) {
      auto created = std::make_unique<LiveFoldersService>(profile);
      existing = created.get();
      profile->SetUserData(kServiceKey, std::move(created));
    }
    return *existing;
  }

  static LiveFoldersService* FindOwner(const std::string& folder_id,
                                       BrowserWindowInterface** out_window) {
    for (auto* window : GetAllBrowserWindowInterfaces()) {
      auto* spaces = WindowSpaces::MaybeFrom(window);
      if (window->GetType() != BrowserWindowInterface::TYPE_NORMAL || !spaces ||
          spaces->little() || spaces->closing() ||
          !spaces->FindFolder(folder_id)) {
        continue;
      }
      auto& service = From(window->GetProfile());
      if (service.entries_.contains(folder_id)) {
        if (out_window) {
          *out_window = window;
        }
        return &service;
      }
    }
    return nullptr;
  }

  std::string CreateFolder(BrowserWindowInterface* window,
                           const std::string& type,
                           const GURL& url,
                           std::string name) {
    auto& spaces = WindowSpaces::From(window);
    base::TrimWhitespaceASCII(name, base::TRIM_ALL, &name);
    if (name.empty()) {
      if (type == "github:pull-requests")
        name = "GitHub Pull Requests";
      else if (type == "github:issues")
        name = "GitHub Issues";
    }
    if (IsGitHubType(type)) {
      auto* prefs = profile_->GetPrefs();
      prefs->SetBoolean("open.integrations.github.enabled", true);
      prefs->SetBoolean("open.integrations.github.prompted", true);
    }

    std::string folder_id =
        spaces.CreateLiveFolder(window, spaces.active(), std::move(name));
    auto entry = std::make_unique<LiveFolderEntry>();
    entry->id = folder_id;
    entry->type = type;
    entry->url = url.spec();
    entries_.emplace(folder_id, std::move(entry));
    Save();
    RefreshFolder(folder_id, base::DoNothing());
    return folder_id;
  }

  std::optional<FolderMetadata> GetMetadata(const std::string& folder_id) const {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return std::nullopt;
    }
    const auto& entry = *it->second;
    FolderMetadata meta;
    meta.type = entry.type;
    meta.url = entry.url;
    if (!entry.icon_url.empty()) {
      meta.icon = entry.icon_url;
    }
    meta.error = entry.last_error;
    meta.loading = entry.loader != nullptr;
    meta.last_fetched_ms = entry.last_fetched_ms;
    meta.interval_ms = entry.interval_ms;
    meta.max_items = entry.max_items;
    meta.time_range_ms = entry.time_range_ms;
    return meta;
  }

  std::optional<std::string> GetItemSublabel(
      const std::string& composite_item_id) const {
    auto it = item_sublabels_.find(composite_item_id);
    if (it == item_sublabels_.end() || it->second.empty()) {
      return std::nullopt;
    }
    return it->second;
  }

  std::optional<base::DictValue> GetFolder(const std::string& folder_id,
                                           BrowserWindowInterface* window) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return std::nullopt;
    }
    const auto& entry = *it->second;
    const auto* folder = WindowSpaces::From(window).FindFolder(folder_id);
    if (!folder) {
      return std::nullopt;
    }
    base::ListValue items;
    for (auto* tab : SidebarTabs(window)) {
      const auto& data = OpenTabData::From(tab);
      if (data.folder() != folder_id ||
          !data.live_folder_item_id().has_value()) {
        continue;
      }
      auto* contents = tab->GetContents();
      std::string tab_url = contents->GetLastCommittedURL().spec();
      if (tab_url.empty() && data.pinned_entry().has_value()) {
        tab_url = data.pinned_entry()->virtual_url().spec();
      }
      items.Append(
          base::DictValue()
              .Set("tab", OpenTabData::Id(tab))
              .Set("item_id", *data.live_folder_item_id())
              .Set("url", std::move(tab_url))
              .Set("loaded",
                   contents->GetPrimaryMainFrame()->IsRenderFrameLive()));
    }
    const int item_count = static_cast<int>(items.size());
    return base::DictValue()
        .Set("id", entry.id)
        .Set("name", folder->name)
        .Set("type", entry.type)
        .Set("url", entry.url)
        .Set("collapsed", folder->collapsed)
        .Set("loading", entry.loader != nullptr)
        .Set("interval_ms", static_cast<double>(entry.interval_ms))
        .Set("max_items", entry.max_items)
        .Set("time_range_ms", static_cast<double>(entry.time_range_ms))
        .Set("last_fetched_ms", static_cast<double>(entry.last_fetched_ms))
        .Set("icon", entry.icon_url.empty() ? base::Value()
                                            : base::Value(entry.icon_url))
        .Set("error", entry.last_error.has_value()
                          ? base::Value(*entry.last_error)
                          : base::Value())
        .Set("item_count", item_count)
        .Set("items", std::move(items));
  }

  bool RefreshFolder(const std::string& folder_id,
                     base::OnceCallback<void(bool)> done) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return false;
    }
    auto* entry = it->second.get();
    entry->pending_callbacks.push_back(std::move(done));
    if (entry->loader) {
      return true;
    }
    StartFetch(folder_id);
    return true;
  }

  bool UpdateOptions(const std::string& folder_id,
                     std::optional<GURL> url,
                     std::optional<int64_t> interval_ms,
                     std::optional<int> max_items,
                     std::optional<int64_t> time_range_ms) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return false;
    }
    auto* entry = it->second.get();
    bool needs_refresh = false;
    bool changed = false;

    if (url.has_value()) {
      if (!url->is_valid() || !url->SchemeIsHTTPOrHTTPS()) {
        return false;
      }
      if (entry->url != url->spec()) {
        entry->url = url->spec();
        ++entry->fetch_generation;
        ++entry->icon_generation;
        entry->loader.reset();
        entry->icon_url.clear();
        entry->icon_loader.reset();
        entry->last_error.reset();
        needs_refresh = true;
        changed = true;
      }
    }
    if (interval_ms.has_value()) {
      if (*interval_ms <= 0) {
        return false;
      }
      if (entry->interval_ms != *interval_ms) {
        entry->interval_ms = *interval_ms;
        changed = true;
      }
    }
    if (max_items.has_value()) {
      if (*max_items < 1 || *max_items > 200) {
        return false;
      }
      if (entry->max_items != *max_items) {
        entry->max_items = *max_items;
        needs_refresh = true;
        changed = true;
      }
    }
    if (time_range_ms.has_value()) {
      if (*time_range_ms < 0) {
        return false;
      }
      if (entry->time_range_ms != *time_range_ms) {
        entry->time_range_ms = *time_range_ms;
        needs_refresh = true;
        changed = true;
      }
    }

    if (!changed) {
      return true;
    }
    Save();
    if (needs_refresh) {
      if (entry->loader) {
        ++entry->fetch_generation;
        entry->loader.reset();
      }
      RefreshFolder(folder_id, base::DoNothing());
    } else if (interval_ms.has_value() && !entry->loader) {
      ScheduleNext(folder_id, false);
    }
    NotifyWindow(folder_id);
    return true;
  }

  bool RetryErrorAction(BrowserWindowInterface* window,
                        const std::string& folder_id) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return false;
    }
    const auto& error = it->second->last_error;
    if (error && *error == "github-no-auth") {
      GURL base_url(it->second->url);
      GURL login_url = base_url.is_valid() && base_url.SchemeIsHTTPOrHTTPS()
                           ? base_url.DeprecatedGetOriginAsURL().Resolve("/login")
                           : GURL("https://github.com/login");
      NavigateParams params(window, login_url, ui::PAGE_TRANSITION_LINK);
      params.disposition =
          ui::mojom::WindowOpenDisposition::kNewForegroundTab;
      Navigate(&params);
      return true;
    }
    return RefreshFolder(folder_id, base::DoNothing());
  }

  bool DeleteLiveFolder(BrowserWindowInterface* window,
                        const std::string& folder_id) {
    if (!WindowSpaces::From(window).FindFolder(folder_id)) {
      return false;
    }
    // Collect managed and manual tabs inside the folder and close them without
    // recording user dismissals.
    std::vector<tabs::TabHandle> to_close;
    for (auto* tab : SidebarTabs(window)) {
      if (OpenTabData::From(tab).folder() == folder_id) {
        to_close.push_back(tab->GetHandle());
      }
    }
    for (auto handle : to_close) {
      if (auto* tab = handle.Get()) {
        auto* owner = tab->GetBrowserWindowInterface();
        owner->GetTabStripModel()->CloseTab(handle, CLOSE_NONE);
      }
    }
    // Closing tabs may tear down the original window; resolve a surviving
    // window after closes, matching ReconcileItems.
    auto* surviving = FindWindowForFolder(profile_, folder_id);
    if (!surviving) {
      return false;
    }
    auto& surviving_spaces = WindowSpaces::From(surviving);
    const bool deleted =
        surviving_spaces.DeleteEmptyFolder(surviving, folder_id);
    if (deleted) {
      DeleteFolder(folder_id);
    }
    surviving_spaces.NotifyChanged();
    surviving_spaces.NotifyPeers(surviving);
    return deleted;
  }

  void RecordDismissal(const std::string& composite_item_id) {
    if (composite_item_id.empty()) {
      return;
    }
    dismissed_items_.insert(composite_item_id);
    item_sublabels_.erase(composite_item_id);
    Save();
  }

  void DeleteFolder(const std::string& folder_id) {
    auto removed = entries_.extract(folder_id);
    if (removed.empty()) {
      return;
    }
    auto callbacks = std::move(removed.mapped()->pending_callbacks);
    removed.mapped().reset();
    const std::string prefix = folder_id + ":";
    std::erase_if(dismissed_items_, [&](const std::string& item) {
      return item.starts_with(prefix);
    });
    std::erase_if(item_sublabels_, [&](const auto& pair) {
      return pair.first.starts_with(prefix);
    });
    Save();
    for (auto& callback : callbacks) {
      std::move(callback).Run(false);
    }
  }

  // A tab in `container` left GitHub's sign-in pages.
  void OnGitHubSignIn(const std::string& container) {
    std::vector<std::string> ids;
    for (const auto& [id, entry] : entries_) {
      if (!IsGitHubType(entry->type) || entry->last_error != "github-no-auth")
        continue;
      auto* window = FindWindowForFolder(profile_, id);
      if (!window)
        continue;
      auto& spaces = WindowSpaces::From(window);
      const auto* space = spaces.Find(spaces.FindFolder(id)->space);
      if (space && space->container == container)
        ids.push_back(id);
    }
    for (const auto& id : ids)
      RefreshFolder(id, base::DoNothing());
  }

  bool HasPullRequests() const {
    return std::ranges::any_of(entries_, [](const auto& entry) {
      return entry.second->type == "github:pull-requests";
    });
  }

  // A fetch can be due before the sidebar is loaded, or without a window.
  void OnNewWindow() {
    if (auto* store = SidebarStore::For(profile_)) {
      store->WhenSettled(base::BindPostTaskToCurrentDefault(base::BindOnce(
          &LiveFoldersService::FetchWaiting, weak_.GetWeakPtr())));
    }
  }

  void FetchWaiting() {
    std::vector<std::string> ids;
    for (const auto& [id, entry] : entries_) {
      if (entry->fetch_waits)
        ids.push_back(id);
    }
    for (const auto& id : ids)
      RefreshFolder(id, base::DoNothing());
  }

 private:
  void OnGitHubPrefChanged() {
    if (!profile_->GetPrefs()->GetBoolean("open.integrations.github.enabled")) {
      return;
    }
    for (const auto& [id, entry] : entries_) {
      if (IsGitHubType(entry->type) && !entry->loader) {
        RefreshFolder(id, base::DoNothing());
      }
    }
  }

  void NotifyWindow(const std::string& folder_id) {
    if (auto* window = FindWindowForFolder(profile_, folder_id)) {
      auto& spaces = WindowSpaces::From(window);
      spaces.NotifyChanged();
      spaces.NotifyPeers(window);
    }
  }

  void FailFetch(const std::string& folder_id, std::string error) {
    auto& entry = *entries_.at(folder_id);
    entry.last_error = std::move(error);
    Save();
    FinishFetch(folder_id, true);
  }

  void StartFetch(const std::string& folder_id) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return;
    }
    auto* entry = it->second.get();
    entry->timer.Stop();
    auto* window = FindWindowForFolder(profile_, folder_id);
    if (!window) {
      entry->fetch_waits = true;
      FinishFetch(folder_id, false);
      return;
    }
    auto& spaces = WindowSpaces::From(window);
    const auto* folder = spaces.FindFolder(folder_id);
    const auto* space = folder ? spaces.Find(folder->space) : nullptr;
    if (!space) {
      FailFetch(folder_id, "missing-space");
      return;
    }
    if (spaces.Locked(space->id)) {
      entry->fetch_waits = true;
      FinishFetch(folder_id, false);
      return;
    }
    entry->fetch_waits = false;
    if (IsGitHubType(entry->type) &&
        !profile_->GetPrefs()->GetBoolean("open.integrations.github.enabled")) {
      FinishFetch(folder_id, false);
      return;
    }
    GURL url(entry->url);
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
      FailFetch(folder_id, "invalid-feed-url");
      return;
    }
    if (IsGitHubType(entry->type) && !url.has_query()) {
      const char* q = entry->type == "github:pull-requests"
                          ? "is:open is:pr archived:false sort:updated-desc assignee:@me"
                          : "is:open is:issue archived:false sort:updated-desc assignee:@me";
      url = net::AppendQueryParameter(url, "q", q);
    }

    auto request = std::make_unique<network::ResourceRequest>();
    request->url = url;
    request->site_for_cookies = net::SiteForCookies::FromUrl(url);
    request->method = "GET";
    request->load_flags = net::LOAD_BYPASS_CACHE;
    request->credentials_mode = network::mojom::CredentialsMode::kInclude;
    if (IsGitHubType(entry->type)) {
      request->headers.SetHeader("Accept", "application/json,text/html");
    }

    const uint64_t generation = ++entry->fetch_generation;
    auto* partition = profile_->GetStoragePartition(
        ContainerStoragePartitionConfig(profile_, space->container));
    auto loader_factory = partition->GetURLLoaderFactoryForBrowserProcess();
    entry->loader = network::SimpleURLLoader::Create(
        std::move(request), kLiveFolderTrafficAnnotation);
    if (IsGitHubType(entry->type)) {
      entry->loader->SetOnRedirectCallback(
          base::BindRepeating(&LiveFoldersService::OnGitHubRedirect,
                              weak_.GetWeakPtr(), folder_id, generation));
    }
    NotifyWindow(folder_id);
    entry->loader->DownloadToString(
        loader_factory.get(),
        base::BindOnce(&LiveFoldersService::OnFetchComplete,
                       weak_.GetWeakPtr(), folder_id, generation),
        kMaxResponseBytes);
  }

  // GitHub sends a person without a session to another host, for example to the
  // sign-in of a company. The loader ends here, before it follows.
  void OnGitHubRedirect(const std::string& folder_id,
                        uint64_t generation,
                        const GURL& from,
                        const net::RedirectInfo& info,
                        const network::mojom::URLResponseHead&,
                        std::vector<std::string>*) {
    auto it = entries_.find(folder_id);
    if (it != entries_.end() && it->second->fetch_generation == generation &&
        !url::Origin::Create(from).IsSameOriginWith(info.new_url)) {
      FailFetch(folder_id, "github-no-auth");
    }
  }

  void StartIconFetch(const std::string& folder_id,
                      const GURL& icon_url,
                      const std::string& container) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end() || !icon_url.is_valid() ||
        !icon_url.SchemeIsHTTPOrHTTPS()) {
      return;
    }
    auto* entry = it->second.get();
    if (entry->icon_loader) {
      return;
    }
    const uint64_t icon_generation = ++entry->icon_generation;
    auto request = std::make_unique<network::ResourceRequest>();
    request->url = icon_url;
    request->site_for_cookies = net::SiteForCookies::FromUrl(icon_url);
    request->method = "GET";
    request->credentials_mode = network::mojom::CredentialsMode::kInclude;
    auto* partition = profile_->GetStoragePartition(
        ContainerStoragePartitionConfig(profile_, container));
    auto loader_factory = partition->GetURLLoaderFactoryForBrowserProcess();
    entry->icon_loader = network::SimpleURLLoader::Create(
        std::move(request), kLiveFolderTrafficAnnotation);
    entry->icon_loader->SetTimeoutDuration(base::Seconds(5));
    entry->icon_loader->DownloadToString(
        loader_factory.get(),
        base::BindOnce(&LiveFoldersService::OnIconFetched, weak_.GetWeakPtr(),
                       folder_id, icon_generation),
        kMaxIconBytes);
  }

  void OnIconFetched(const std::string& folder_id,
                     uint64_t icon_generation,
                     std::optional<std::string> body) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return;
    }
    auto* entry = it->second.get();
    if (entry->icon_generation != icon_generation) {
      return;
    }
    auto loader = std::move(entry->icon_loader);
    if (!loader) {
      return;
    }
    const auto* response = loader->ResponseInfo();
    if (loader->NetError() != net::OK || !response || !response->headers ||
        response->headers->response_code() != 200 || !body || body->empty()) {
      return;
    }
    std::string mime = response->mime_type;
    if (!IsAllowedIconMime(mime)) {
      return;
    }
    entry->icon_url =
        "data:" + mime + ";base64," + base::Base64Encode(*body);
    Save();
    NotifyWindow(folder_id);
  }

  void OnFetchComplete(const std::string& folder_id,
                       uint64_t generation,
                       std::optional<std::string> body) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return;
    }
    auto* entry = it->second.get();
    if (entry->fetch_generation != generation || !entry->loader) {
      return;
    }
    // The loader remains the in-flight marker through asynchronous parsing.
    const int net_error = entry->loader->NetError();
    const auto* response = entry->loader->ResponseInfo();
    const bool http_error = net_error == net::ERR_HTTP_RESPONSE_CODE_FAILURE;
    if ((net_error != net::OK && !http_error) || !response ||
        !response->headers) {
      FailFetch(folder_id,
                IsOfflineNetError(net_error) ? "offline" : "failed-fetch");
      return;
    }
    const int status = response->headers->response_code();
    const GURL final_url = entry->loader->GetFinalURL();
    if (IsGitHubType(entry->type)) {
      if (status == 401 || status == 404 ||
          final_url.path().starts_with("/login") ||
          final_url.path().starts_with("/session")) {
        FailFetch(folder_id, "github-no-auth");
        return;
      }
      if (status != 200 || !body || !final_url.SchemeIsHTTPOrHTTPS()) {
        FailFetch(folder_id, "failed-fetch");
        return;
      }
      const auto& mime = response->mime_type;
      std::string_view trimmed =
          base::TrimWhitespaceASCII(*body, base::TRIM_LEADING);
      if (mime == "application/json" || trimmed.starts_with("{")) {
        auto parsed = base::JSONReader::Read(*body, base::JSON_PARSE_RFC);
        const auto items =
            parsed ? ParseGitHubJson(*parsed, final_url, entry->max_items)
                   : std::nullopt;
        if (!items) {
          FailFetch(folder_id, "failed-fetch");
          return;
        }
        ApplyFetchedItems(folder_id, *items, FeedInfo());
        return;
      }
      if (!mime.starts_with("text/html") && !mime.starts_with("text/plain")) {
        FailFetch(folder_id, "failed-fetch");
        return;
      }
      if (LooksLikeGitHubLoginPage(*body)) {
        FailFetch(folder_id, "github-no-auth");
        return;
      }
      const auto items =
          ParseGitHubHtml(std::move(*body), final_url, entry->max_items);
      if (!items) {
        FailFetch(folder_id, "failed-fetch");
        return;
      }
      ApplyFetchedItems(folder_id, *items, FeedInfo());
      return;
    }
    if (status != 200 || !body || !final_url.SchemeIsHTTPOrHTTPS()) {
      FailFetch(folder_id, "failed-fetch");
      return;
    }
    const auto& mime = response->mime_type;
    if (!mime.starts_with("text/") && mime != "application/xml" &&
        !(mime.starts_with("application/") && mime.ends_with("+xml"))) {
      FailFetch(folder_id, "failed-fetch");
      return;
    }
    data_decoder::DataDecoder::ParseXmlIsolated(
        *body, data_decoder::mojom::XmlParser::WhitespaceBehavior::kIgnore,
        base::BindOnce(&LiveFoldersService::OnXmlParsed, weak_.GetWeakPtr(),
                       folder_id, generation));
  }

  void OnXmlParsed(const std::string& folder_id,
                   uint64_t generation,
                   data_decoder::DataDecoder::ValueOrError result) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return;
    }
    auto* entry = it->second.get();
    if (entry->fetch_generation != generation) {
      return;
    }
    std::vector<FeedItem> items;
    FeedInfo feed_info;
    if (!result.has_value() ||
        !ParseFeedXml(*result, entry->max_items, entry->time_range_ms, &items,
                      &feed_info)) {
      FailFetch(folder_id, "failed-fetch");
      return;
    }
    ApplyFetchedItems(folder_id, items, feed_info);
  }

  void ApplyFetchedItems(const std::string& folder_id,
                         const std::vector<FeedItem>& items,
                         const FeedInfo& feed_info) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return;
    }
    auto* entry = it->second.get();
    auto* window = FindWindowForFolder(profile_, folder_id);
    if (!window) {
      entry->fetch_waits = true;
      FinishFetch(folder_id, false);
      return;
    }
    auto& spaces = WindowSpaces::From(window);
    const auto* folder = spaces.FindFolder(folder_id);
    const auto* space = spaces.Find(folder->space);
    if (!space) {
      FailFetch(folder_id, "missing-space");
      return;
    }
    // The Space was locked while the answer was on its way.
    if (spaces.Locked(space->id)) {
      entry->fetch_waits = true;
      FinishFetch(folder_id, false);
      return;
    }
    if (folder->name.empty() && !feed_info.title.empty()) {
      spaces.RenameFolder(window, folder_id, feed_info.title);
    }
    if (entry->icon_url.empty() && !IsGitHubType(entry->type)) {
      GURL base_url(entry->url);
      GURL icon_candidate;
      if (!feed_info.icon_url.empty()) {
        icon_candidate = base_url.Resolve(feed_info.icon_url);
      } else {
        GURL page_url =
            !feed_info.link.empty() ? base_url.Resolve(feed_info.link) : base_url;
        if (page_url.is_valid() && page_url.SchemeIsHTTPOrHTTPS()) {
          icon_candidate =
              page_url.DeprecatedGetOriginAsURL().Resolve("/favicon.ico");
        }
      }
      if (icon_candidate.is_valid() && icon_candidate.SchemeIsHTTPOrHTTPS()) {
        StartIconFetch(folder_id, icon_candidate, space->container);
      }
    }
    entry->last_error.reset();
    entry->last_fetched_ms = base::Time::Now().InMillisecondsSinceUnixEpoch();
    ReconcileItems(window, folder_id, items, space->id, space->container);
    Save();
    FinishFetch(folder_id, true);
  }

  void ReconcileItems(BrowserWindowInterface* window,
                      const std::string& folder_id,
                      const std::vector<FeedItem>& items,
                      std::string space_id,
                      std::string container) {
    auto& spaces = WindowSpaces::From(window);
    base::flat_set<std::string> fresh_ids;
    for (const auto& item : items) {
      const std::string comp_id = folder_id + ":" + item.id;
      fresh_ids.insert(comp_id);
      if (!item.sublabel.empty()) {
        item_sublabels_[comp_id] = item.sublabel;
      } else {
        item_sublabels_.erase(comp_id);
      }
    }

    const std::string prefix = folder_id + ":";
    // Prune dismissed items that are no longer in a non-empty feed.
    if (!items.empty()) {
      std::erase_if(dismissed_items_, [&](const std::string& id) {
        return id.starts_with(prefix) && !fresh_ids.contains(id);
      });
    }

    auto* strip = window->GetTabStripModel();
    std::vector<tabs::TabHandle> to_remove;
    base::flat_set<std::string> existing_ids;
    base::flat_set<std::string> kept_ids;
    for (auto* tab : SidebarTabs(window)) {
      const auto& data = OpenTabData::From(tab);
      if (data.folder() != folder_id ||
          !data.live_folder_item_id().has_value()) {
        continue;
      }
      const std::string& comp_id = *data.live_folder_item_id();
      if (!fresh_ids.contains(comp_id)) {
        if (InUse(profile_, tab))
          kept_ids.insert(comp_id);
        else
          to_remove.push_back(tab->GetHandle());
      } else {
        existing_ids.insert(comp_id);
      }
    }
    std::erase_if(item_sublabels_, [&](const auto& pair) {
      return pair.first.starts_with(prefix) &&
             !fresh_ids.contains(pair.first) && !kept_ids.contains(pair.first);
    });

    for (const auto& item : items) {
      const std::string comp_id = folder_id + ":" + item.id;
      if (existing_ids.contains(comp_id) || dismissed_items_.contains(comp_id)) {
        continue;
      }
      existing_ids.insert(comp_id);

      content::WebContents::CreateParams params(
          profile_, CreateContainerSiteInstance(profile_, item.url, container));
      params.initially_hidden = true;
      params.desired_renderer_state =
          content::WebContents::CreateParams::kNoRendererProcess;
      auto contents = content::WebContents::Create(params);

      sessions::SerializedNavigationEntry nav;
      nav.set_index(0);
      nav.set_virtual_url(item.url);
      nav.set_title(base::UTF8ToUTF16(
          item.title.empty() ? item.url.spec() : item.title));
      auto nav_entries =
          sessions::ContentSerializedNavigationBuilder::ToNavigationEntries(
              base::span_from_ref(nav), profile_);
      contents->GetController().Restore(0, content::RestoreType::kRestored,
                                        &nav_entries);

      auto staged =
          base::DictValue()
              .Set("id", base::Uuid::GenerateRandomV4().AsLowercaseString())
              .Set("space", space_id)
              .Set("pin", item.url.spec())
              .Set("title",
                   item.title.empty() ? item.url.spec() : item.title)
              .Set("folder", folder_id)
              .Set("live_item", comp_id);
      if (!container.empty()) {
        staged.Set("container", container);
      }
      OpenTabData::StageRestore(contents.get(), WriteRecord(kTabKey, staged));

      auto tab_model =
          std::make_unique<tabs::TabModel>(std::move(contents), strip);
      const int index = spaces.ConstrainIndex(*strip, tab_model.get(),
                                              strip->count(), -1, true);
      strip->AddTab(std::move(tab_model), index, ui::PAGE_TRANSITION_LINK,
                    AddTabTypes::ADD_PINNED);
    }
    spaces.NotifyChanged();
    spaces.NotifyPeers(window);

    // A removal can destroy its entire window. Resolve the owner from each
    // live handle and never use the original strip after the first close.
    for (auto handle : to_remove) {
      if (auto* tab = handle.Get()) {
        auto* owner = tab->GetBrowserWindowInterface();
        owner->GetTabStripModel()->CloseTab(handle, CLOSE_NONE);
      }
    }
  }

  void ScheduleNext(const std::string& folder_id, bool catch_up = false) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return;
    }
    auto* entry = it->second.get();
    auto delay = base::Milliseconds(entry->interval_ms);
    if (catch_up) {
      auto last =
          base::Time::FromMillisecondsSinceUnixEpoch(entry->last_fetched_ms);
      delay = std::max(base::TimeDelta(), delay - (base::Time::Now() - last));
    }
    entry->timer.Start(FROM_HERE, delay,
                       base::BindOnce(&LiveFoldersService::StartFetch,
                                      weak_.GetWeakPtr(), folder_id));
  }

  void FinishFetch(const std::string& folder_id, bool ok) {
    auto it = entries_.find(folder_id);
    if (it == entries_.end()) {
      return;
    }
    it->second->loader.reset();
    ScheduleNext(folder_id);
    NotifyWindow(folder_id);
    auto callbacks = std::move(it->second->pending_callbacks);
    it->second->pending_callbacks.clear();
    for (auto& cb : callbacks) {
      if (cb) {
        std::move(cb).Run(ok);
      }
    }
  }

  void Load() {
    const auto& dict = profile_->GetPrefs()->GetDict(kLiveFoldersPref);
    if (const auto* dismissed = dict.FindList("dismissed")) {
      for (const auto& value : *dismissed) {
        if (value.is_string()) {
          dismissed_items_.insert(value.GetString());
        }
      }
    }
    if (const auto* sublabels = dict.FindDict("sublabels")) {
      for (const auto [key, value] : *sublabels) {
        if (value.is_string() && !value.GetString().empty()) {
          item_sublabels_[key] = value.GetString();
        }
      }
    }
    if (const auto* folders = dict.FindDict("folders")) {
      for (const auto [id, value] : *folders) {
        const auto* item = value.GetIfDict();
        if (!item) {
          continue;
        }
        const auto* type = item->FindString("type");
        const auto* url = item->FindString("url");
        if (!type || !url) {
          continue;
        }
        auto entry = std::make_unique<LiveFolderEntry>();
        entry->id = id;
        entry->type = *type;
        entry->url = *url;
        if (const auto* icon = item->FindString("icon")) {
          entry->icon_url = *icon;
        }
        entry->max_items = item->FindInt("max_items").value_or(kDefaultMaxItems);
        entry->time_range_ms = static_cast<int64_t>(
            item->FindDouble("time_range_ms").value_or(0));
        entry->interval_ms = static_cast<int64_t>(
            item->FindDouble("interval_ms").value_or(kDefaultIntervalMs));
        entry->last_fetched_ms = static_cast<int64_t>(
            item->FindDouble("last_fetched_ms").value_or(0));
        if (const auto* err = item->FindString("last_error")) {
          entry->last_error = *err;
        }
        entries_.emplace(id, std::move(entry));
        ScheduleNext(id, true);
      }
    }
  }

  void Save() {
    base::DictValue folders;
    for (const auto& [id, entry] : entries_) {
      auto item =
          base::DictValue()
              .Set("type", entry->type)
              .Set("url", entry->url)
              .Set("max_items", entry->max_items)
              .Set("time_range_ms", static_cast<double>(entry->time_range_ms))
              .Set("interval_ms", static_cast<double>(entry->interval_ms))
              .Set("last_fetched_ms",
                   static_cast<double>(entry->last_fetched_ms));
      if (!entry->icon_url.empty()) {
        item.Set("icon", entry->icon_url);
      }
      if (entry->last_error.has_value()) {
        item.Set("last_error", *entry->last_error);
      }
      folders.Set(id, std::move(item));
    }
    base::ListValue dismissed;
    for (const auto& id : dismissed_items_) {
      dismissed.Append(id);
    }
    base::DictValue sublabels;
    for (const auto& [id, text] : item_sublabels_) {
      sublabels.Set(id, text);
    }
    auto* prefs = profile_->GetPrefs();
    {
      ScopedDictPrefUpdate update(prefs, kLiveFoldersPref);
      update->Set("folders", std::move(folders));
      update->Set("dismissed", std::move(dismissed));
      update->Set("sublabels", std::move(sublabels));
    }
    prefs->CommitPendingWrite();
  }

  raw_ptr<Profile> profile_;
  PrefChangeRegistrar pref_registrar_;
  std::map<std::string, std::unique_ptr<LiveFolderEntry>> entries_;
  std::set<std::string> dismissed_items_;
  std::map<std::string, std::string> item_sublabels_;
  base::WeakPtrFactory<LiveFoldersService> weak_{this};
};

}  // namespace

std::string Create(BrowserWindowInterface* window,
                   const std::string& type,
                   const GURL& url,
                   std::string name) {
  return LiveFoldersService::From(window->GetProfile())
      .CreateFolder(window, type, url, std::move(name));
}

std::optional<base::DictValue> Get(const std::string& folder_id) {
  BrowserWindowInterface* window = nullptr;
  auto* service = LiveFoldersService::FindOwner(folder_id, &window);
  if (!service || !window) {
    return std::nullopt;
  }
  return service->GetFolder(folder_id, window);
}

std::optional<FolderMetadata> GetMetadata(Profile* profile,
                                          const std::string& folder_id) {
  if (!profile) {
    return std::nullopt;
  }
  return LiveFoldersService::From(profile).GetMetadata(folder_id);
}

std::optional<std::string> GetItemSublabel(
    Profile* profile,
    const std::string& composite_item_id) {
  if (!profile || composite_item_id.empty()) {
    return std::nullopt;
  }
  return LiveFoldersService::From(profile).GetItemSublabel(composite_item_id);
}

bool Exists(const std::string& folder_id) {
  return LiveFoldersService::FindOwner(folder_id, nullptr) != nullptr;
}

bool Refresh(const std::string& folder_id,
             base::OnceCallback<void(bool)> done) {
  auto* service = LiveFoldersService::FindOwner(folder_id, nullptr);
  if (!service) {
    return false;
  }
  return service->RefreshFolder(folder_id, std::move(done));
}

bool UpdateOptions(const std::string& folder_id,
                   std::optional<GURL> url,
                   std::optional<int64_t> interval_ms,
                   std::optional<int> max_items,
                   std::optional<int64_t> time_range_ms) {
  auto* service = LiveFoldersService::FindOwner(folder_id, nullptr);
  if (!service) {
    return false;
  }
  return service->UpdateOptions(folder_id, std::move(url), interval_ms,
                                max_items, time_range_ms);
}

bool RetryErrorAction(BrowserWindowInterface* window,
                      const std::string& folder_id) {
  if (!window) {
    return false;
  }
  auto* service = LiveFoldersService::FindOwner(folder_id, nullptr);
  if (!service) {
    return false;
  }
  return service->RetryErrorAction(window, folder_id);
}

bool DeleteFolder(BrowserWindowInterface* window,
                  const std::string& folder_id) {
  if (!window) {
    return false;
  }
  return LiveFoldersService::From(window->GetProfile())
      .DeleteLiveFolder(window, folder_id);
}

void RecordDismissal(Profile* profile, const std::string& composite_item_id) {
  LiveFoldersService::From(profile).RecordDismissal(composite_item_id);
}

void OnFolderDeleted(Profile* profile, const std::string& folder_id) {
  LiveFoldersService::From(profile).DeleteFolder(folder_id);
}

void OnGitHubSignIn(Profile* profile, const std::string& container) {
  LiveFoldersService::From(profile).OnGitHubSignIn(container);
}

bool HasPullRequests(Profile* profile) {
  return LiveFoldersService::From(profile).HasPullRequests();
}

void OnSpacesUnlocked(Profile* profile) {
  LiveFoldersService::From(profile).FetchWaiting();
}

void Initialize(Profile* profile) {
  LiveFoldersService::From(profile).OnNewWindow();
}

}  // namespace open_desktop::live_folders
