#include "open/agents/agents.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/chrome_browser_main.h"
#include "chrome/browser/chrome_browser_main_extra_parts.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/common/chrome_switches.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/base/url_util.h"
#include "open/agents/control.h"
#include "open/agents/link.h"
#include "open/agents/session.h"
#include "open/agents/store.h"
#include "open/tab_data.h"
#include "url/origin.h"

namespace open_desktop::agents {
namespace {

constexpr size_t kMaxSessions = 16;

base::FilePath SocketFolder() {
  // A test browser with its own data must not take the person's socket.
  const auto* command = base::CommandLine::ForCurrentProcess();
  if (command->HasSwitch(switches::kUserDataDir)) {
    return command->GetSwitchValuePath(switches::kUserDataDir)
        .AppendASCII("agent");
  }
  return base::GetHomeDir().AppendASCII(".open-agent");
}

class Service : public ChromeBrowserMainExtraParts, public Session::Delegate {
 public:
  Service() { instance_ = this; }
  ~Service() override { instance_ = nullptr; }
  static Service* instance() { return instance_; }

  template <typename Match>
  Session* Find(Match match) const {
    const auto found = std::ranges::find_if(sessions_, [&](const auto& item) {
      return item->allowed() && match(*item);
    });
    return found == sessions_.end() ? nullptr : found->get();
  }

  template <typename Match>
  std::vector<Session*> All(Match match) const {
    std::vector<Session*> all;
    for (const auto& session : sessions_) {
      if (session->allowed() && match(*session)) {
        all.push_back(session.get());
      }
    }
    return all;
  }

 private:
  void PostBrowserStart() override {
    listener_ = Listener::Create(
        SocketFolder(), base::BindRepeating(&Service::Accept,
                                            base::Unretained(this)));
  }
  void PostMainMessageLoopRun() override {
    listener_.reset();
    sessions_.clear();
  }

  void Accept(std::unique_ptr<Link> link) {
    if (sessions_.size() < kMaxSessions) {
      sessions_.push_back(std::make_unique<Session>(std::move(link), this));
    }
  }

  void RequestPrompt(Session* session) override {
    prompts_.push_back(session);
    AskNext();
  }
  void PromptDone() override {
    asking_ = false;
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&Service::AskNext, weak_.GetWeakPtr()));
  }
  void AskNext() {
    if (!asking_ && !prompts_.empty()) {
      asking_ = true;
      Session* next = prompts_.front();
      prompts_.erase(prompts_.begin());
      next->Ask();
    }
  }
  void SessionEnded(Session* session) override {
    std::erase(prompts_, session);
    const auto found = std::ranges::find(sessions_, session,
                                         &std::unique_ptr<Session>::get);
    if (found != sessions_.end()) {
      content::GetUIThreadTaskRunner({})->DeleteSoon(FROM_HERE,
                                                     std::move(*found));
      sessions_.erase(found);
    }
  }

  static inline Service* instance_ = nullptr;
  std::unique_ptr<Listener> listener_;
  std::vector<std::unique_ptr<Session>> sessions_;
  std::vector<raw_ptr<Session>> prompts_;
  bool asking_ = false;
  base::WeakPtrFactory<Service> weak_{this};
};

auto Named(Profile* profile, const std::string& name) {
  return [profile, name](const Session& session) {
    return session.profile() == profile && session.name() == name;
  };
}

auto In(Profile* profile, const std::string& space) {
  return [profile, space](const Session& session) {
    return session.profile() == profile && session.WorksIn(space);
  };
}

content::WebContents* InitiatorOf(content::NavigationHandle& handle) {
  const auto& frame = handle.GetInitiatorFrameToken();
  return frame ? content::WebContents::FromRenderFrameHost(
                     content::RenderFrameHost::FromFrameToken(
                         content::GlobalRenderFrameHostToken(
                             handle.GetInitiatorProcessId(), *frame)))
               : nullptr;
}

class FormThrottle : public content::NavigationThrottle {
 public:
  FormThrottle(content::NavigationThrottleRegistry& registry,
               content::WebContents* contents)
      : content::NavigationThrottle(registry),
        contents_(contents->GetWeakPtr()) {}

  ThrottleCheckResult WillStartRequest() override { return Check(); }
  ThrottleCheckResult WillRedirectRequest() override { return Check(); }
  const char* GetNameForLogging() override { return "OpenAgentFormThrottle"; }

 private:
  ThrottleCheckResult Check() {
    auto* handle = navigation_handle();
    const auto& from = handle->GetInitiatorOrigin();
    if (from && net::IsLocalhost(from->GetURL()) &&
        net::IsLocalhost(handle->GetURL())) {
      return PROCEED;
    }
    if (contents_) {
      Control::For(contents_.get()).SetBlocked();
    }
    return CANCEL_AND_IGNORE;
  }

  const base::WeakPtr<content::WebContents> contents_;
};

}  // namespace

void Register(ChromeBrowserMainParts& parts) {
  parts.AddParts(std::make_unique<Service>());
}

