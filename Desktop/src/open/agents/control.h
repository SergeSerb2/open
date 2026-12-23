#ifndef OPEN_AGENTS_CONTROL_H_
#define OPEN_AGENTS_CONTROL_H_

#include <deque>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "open/agents/prompt.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {
class BrowserContext;
}

namespace open_desktop::agents {

class Session;

enum class Kind { kSend, kDelete };

// A request or a form that can change something: not GET, HEAD or OPTIONS.
struct Change {
  Kind kind = Kind::kSend;
  GURL url;
  url::Origin from;
  bool ping = false;    // Uses no approval, and nobody hears of its end.
  bool caused = false;  // A redirect. It belongs to the action at any time.
};

enum class Verdict { kPass, kAsk, kBlock };

// What one Yes covers: what the person saw, a few times.
struct Approval {
  Kind kind = Kind::kSend;
  url::Origin from, to;
  int uses = 1;
};

// What an agent is about to do.
struct Deed {
  Deed();
  Deed(Deed&&);
  Deed& operator=(Deed&&);
  ~Deed();

  std::string what;  // For example: clicked “Like”.
  // The browser found out what the control does, and it is harmless. False
  // for all that it could not find out.
  bool ordinary = false;
  url::Origin site;  // Of the control's frame.
  std::vector<Approval> approvals;
};

// One thing that an agent does in a tab, and all that belongs to it: who does
// it, what the person allowed, and how long requests are its doing. A tab
// shares it with the tabs that it opens, so a page cannot leave the check
// through a new tab. The next thing is a new object.
struct Action : base::RefCounted<Action> {
  explicit Action(Session& session);
  // A new action of the same agent.
  explicit Action(const Action& last);

  // The input is done. The window starts here.
  void Extend();
  void AddTyped(std::string text);

  const std::string agent;  // An id.
  const std::string name;
  const base::WeakPtr<Session> session;  // Null after the agent left.

  Deed deed;
  bool over = false;  // The person said no, or nobody waits any more.
  int questions = 0;
  base::TimeTicks until;
  std::set<url::SchemeHostPort> sites;  // Of all frames since the action.
  std::deque<std::string> typed;

