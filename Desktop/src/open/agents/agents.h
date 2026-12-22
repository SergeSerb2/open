#ifndef OPEN_AGENTS_AGENTS_H_
#define OPEN_AGENTS_AGENTS_H_

#include <optional>
#include <string>

#include "base/auto_reset.h"
#include "base/values.h"

class BrowserWindowInterface;
class ChromeBrowserMainParts;
class Profile;
struct NavigateParams;
namespace content {
class NavigationThrottleRegistry;
class WebContents;
}  // namespace content
namespace tabs {
class TabInterface;
}

// Outside agents in the person's browser. See docs/desktop/spec/agents.md.
// This side enforces every rule, because a program can write to the socket
// without open-agent.
namespace open_desktop::agents {

// Profile: {name: {level, key, program, last, space}}. `key` is a SHA-256.
inline constexpr char kAgentsPref[] = "open.agents";

void Register(ChromeBrowserMainParts& parts);

// True while an agent can act in this page. False after the person took over.
bool Controls(content::WebContents* contents);

// True for every page that an agent holds, also while the person has it.
bool Uses(content::WebContents* contents);

// Keeps a tab or window that an agent's page opens in the Space of that page,
// behind the person's tab. Hold the result until the tab is in the strip.
std::optional<base::AutoReset<std::string>> KeepNewTab(NavigateParams& params);

// Stops form submissions in an agent's tab. This stands in until Open can ask
// the person. A page on this computer can submit to this computer.
void MaybeAddFormThrottle(content::NavigationThrottleRegistry& registry);

// The sidebar.
struct Work {
  std::string agent;
  bool paused = false;
};
std::optional<Work> WorkIn(BrowserWindowInterface* window,
                           const std::string& space);
bool WorksOn(tabs::TabInterface* tab);
void Stop(Profile* profile, const std::string& space);
void Continue(Profile* profile, const std::string& space);

// Settings > Agents.
base::ListValue List(Profile* profile);
bool SetLevel(Profile* profile,
              const std::string& name,
              const std::string& level);
void Remove(Profile* profile, const std::string& name);

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_AGENTS_H_