bool Controls(content::WebContents* contents) {
  auto* control = contents ? Control::FromWebContents(contents) : nullptr;
  return control && control->held() && InReach(contents);
}

bool InReach(content::WebContents* contents) {
  auto* tab = tabs::TabInterface::MaybeGetFromContents(contents);
  auto* service = Service::instance();
  return tab && service && service->Find([&](const Session& session) {
    return session.InScope(tab);
  });
}

bool Uses(content::WebContents* contents) {
  auto* control = Control::FromWebContents(contents);
  if (control && (control->held() || control->paused()) && InReach(contents)) {
    return true;
  }
  auto* service = Service::instance();
  return service && service->Find([&](const Session& session) {
    return session.FindPage(contents) != nullptr;
  });
}

void TakenOver(content::WebContents* contents) {
  auto* tab = tabs::TabInterface::MaybeGetFromContents(contents);
  for (Session* session : Service::instance()->All(
           [&](const Session& item) { return item.InScope(tab); })) {
    if (auto* page = session->FindPage(contents)) {
      page->Fail("paused");
    }
    session->ShowChange();
  }
}

std::optional<base::AutoReset<std::string>> KeepNewTab(NavigateParams& params) {
  using Disposition = ui::mojom::WindowOpenDisposition;
  if (!params.source_contents ||
      params.disposition == Disposition::kCurrentTab ||
      params.disposition == Disposition::kSaveToDisk ||
      params.disposition == Disposition::kIgnoreAction ||
      !Controls(params.source_contents)) {
    return std::nullopt;
  }
  auto* tab = tabs::TabInterface::MaybeGetFromContents(params.source_contents);
  if (!tab) {
    return std::nullopt;
  }
  params.browser = tab->GetBrowserWindowInterface();
  params.disposition = Disposition::kNewBackgroundTab;
  params.window_action = NavigateParams::WindowAction::kNoAction;
  params.open_skip_space_routing = true;
  return WindowSpaces::From(tab->GetBrowserWindowInterface())
      .SetInsertionSpace(OpenTabData::From(tab).space());
}

void MaybeAddFormThrottle(content::NavigationThrottleRegistry& registry) {
  auto& handle = registry.GetNavigationHandle();
  if (!handle.IsFormSubmission()) {
    return;
  }
  // A form can open its result in a new tab.
  for (auto* contents : {handle.GetWebContents(), InitiatorOf(handle)}) {
    auto* control = contents ? Control::FromWebContents(contents) : nullptr;
    if (control && control->held()) {
      registry.AddThrottle(std::make_unique<FormThrottle>(registry, contents));
      return;
    }
  }
}

std::optional<Work> WorkIn(BrowserWindowInterface* window,
                           const std::string& space) {
  auto* service = Service::instance();
  auto* session =
      service ? service->Find(In(window->GetProfile(), space)) : nullptr;
  if (!session) {
    return std::nullopt;
  }
  return Work{session->name(), session->paused()};
}

bool WorksOn(tabs::TabInterface* tab) {
  auto* service = Service::instance();
  return service && service->Find([&](const Session& session) {
    return session.WorksOn(tab);
  });
}

void Stop(Profile* profile, const std::string& space) {
  auto* service = Service::instance();
  for (Session* session : service->All(In(profile, space))) {
    // The next connection asks the person again.
    if (auto entry = Load(profile, session->name())) {
      entry->key.clear();
      Save(profile, session->name(), *entry);
    }
    session->End();
  }
}

void Continue(Profile* profile, const std::string& space) {
  for (Session* session : Service::instance()->All(In(profile, space))) {
    session->Continue();
  }
}

base::ListValue List(Profile* profile) {
  base::ListValue list;
  for (const auto [name, saved] : profile->GetPrefs()->GetDict(kAgentsPref)) {
    const auto entry = Load(profile, name);
    if (!entry) {
      continue;
    }
    auto* service = Service::instance();
    list.Append(base::DictValue()
                    .Set("name", name)
                    .Set("level", LevelName(entry->level))
                    .Set("program", entry->program)
                    .Set("last", entry->last)
                    .Set("working",
                         service && service->Find(Named(profile, name))));
  }
  return list;
}

bool SetLevel(Profile* profile,
              const std::string& name,
              const std::string& level) {
  auto entry = Load(profile, name);
  const auto parsed = ParseLevel(level);
  if (!entry || !parsed) {
    return false;
  }
  entry->level = *parsed;
  Save(profile, name, *entry);
  if (*parsed == Level::kOff) {
    for (Session* session : Service::instance()->All(Named(profile, name))) {
      session->End();
    }
  }
  return true;
}

void Remove(Profile* profile, const std::string& name) {
  for (Session* session : Service::instance()->All(Named(profile, name))) {
    session->End();
  }
  ScopedDictPrefUpdate(profile->GetPrefs(), kAgentsPref)->Remove(name);
}

}  // namespace open_desktop::agents