 private:
  friend class base::RefCounted<Action>;
  ~Action();
};

// Who controls a tab that an agent used, or that such a tab opened, and which
// of its requests wait for the person. This belongs to the tab and not to a
// connection. A second connection, or a restart of the agent, does not undo a
// take-over or release a request.
class Control : public content::WebContentsObserver,
                public content::WebContentsUserData<Control> {
 public:
  ~Control() override;

  static Control& For(content::WebContents* contents);
  // For a request of a shared or service worker. Only the tabs of its site
  // count where an agent just acted, and the strictest one decides.
  static std::pair<Control*, Verdict> CheckWorker(
      content::BrowserContext* context,
      const url::Origin& worker,
      const Change& change);
  // Forgets requests whose page or worker is gone, and their questions.
  static void Sweep();

  // Refuses everything that waits in the tabs of this agent.
  static void RefuseAll(const std::string& agent);

  // Attaches Control to a newly created or opened WebContents from a guarded
  // opener so its requests are held from the first moment.
  static void AttachOpened(content::WebContents* source,
                           content::WebContents* opened);
  static void AttachCreated(content::WebContents* contents);

  // False while the person has the tab.
  bool Take(Session& session);
  void Continue();
  // This stays true after the agent left, until the person uses the page.
  // Then a page cannot wait for the end of the connection.
  bool held() const { return holder_ == Holder::kAgent; }
  bool paused() const { return holder_ == Holder::kPerson; }
  // True if this agent used the tab last.
  bool IsOf(const std::string& agent) const;
  // The agent just acted, so a request is its doing.
  bool recent() const {
    return held() && base::TimeTicks::Now() <= action_->until;
  }
  // One agent at a time works in a tab, until its last action cannot send
  // anything more. Nobody works in it while the action asks.
  bool Busy(const Session& session) const;
  // A command of this agent starts or ends. The end of an agent's command does
  // not end the command of the next agent.
  void SetRunning(const Session& session, bool running);

  // The agent is about to act. For `window`, changing requests are its doing.
  scoped_refptr<Action> Begin(Deed deed,
                              base::TimeDelta window = base::Seconds(5));
  // The command ended, and the approvals of its action with it. After `mute`,
  // what the page still sends ends in silence.
  static void End(Action& action, bool mute);
  // Lines for a question: what the agent typed.
  std::vector<std::string> TypedText() const;

  // Decides about one request. A pass uses up the approval that covers it.
  Verdict Check(const Change& change);
  // The person said no to this address, or to all of the action. This is for a
  // redirect on the same site, where the first request had its decision.
  bool Refuses(const Change& change) const;
  // Runs `done` later with the person's answer, or with false if the tab or its
  // page goes away. A request must hold no other way out.
  void Ask(Change change, base::OnceCallback<void(bool)> done);
  // True while the action waits for the person, here or in a tab that it
  // shares.
  bool asking() const;
  // Runs later, when the tab can be free. Then look again.
  void WhenFree(base::OnceClosure next);
  // Ends the action and everything that waits.
  void Refuse(const std::string& code);

  base::WeakPtr<Control> GetWeakPtr() { return weak_.GetWeakPtr(); }

 private:
  friend class content::WebContentsUserData<Control>;
  enum class Holder { kNobody, kAgent, kPerson };
  struct Waiting {
    Change change;
    bool shown = false;  // The question is about this request.
    base::OnceCallback<void(bool)> done;
  };

  explicit Control(content::WebContents* contents);

  struct Ruling {
    Verdict verdict;
    std::string code;                      // For the agent.
    raw_ptr<Approval> approval = nullptr;  // It covers the request.
  };
  // Changes nothing.
  Ruling Judge(const Change& change) const;
  // True if a site permission can cover it.
  bool IsOrdinary(const Change& change) const;
  void Tell(std::string code);
  void AskNext();
  void ShowQuestion(base::ScopedClosureRunner turn);
  void OnAnswer(Answer answer);
  void ClosePrompt();
  // Ends the action in all its tabs.
  static void Stop(Action& action, const std::string& code);
  // Ends the requests that wait, without a person's No.
  void Drop(std::string code);
  void RunNext();
  void AddSite(content::RenderFrameHost* frame);

  // content::WebContentsObserver:
  void DidGetUserInteraction(const blink::WebInputEvent& event) override;
  void DidStartNavigation(content::NavigationHandle* handle) override;
  void ReadyToCommitNavigation(content::NavigationHandle* handle) override;
  void DidFinishNavigation(content::NavigationHandle* handle) override;
  void DidOpenRequestedURL(content::WebContents* new_contents,
                           content::RenderFrameHost* source,
                           const GURL& url,
                           const content::Referrer& referrer,
                           WindowOpenDisposition disposition,
                           ui::PageTransition transition,
                           bool started_from_context_menu,
                           bool renderer_initiated) override;

  Holder holder_ = Holder::kNobody;
  bool running_ = false;
  scoped_refptr<Action> action_;  // Null until an agent uses the tab.

  std::deque<Waiting> waiting_;
  bool queued_ = false;
  std::unique_ptr<Prompt> prompt_;
  base::ScopedClosureRunner turn_;
  std::vector<base::OnceClosure> next_;
  // Addresses that the person refused on this page. Only an approved control
  // can still send there.
  std::set<std::string> refused_;

  base::WeakPtrFactory<Control> weak_{this};
  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

// In agents.cc. True if a connected agent can use this tab.
bool InReach(content::WebContents* contents);
// Ends the running commands in this tab, and shows the change. False if no
// agent can use the tab.
bool TakenOver(content::WebContents* contents);
// The person answers one question at a time. `turn` ends it.
void Enqueue(base::OnceCallback<void(base::ScopedClosureRunner turn)> ask);

// Text for a question.
std::string Quote(const std::string& text);
std::string SiteName(const url::Origin& origin);

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_CONTROL_H_
