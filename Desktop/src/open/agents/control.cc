#include "open/agents/control.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "open/agents/session.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/runtime_feature_state/runtime_feature_state_context.h"

namespace open_desktop::agents {
namespace {

std::vector<Control*>& Controls() {
  static base::NoDestructor<std::vector<Control*>> controls;
  return *controls;
}

// The address without the part that changes with each try.
std::string Address(const Change& change) {
  GURL::Replacements plain;
  plain.ClearQuery();
  plain.ClearRef();
  return base::StrCat(
      {change.method, " ", change.url.ReplaceComponents(plain).spec()});
}

// What one answer covers. Permission to send is no permission to delete.
std::string Scope(const Change& change) {
  return base::StrCat({change.method == "DELETE" ? "delete " : "send ",
                       url::Origin::Create(change.url).Serialize()});
}

void Later(base::OnceClosure task) {
  content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE, std::move(task));
}

}  // namespace

Action::Action() = default;
Action::~Action() = default;

WEB_CONTENTS_USER_DATA_KEY_IMPL(Control);

Control::Control(content::WebContents* contents)
    : content::WebContentsObserver(contents),
      content::WebContentsUserData<Control>(*contents),
      action_(base::MakeRefCounted<Action>()) {
  Controls().push_back(this);
}

Control::~Control() {
  std::erase(Controls(), this);
  // Nothing stays behind that waits for an answer.
  Drop("no_answer");
}

Control& Control::For(content::WebContents* contents) {
  CreateForWebContents(contents);
  return *FromWebContents(contents);
}

Control* Control::ForWorker(content::BrowserContext* context,
                            const url::Origin& origin) {
  // A worker from a data address has no site. Then every tab can be its owner.
  const auto& site = origin.GetTupleOrPrecursorTupleIfOpaque();
  Control* found = nullptr;
  for (Control* control : Controls()) {
    if (control->held() &&
        control->web_contents()->GetBrowserContext() == context &&
        (!site.IsValid() || control->action_->sites.contains(site)) &&
        (!found || found->action_->until < control->action_->until)) {
      found = control;
    }
  }
  return found;
}

void Control::RefuseAll(const std::string& agent) {
  for (Control* control : Controls()) {
    if (control->agent_ == agent) {
      control->Refuse("stopped");  // Runs no code of others. See Drop().
    }
  }
}

bool Control::Take(Session& session) {
  if (paused()) {
    return false;
  }
  holder_ = Holder::kAgent;
  agent_ = session.id();
  name_ = session.name();
  session_ = session.GetWeakPtr();
  return true;
}

void Control::Continue() {
  if (paused()) {
    holder_ = Holder::kAgent;
  }
}

// --- Actions ---

void Control::Begin(std::string what,
                    bool clear,
                    bool approved,
                    base::TimeDelta window) {
  action_->what = std::move(what);
  action_->clear = clear;
  action_->approved = approved;
  action_->refused = false;
  action_->field = false;
  action_->allowed.clear();
  action_->sites.clear();
  action_->until = base::TimeTicks::Now() + window;
  web_contents()->ForEachRenderFrameHost(
      [this](content::RenderFrameHost* frame) { AddSite(frame); });
  if (approved) {
    action_->typed.clear();
  }
}

void Control::BeginField(std::string what, bool clear) {
  std::set<std::string> allowed;
  if (action_->field && !action_->refused &&
      base::TimeTicks::Now() <= action_->until) {
    allowed = std::move(action_->allowed);
    std::erase_if(allowed, [](const std::string& scope) {
      return scope.starts_with("delete ");
    });
  }
  Begin(std::move(what), clear, /*approved=*/false);
  action_->field = true;
  action_->allowed = std::move(allowed);
}

void Control::Extend() {
  action_->until = base::TimeTicks::Now() + base::Seconds(5);
}

void Control::AddTyped(std::string text) {
  action_->typed.push_back(std::move(text));
  if (action_->typed.size() > 3) {
    action_->typed.pop_front();
  }
}

std::vector<std::string> Control::TypedText() const {
  std::vector<std::string> lines;
  for (const auto& text : action_->typed) {
    lines.push_back("The agent typed: " + Quote(text));
  }
  return lines;
}

void Control::AddSite(content::RenderFrameHost* frame) {
  action_->sites.insert(
      frame->GetLastCommittedOrigin().GetTupleOrPrecursorTupleIfOpaque());
}

// --- Requests ---

bool Control::MustAsk(const Change& change) const {
  if (!held()) {
    return false;
  }
  if (action_->refused) {
    return true;
  }
  const bool recent = base::TimeTicks::Now() <= action_->until;
  if (recent &&
      (action_->approved || action_->allowed.contains(Scope(change)))) {
    return false;
  }
  if (refused_.contains(Address(change))) {
    return true;
  }
  return recent && !(action_->clear && change.method != "DELETE" &&
                     !change.from.opaque() && session_ &&
                     session_->Allows(change.from.Serialize()));
}

