#ifndef OPEN_AGENTS_CONTROL_H_
#define OPEN_AGENTS_CONTROL_H_

#include <string>
#include <utility>

#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"

namespace open_desktop::agents {

// Who controls a tab that an agent used, or that such a tab opened. This
// belongs to the tab and not to a connection. A second connection, or a
// restart of the agent, does not undo a take-over.
class Control : public content::WebContentsObserver,
                public content::WebContentsUserData<Control> {
 public:
  ~Control() override;

  static Control& For(content::WebContents* contents);

  // False while the person has the tab.
  bool Take(const std::string& agent);
  void Continue();
  // This stays true after the agent left, until the person uses the page.
  // Then a page cannot wait for the end of the connection.
  bool held() const { return holder_ == Holder::kAgent; }
  bool paused() const { return holder_ == Holder::kPerson; }
  const std::string& agent() const { return agent_; }

  // The form throttle calls this. The agent hears about it with its next list
  // of tabs, because a page can submit long after the click.
  void SetBlocked() { blocked_ = true; }
  bool TakeBlocked() { return std::exchange(blocked_, false); }

 private:
  friend class content::WebContentsUserData<Control>;
  enum class Holder { kNobody, kAgent, kPerson };

  explicit Control(content::WebContents* contents);

  // content::WebContentsObserver:
  void DidGetUserInteraction(const blink::WebInputEvent& event) override;
  void DidStartNavigation(content::NavigationHandle* handle) override;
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
  bool blocked_ = false;
  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

// In agents.cc. True if a connected agent can use this tab.
bool InReach(content::WebContents* contents);
// Ends the running commands in this tab, and shows the change.
void TakenOver(content::WebContents* contents);

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_CONTROL_H_
