#ifndef OPEN_SPACE_ROUTING_H_
#define OPEN_SPACE_ROUTING_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "url/gurl.h"

class BrowserWindowInterface;
class Profile;

namespace open_desktop::space_routing {

inline constexpr char kSpaceRoutingPref[] = "open.space_routing";
inline constexpr char kDefaultExternalRoute[] = "little-window";
inline constexpr char kMostRecentSpaceRoute[] = "most-recent-space";

struct RouteRule {
  std::string id;
  std::string reference;
  std::string open_in;
  std::string match_type;  // "contains", "equal-to", "regex"
  std::string container;   // optional container override; empty inherits Space
};

struct RouteConfig {
  std::vector<RouteRule> rules;
  std::string default_external = kDefaultExternalRoute;
};

struct ResolvedRoute {
  std::string target_space;
  std::string target_container;
  bool use_route_container = false;
  bool open_in_little_window = false;
};

using LittleWindowOpener = BrowserWindowInterface* (*)(Profile*,
                                                       const GURL&,
                                                       const std::string&);
void SetLittleWindowOpener(LittleWindowOpener opener);
BrowserWindowInterface* OpenInLittleWindow(Profile* profile,
                                           const GURL& url,
                                           const std::string& container);

bool IsValidMatchType(std::string_view match_type);
bool HasRules(Profile* profile);
RouteConfig LoadRules(Profile* profile);
size_t SaveRules(Profile* profile,
                 std::vector<RouteRule> rules,
                 std::optional<std::string> default_external);
bool IsRouteMatching(std::string_view url, const RouteRule& rule);
std::string MatchRoute(Profile* profile,
                       std::string_view url,
                       bool from_external);
bool ShouldUseRouteContainer(
    const std::optional<std::string>& explicit_container,
    const std::string& source_space_container,
    bool from_external);
// The regular window may be absent during external startup.
std::optional<ResolvedRoute> ResolveExternalRoute(
    Profile* profile,
    BrowserWindowInterface* regular_window,
    const GURL& url);
std::optional<ResolvedRoute> ResolveNewTabRoute(
    BrowserWindowInterface* window,
    const GURL& url,
    const std::optional<std::string>& explicit_container,
    bool from_external,
    std::string_view source_space_id = {});

}  // namespace open_desktop::space_routing

#endif  // OPEN_SPACE_ROUTING_H_
