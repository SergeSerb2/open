#ifndef OPEN_AGENTS_CONTROL_H_
#define OPEN_AGENTS_CONTROL_H_

#include <deque>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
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

// A request or a form that can change something: not GET, HEAD or OPTIONS.
struct Change {
  std::string method;
  GURL url;
  url::Origin from;
};

// The last thing that the agent did. A tab shares it with the tabs that it
// opens, so a page cannot leave the check through a new tab.
struct Action : base::RefCounted<Action> {
  Action();

  std::string what;       // For example: clicked “Like”.
  bool clear = false;     // The name of the control says what it does.
  bool approved = false;  // The person allowed this action.
  bool refused = false;   // The person refused what it caused.
  bool field = false;     // It only filled a field.
  base::TimeTicks until;
  std::set<std::string> allowed;  // What the person allowed after it.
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
  // The tab whose agent acted last on the site of a shared or service worker.
  static Control* ForWorker(content::BrowserContext* context,
                            const url::Origin& origin);

  // Refuses everything that waits in the tabs of this agent.
  static void RefuseAll(const std::string& agent);

  // False while the person has the tab.
  bool Take(Session& session);
  void Continue();
  // This stays true after the agent left, until the person uses the page.
  // Then a page cannot wait for the end of the connection.
  bool held() const { return holder_ == Holder::kAgent; }
  bool paused() const { return holder_ == Holder::kPerson; }
  const std::string& agent() const { return agent_; }  // An id.
  const std::string& name() const { return name_; }
  Session* session() const { return session_.get(); }

  // The agent is about to act. For `window`, changing requests are its doing.
  void Begin(std::string what,
             bool clear,
             bool approved,
             base::TimeDelta window = base::Seconds(5));
  // The agent fills a field. One Yes to what the page sends meanwhile covers
  // the fields that follow at once.
  void BeginField(std::string what, bool clear);
  // The action is done. The window starts here.
  void Extend();
  void AddTyped(std::string text);
  // Lines for a question: what the agent typed.
  std::vector<std::string> TypedText() const;

  bool MustAsk(const Change& change) const;
  // Runs `done` later with the person's answer, or with false if the tab or its
  // page goes away. A request must hold no other way out.
  void Ask(Change change, base::OnceCallback<void(bool)> done);
  bool asking() const { return !waiting_.empty(); }
  void WhenAnswered(base::OnceClosure next);
  // Refuses everything that waits, and what the page tries after it.
  void Refuse(std::string code);
  // Ends the requests that wait, without a person's No.
  void Drop(std::string code);

  base::WeakPtr<Control> GetWeakPtr() { return weak_.GetWeakPtr(); }

 private:
  friend class content::WebContentsUserData<Control>;
  enum class Holder { kNobody, kAgent, kPerson };
  struct Waiting {
    Change change;
    base::OnceCallback<void(bool)> done;
  };

  explicit Control(content::WebContents* contents);

  void ShowQuestion(base::ScopedClosureRunner turn);
  void OnAnswer(Answer answer);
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
  std::string agent_;
  std::string name_;
  base::WeakPtr<Session> session_;
  scoped_refptr<Action> action_;

  std::deque<Waiting> waiting_;
  bool queued_ = false;
  std::unique_ptr<Prompt> prompt_;
  base::ScopedClosureRunner turn_;
  std::vector<base::OnceClosure> next_;
  // Addresses that the person refused. A page can try again much later.
  std::set<std::string> refused_;

  base::WeakPtrFactory<Control> weak_{this};
  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

// In agents.cc. True if a connected agent can use this tab.
bool InReach(content::WebContents* contents);
// Ends the running commands in this tab, and shows the change.
void TakenOver(content::WebContents* contents);
// The person answers one question at a time. `turn` ends it.
void Enqueue(base::OnceCallback<void(base::ScopedClosureRunner turn)> ask);

// Text for a question.
std::string Quote(const std::string& text);
std::string SiteName(const url::Origin& origin);

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_CONTROL_H_
