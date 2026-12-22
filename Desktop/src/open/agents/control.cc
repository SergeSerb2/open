#include "open/agents/control.h"

#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_input_event.h"

namespace open_desktop::agents {

WEB_CONTENTS_USER_DATA_KEY_IMPL(Control);

Control::Control(content::WebContents* contents)
    : content::WebContentsObserver(contents),
      content::WebContentsUserData<Control>(*contents) {}

Control::~Control() = default;

Control& Control::For(content::WebContents* contents) {
  CreateForWebContents(contents);
  return *FromWebContents(contents);
}

bool Control::Take(const std::string& agent) {
  if (paused()) {
    return false;
  }
  holder_ = Holder::kAgent;
  agent_ = agent;
  return true;
}

void Control::Continue() {
  if (paused()) {
    holder_ = Holder::kAgent;
  }
}

void Control::DidGetUserInteraction(const blink::WebInputEvent& event) {
  using Type = blink::WebInputEvent::Type;
  const auto type = event.GetType();
  // Scrolling is watching. A click or a key is taking over.
  if (!held() ||
      (event.GetModifiers() & blink::WebInputEvent::kFromDebugger) ||
      (type != Type::kMouseDown && type != Type::kRawKeyDown &&
       type != Type::kTouchStart)) {
    return;
  }
  if (!InReach(web_contents())) {
    holder_ = Holder::kNobody;
    return;
  }
  holder_ = Holder::kPerson;
  TakenOver(web_contents());
}

void Control::DidStartNavigation(content::NavigationHandle* handle) {
  // The person goes somewhere else after the agent left.
  if (held() && handle->IsInPrimaryMainFrame() &&
      !handle->IsRendererInitiated() && !InReach(web_contents())) {
    holder_ = Holder::kNobody;
  }
}

void Control::DidOpenRequestedURL(content::WebContents* new_contents,
                                  content::RenderFrameHost*,
                                  const GURL&,
                                  const content::Referrer&,
                                  WindowOpenDisposition,
                                  ui::PageTransition,
                                  bool,
                                  bool) {
  if (held()) {
    For(new_contents).Take(agent_);
  }
}

}  // namespace open_desktop::agents