void Control::Ask(Change change, base::OnceCallback<void(bool)> done) {
  if (action_->refused) {
    // The person said no to this action.
    return Later(base::BindOnce(std::move(done), false));
  }
  waiting_.push_back({std::move(change), std::move(done)});
  if (session_) {
    session_->ShowWaiting();
  }
  if (!queued_ && !prompt_) {
    queued_ = true;
    Enqueue(base::BindOnce(&Control::ShowQuestion, weak_.GetWeakPtr()));
  }
}

void Control::ShowQuestion(base::ScopedClosureRunner turn) {
  queued_ = false;
  if (waiting_.empty()) {
    return;
  }
  auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents());
  if (!tab || !tab->GetBrowserWindowInterface()) {
    return Refuse("no_answer");
  }
  const Change& change = waiting_.front().change;
  const bool deletes = change.method == "DELETE";
  const std::string from = SiteName(change.from);
  Question question;
  question.title = base::StrCat(
      {"Let “", name_, "” ", deletes ? "delete something on " : "send data to ",
       SiteName(url::Origin::Create(change.url)), "?"});
  question.text.push_back(base::StrCat(
      {"The agent ", action_->what, " on ", from, ". The page now wants to ",
       deletes ? "delete" : "send or change",
       " something. It waits for your answer."}));
  std::ranges::move(TypedText(), std::back_inserter(question.text));
  if (action_->clear && !deletes && !change.from.opaque() && session_) {
    question.remember = base::StrCat(
        {"Allow ordinary requests on ", from, " for this session"});
  }
  turn_ = std::move(turn);
  prompt_ = Prompt::Show(tab->GetBrowserWindowInterface(), question,
                         base::BindOnce(&Control::OnAnswer, weak_.GetWeakPtr()));
}

void Control::OnAnswer(Answer answer) {
  Prompt::End(std::move(prompt_));
  turn_.RunAndReset();
  if (!answer.allowed) {
    return Refuse(answer.given ? "refused" : "no_answer");
  }
  const Change shown = waiting_.front().change;
  if (answer.remember && session_) {
    session_->Allow(shown.from.Serialize());
  }
  action_->allowed.insert(Scope(shown));
  refused_.erase(Address(shown));
  // The page continues only now.
  Extend();
  std::deque<Waiting> left;
  for (auto& item : std::exchange(waiting_, {})) {
    if (MustAsk(item.change)) {
      left.push_back(std::move(item));
    } else {
      Later(base::BindOnce(std::move(item.done), true));
    }
  }
  waiting_ = std::move(left);
  if (!waiting_.empty()) {
    queued_ = true;
    return Enqueue(base::BindOnce(&Control::ShowQuestion, weak_.GetWeakPtr()));
  }
  for (auto& next : std::exchange(next_, {})) {
    Later(std::move(next));
  }
}

void Control::Refuse(std::string code) {
  if (!waiting_.empty()) {
    action_->refused = true;
    for (const auto& item : waiting_) {
      refused_.insert(Address(item.change));
    }
  }
  Drop(std::move(code));
}

void Control::Drop(std::string code) {
  if (prompt_) {
    Prompt::End(std::move(prompt_));
    turn_.RunAndReset();
  }
  if (waiting_.empty()) {
    return;
  }
  if (session_) {
    session_->SetRefusal(std::move(code));
  }
  // An answer can close this tab, so it runs later.
  for (auto& item : std::exchange(waiting_, {})) {
    Later(base::BindOnce(std::move(item.done), false));
  }
  for (auto& next : std::exchange(next_, {})) {
    Later(std::move(next));
  }
}

void Control::WhenAnswered(base::OnceClosure next) {
  next_.push_back(std::move(next));
}

// --- The tab ---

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
  Refuse("paused");
  // What the page does from here is the person's doing.
  action_->refused = false;
  action_->until = base::TimeTicks();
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

void Control::ReadyToCommitNavigation(content::NavigationHandle* handle) {
  // Page tools (WebMCP) are off for the person's own pages, and for an agent
  // that cannot use them.
  if (held() && !handle->IsSameDocument() && session_ &&
      session_->MayAct()) {
    handle->GetMutableRuntimeFeatureStateContext().SetWebMCPEnabled(true);
  }
}

void Control::DidFinishNavigation(content::NavigationHandle* handle) {
  if (!handle->HasCommitted() || handle->IsSameDocument()) {
    return;
  }
  AddSite(handle->GetRenderFrameHost());
  if (handle->IsInPrimaryMainFrame()) {
    // The page that asked is gone, and its requests with it. Nobody said no to
    // the next page.
    Drop("no_answer");
    action_->typed.clear();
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
    auto& opened = For(new_contents);
    opened.holder_ = Holder::kAgent;
    opened.agent_ = agent_;
    opened.name_ = name_;
    opened.session_ = session_;
    opened.action_ = action_;
  }
}

// --- Text ---

std::string Quote(const std::string& text) {
  return base::StrCat({"“", CleanText(text, 200), "”"});
}

std::string SiteName(const url::Origin& origin) {
  if (origin.opaque()) {
    return origin.GetTupleOrPrecursorTupleIfOpaque().IsValid()
               ? origin.GetTupleOrPrecursorTupleIfOpaque().host()
               : "an unknown site";
  }
  return base::UTF16ToUTF8(url_formatter::FormatOriginForSecurityDisplay(
      origin, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC));
}

}  // namespace open_desktop::agents
