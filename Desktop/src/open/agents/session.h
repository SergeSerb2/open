#ifndef OPEN_AGENTS_SESSION_H_
#define OPEN_AGENTS_SESSION_H_

#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "open/agents/control.h"
#include "open/agents/link.h"
#include "open/agents/page.h"
#include "open/agents/prompt.h"
#include "open/agents/store.h"

class BrowserWindowInterface;
class Profile;
namespace tabs {
class TabInterface;
}

namespace open_desktop::agents {

// One connected agent. It checks the level and the Space for every command.
class Session {
 public:
  class Delegate {
   public:
    // The person refused a new program.
    virtual void Refused(Profile* profile) = 0;
    // The connection or the permission ended. Destroys the session later.
    virtual void SessionEnded(Session* session) = 0;

   protected:
    virtual ~Delegate() = default;
  };

  Session(std::unique_ptr<Link> link, Delegate* delegate);
  ~Session();

  void End();
  // The sidebar shows other data now.
  void ShowChange();

  Profile* profile() const { return profile_.get(); }
  const std::string& id() const { return id_; }
  const std::string& name() const { return name_; }
  bool allowed() const { return allowed_; }
  bool MayAct() const { return profile_ && level() > Level::kRead; }
  // The person gave a lower level. Ends what still runs.
  void Lower();
  bool WorksIn(const std::string& space) const;
  bool WorksOn(tabs::TabInterface* tab) const;
  bool InScope(tabs::TabInterface* tab) const;
  bool paused() const { return !Paused().empty(); }
  void Continue();
  Page* FindPage(content::WebContents* contents) const;

  // What the person allowed for this connection: an origin, or a page tool.
  void Allow(std::string what) { grants_.insert(std::move(what)); }
  bool Allows(const std::string& what) const { return grants_.contains(what); }
  // Tells open-agent that the running command waits for the person.
  void ShowWaiting();
  // The next answer to the agent says that a request did not leave.
  void SetRefusal(std::string code) { refusal_ = std::move(code); }
  std::string TakeRefusal() { return std::exchange(refusal_, ""); }

  base::WeakPtr<Session> GetWeakPtr() { return weak_.GetWeakPtr(); }

 private:
  using State = base::expected<Dict, std::string>;

  void OnLine(std::string line);
  void Next();
  void Respond(int id, State result);
  void Cancel(int id, bool pressed);
  bool Runs(int id) const { return busy_ && command_ == id; }
  void Hello(const Dict& args, Reply reply);
  void Welcome(std::string key, Reply reply);
  void Enter(std::string key, Reply reply);
  void SaveUse();
  void Ask(base::ScopedClosureRunner turn);
  void OnAnswer(Answer answer);
  void ClosePrompt();

  void Dispatch(const std::string& command, const Dict& args, Reply reply);
  void ListTabs(Reply reply);
  // Null: in a new tab.
  void Open(tabs::TabInterface* tab, const Dict& args, Reply reply);
  void Go(tabs::TabInterface* tab, const std::string& to, Reply reply);
  void Arrive(content::WebContents* contents,
              std::string id,
              bool created,
              Reply reply);
  State Describe(tabs::TabInterface* tab) const;
  // Tabs of this agent that the person took over.
  std::vector<Control*> Paused() const;
  Level level() const;
  tabs::TabInterface* FindTab(const std::string& id) const;
  BrowserWindowInterface* Window() const;
  std::string EnsureSpace(BrowserWindowInterface* window);
  void SetCurrent(const std::string& id);

  std::unique_ptr<Link> link_;
  const raw_ptr<Delegate> delegate_;
  base::WeakPtr<Profile> profile_;
  std::string id_;  // Empty: a program that the person does not know yet.
  std::string name_;
  bool allowed_ = false;
  bool ended_ = false;
  bool busy_ = false;
  int command_ = 0;  // The id of the running command.
  std::string target_;  // The tab of the last command.
  std::deque<Dict> waiting_;
  std::string space_;
  std::string current_;  // The tab that the agent used last.
  std::map<std::string, std::unique_ptr<Page>> pages_;
  std::unique_ptr<Prompt> prompt_;
  base::ScopedClosureRunner turn_;
  std::set<std::string> grants_;
  std::string refusal_;
  Reply greeting_;
  base::WeakPtrFactory<Session> weak_{this};
};

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_SESSION_H_
