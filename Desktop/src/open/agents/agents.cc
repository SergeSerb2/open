#include "open/agents/agents.h"

#include <algorithm>
#include <deque>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/chrome_browser_main.h"
#include "chrome/browser/chrome_browser_main_extra_parts.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/common/chrome_switches.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"
#include "open/agents/control.h"
#include "open/agents/guard.h"
#include "open/agents/link.h"
#include "open/agents/session.h"
#include "open/agents/store.h"
#include "open/tab_data.h"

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

  // Ends every connection of this agent, also one that still asks, and all that
  // waits in its tabs.
  void End(Profile* profile, const std::string& id) {
    Control::RefuseAll(id);
    std::vector<Session*> all;
    for (const auto& session : sessions_) {
      if (session->profile() == profile && session->id() == id) {
        all.push_back(session.get());
      }
    }
    for (Session* session : all) {
      session->End();
    }
  }

  void Enqueue(base::OnceCallback<void(base::ScopedClosureRunner)> ask) {
    questions_.push_back(std::move(ask));
    AskNext();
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
    ended_.clear();
  }

  void Accept(std::unique_ptr<Link> link) {
    if (sessions_.size() < kMaxSessions) {
      sessions_.push_back(std::make_unique<Session>(std::move(link), this));
    }
  }

  void Refused(Profile* profile) override {
    const auto now = base::TimeTicks::Now();
    if (last_refusal_ && now - *last_refusal_ < base::Minutes(10)) {
      SetAsksNewPrograms(profile, false);
    }
    last_refusal_ = now;
  }
  void AskNext() {
    if (!asking_ && !questions_.empty()) {
      asking_ = true;
      auto ask = std::move(questions_.front());
      questions_.pop_front();
      // If nobody waits for this question any more, `turn` ends here.
      std::move(ask).Run(base::ScopedClosureRunner(
          base::BindOnce(&Service::EndTurn, weak_.GetWeakPtr())));
    }
  }
  void EndTurn() {
    asking_ = false;
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&Service::AskNext, weak_.GetWeakPtr()));
  }
  void Forget() { ended_.pop_front(); }
  void SessionEnded(Session* session) override {
    const auto found = std::ranges::find(sessions_, session,
                                         &std::unique_ptr<Session>::get);
    if (found != sessions_.end()) {
      ended_.push_back(std::move(*found));
      sessions_.erase(found);
      content::GetUIThreadTaskRunner({})->PostDelayedTask(
          FROM_HERE, base::BindOnce(&Service::Forget, weak_.GetWeakPtr()),
          base::Seconds(1));
    }
  }

  static inline Service* instance_ = nullptr;
  std::unique_ptr<Listener> listener_;
  std::vector<std::unique_ptr<Session>> sessions_;
  std::deque<std::unique_ptr<Session>> ended_;  // For their last words.
  std::deque<base::OnceCallback<void(base::ScopedClosureRunner)>> questions_;
  bool asking_ = false;
  std::optional<base::TimeTicks> last_refusal_;
  base::WeakPtrFactory<Service> weak_{this};
};

auto Known(Profile* profile, const std::string& id) {
  return [profile, id](const Session& session) {
    return session.profile() == profile && session.id() == id;
  };
}

auto In(Profile* profile, const std::string& space) {
  return [profile, space](const Session& session) {
    return session.profile() == profile && session.WorksIn(space);
  };
}

}  // namespace

void Register(ChromeBrowserMainParts& parts) {
  parts.AddParts(std::make_unique<Service>());
}

bool Controls(content::WebContents* contents) {
  auto* control = contents ? Control::FromWebContents(contents) : nullptr;
  return control && control->held();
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

bool TakenOver(content::WebContents* contents) {
  auto* tab = tabs::TabInterface::MaybeGetFromContents(contents);
  auto* service = Service::instance();
  if (!tab || !service) {
    return false;
  }
  const auto sessions = service->All(
      [&](const Session& session) { return session.InScope(tab); });
  for (Session* session : sessions) {
    if (auto* page = session->FindPage(contents)) {
      page->Fail("paused");
    }
    session->ShowChange();
  }
  return !sessions.empty();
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

void AttachCreated(content::WebContents* contents) {
  Control::AttachCreated(contents);
}

void AttachOpened(content::WebContents* source, content::WebContents* opened) {
  Control::AttachOpened(source, opened);
}

bool HasActors(content::BrowserContext* context) {
  auto* profile = Profile::FromBrowserContext(context);
  auto* service = Service::instance();
  return service && profile->IsRegularProfile() &&
         (service->Find([&](const Session& session) {
           return session.profile() == profile;
         }) ||
          std::ranges::any_of(LoadAll(profile), [](const Entry& entry) {
            return entry.level > Level::kRead;
          }));
}

void Enqueue(base::OnceCallback<void(base::ScopedClosureRunner turn)> ask) {
  Service::instance()->Enqueue(std::move(ask));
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
  if (!service) {
    return;
  }
  std::set<std::string> ids;
  for (Session* session : service->All(In(profile, space))) {
    ids.insert(session->id());
  }
  for (const std::string& id : ids) {
    // The next connection asks the person again.
    if (auto entry = Load(profile, id)) {
      entry->ask = true;
      Save(profile, *entry);
    }
    // Ends every connection of this agent, also in other Spaces, and refuses
    // everything that waits in its tabs.
    service->End(profile, id);
  }
}

void Continue(Profile* profile, const std::string& space) {
  for (Session* session : Service::instance()->All(In(profile, space))) {
    session->Continue();
  }
}

base::DictValue List(Profile* profile) {
  base::ListValue list;
  auto* service = Service::instance();
  for (const auto& entry : LoadAll(profile)) {
    list.Append(
        base::DictValue()
            .Set("id", entry.id)
            .Set("name", entry.name)
            .Set("level", LevelName(entry.level))
            .Set("most", LevelName(MostLevel()))
            .Set("blocked", entry.blocked())
            .Set("program",
                 entry.parent.empty() ? entry.program : entry.parent)
            .Set("last", entry.last)
            .Set("working",
                 service && service->Find(Known(profile, entry.id))));
  }
  return base::DictValue()
      .Set("list", std::move(list))
      .Set("asks", AsksNewPrograms(profile));
}

bool SetLevel(Profile* profile,
              const std::string& id,
              const std::string& level) {
  auto entry = Load(profile, id);
  const auto parsed = ParseLevel(level);
  if (!entry || entry->blocked() || !parsed || *parsed > MostLevel()) {
    return false;
  }
  const bool lower = *parsed < entry->level;
  entry->level = *parsed;
  Save(profile, *entry);
  if (*parsed > Level::kRead) {
    RestartWorkers(profile);
  }
  if (*parsed == Level::kOff) {
    Service::instance()->End(profile, id);
  } else if (lower) {
    for (Session* session : Service::instance()->All(Known(profile, id))) {
      session->Lower();
    }
  }
  return true;
}

void Remove(Profile* profile, const std::string& id) {
  Service::instance()->End(profile, id);
  Erase(profile, id);
}

void AskAgain(Profile* profile) {
  SetAsksNewPrograms(profile, true);
}

}  // namespace open_desktop::agents
