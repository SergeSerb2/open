#include "open/agents/control.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "open/agents/session.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/runtime_feature_state/runtime_feature_state_context.h"

namespace open_desktop::agents {
namespace {

// More questions make people say yes without reading.
constexpr int kMaxQuestions = 3;

std::vector<Control*>& Controls() {
  static base::NoDestructor<std::vector<Control*>> controls;
  return *controls;
}

// The address without the part that changes with each try.
std::string Address(const Change& change) {
  GURL::Replacements plain;
  plain.ClearQuery();
  plain.ClearRef();
  return base::StrCat({change.kind == Kind::kDelete ? "delete " : "send ",
                       change.url.ReplaceComponents(plain).spec()});
}

void Later(base::OnceClosure task) {
  content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE, std::move(task));
}

}  // namespace

Deed::Deed() = default;
Deed::Deed(Deed&&) = default;
Deed& Deed::operator=(Deed&&) = default;
Deed::~Deed() = default;

Action::Action(Session& session)
    : agent(session.id()),
      name(session.name()),
      session(session.GetWeakPtr()) {}
Action::Action(const Action& last)
    : agent(last.agent), name(last.name), session(last.session) {}
Action::~Action() = default;

void Action::Extend() {
  until = base::TimeTicks::Now() + base::Seconds(5);
}

void Action::AddTyped(std::string text) {
  typed.push_back(std::move(text));
  if (typed.size() > 3) {
    typed.pop_front();
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(Control);

Control::Control(content::WebContents* contents)
    : content::WebContentsObserver(contents),
      content::WebContentsUserData<Control>(*contents) {
  Controls().push_back(this);
  // Documents loaded before Control started have no HoldingFactory. Evict
  // cached back/forward entries, cancel prerenders, and keep every existing
  // document in this tab out of the back/forward cache.
  contents->GetController().GetBackForwardCache().Flush();
  contents->CancelAllPrerendering();
  contents->ForEachRenderFrameHost([](content::RenderFrameHost* frame) {
    content::BackForwardCache::DisableForRenderFrameHost(
        frame,
        content::BackForwardCache::DisabledReason(
            content::BackForwardCache::DisabledSource::kEmbedder, 0,
            "OpenAgentControl", "", "masked"));
  });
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

std::pair<Control*, Verdict> Control::CheckWorker(
    content::BrowserContext* context,
    const url::Origin& worker,
    const Change& change) {
  // A worker from a data address has no site. Then every tab can be its owner.
  const auto& site = worker.GetTupleOrPrecursorTupleIfOpaque();
  Control* strictest = nullptr;
  for (Control* control : Controls()) {
    if (control->recent() &&
        control->web_contents()->GetBrowserContext() == context &&
        (!site.IsValid() || control->action_->sites.contains(site)) &&
        (!strictest || control->Judge(change).verdict >
                           strictest->Judge(change).verdict)) {
      strictest = control;
    }
  }
  // Only this one hears of the request, and only its approval is used up.
  return {strictest, strictest ? strictest->Check(change) : Verdict::kPass};
}

void Control::Sweep() {
  for (Control* control : Controls()) {
    std::erase_if(control->waiting_, [](const Waiting& item) {
      return item.done.IsCancelled();
    });
    if (control->prompt_ &&
        std::ranges::none_of(control->waiting_, &Waiting::shown)) {
      control->ClosePrompt();
      control->AskNext();
    } else if (control->waiting_.empty()) {
      control->RunNext();
    }
  }
}

void Control::RefuseAll(const std::string& agent) {
  for (Control* control : Controls()) {
    if (control->IsOf(agent)) {
      control->Refuse("stopped");  // Runs no code of others. See Drop().
    }
  }
}

void Control::AttachOpened(content::WebContents* source,
                           content::WebContents* opened) {
  if (!source || !opened || source == opened) {
    return;
  }
  auto* control = FromWebContents(source);
  if (!control || !control->held()) {
    return;
  }
  auto& child = For(opened);
  if (!child.paused()) {
    child.holder_ = Holder::kAgent;
    child.action_ = control->action_;
  }
}

void Control::AttachCreated(content::WebContents* contents) {
  if (!contents) {
    return;
  }
  content::WebContents* opener =
      contents->GetFirstWebContentsInLiveOriginalOpenerChain();
  if (!opener) {
    if (auto* rfh = contents->GetOpener()) {
      opener = content::WebContents::FromRenderFrameHost(rfh);
    }
  }
  AttachOpened(opener, contents);
}

bool Control::Take(Session& session) {
  if (paused()) {
    return false;
  }
  holder_ = Holder::kAgent;
  if (!action_ || action_->session.get() != &session) {
    auto next = base::MakeRefCounted<Action>(session);
    if (action_) {
      // A new connection releases nothing.
      next->over = action_->over;
      next->typed = action_->typed;
    }
    action_ = std::move(next);
  }
  return true;
}

void Control::Continue() {
  if (paused()) {
    holder_ = Holder::kAgent;
  }
}

bool Control::IsOf(const std::string& agent) const {
  return action_ && action_->agent == agent;
}

bool Control::asking() const {
  return std::ranges::any_of(Controls(), [this](const Control* control) {
    return control->action_ == action_ && !control->waiting_.empty();
  });
}

bool Control::Busy(const Session& session) const {
  return asking() || (action_ && action_->session.get() != &session &&
                      (running_ || recent()));
}

void Control::SetRunning(const Session& session, bool running) {
  if (action_ && action_->session.get() == &session) {
    running_ = running;
    if (!running) {
      RunNext();
    }
  }
}

// --- Actions ---

scoped_refptr<Action> Control::Begin(Deed deed, base::TimeDelta window) {
  auto next = base::MakeRefCounted<Action>(*action_);
  if (deed.approvals.empty()) {
    next->typed = action_->typed;  // Nobody has read it yet.
  }
  next->deed = std::move(deed);
  next->until = base::TimeTicks::Now() + window;
  // None of these tabs asks. See Busy().
  for (Control* control : Controls()) {
    if (control != this && control->action_ == action_) {
      control->action_ = next;
    }
  }
  action_ = next;
  web_contents()->ForEachRenderFrameHost(
      [this](content::RenderFrameHost* frame) { AddSite(frame); });
  return next;
}

void Control::End(Action& action, bool mute) {
  action.deed.approvals.clear();
  action.Extend();
  if (mute) {
    Stop(action, "cancelled");
  }
}

void Control::Stop(Action& action, const std::string& code) {
  action.over = true;
  action.deed.approvals.clear();
  for (Control* control : Controls()) {
    if (control->action_.get() == &action) {
      control->Drop(code);
    }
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

bool Control::Refuses(const Change& change) const {
  return held() && (action_->over || refused_.contains(Address(change)));
}

Verdict Control::Check(const Change& change) {
  Ruling ruling = Judge(change);
  if (ruling.approval) {
    --ruling.approval->uses;
  }
  if (!ruling.code.empty()) {
    Tell(std::move(ruling.code));
  }
  return ruling.verdict;
}

Control::Ruling Control::Judge(const Change& change) const {
  if (!held()) {
    return {Verdict::kPass};
  }
  Action& action = *action_;
  if (action.over) {
    return {Verdict::kBlock};
  }
  const bool recent = change.caused || this->recent();
  if (recent && !change.ping) {
    const auto to = url::Origin::Create(change.url);
    const auto approval =
        std::ranges::find_if(action.deed.approvals, [&](const Approval& item) {
          return item.uses > 0 && item.kind == change.kind &&
                 item.from == change.from && item.to == to;
        });
    if (approval != action.deed.approvals.end()) {
      return {Verdict::kPass, "", &*approval};
    }
  }
  if (Refuses(change)) {
    return {Verdict::kBlock, recent && !change.ping ? "refused" : ""};
  }
  if (!recent || (IsOrdinary(change) && action.session &&
                  action.session->Allows(change.from.Serialize()))) {
    return {Verdict::kPass};
  }
  if (change.ping) {
    return {Verdict::kBlock};  // Not worth a question.
  }
  if (action.questions >= kMaxQuestions) {
    return {Verdict::kBlock, "asked_too_often"};
  }
  return {Verdict::kAsk};
}

bool Control::IsOrdinary(const Change& change) const {
  return action_->deed.ordinary && change.kind == Kind::kSend &&
         !change.from.opaque() && change.from == action_->deed.site &&
         change.from == url::Origin::Create(change.url);
}

void Control::Tell(std::string code) {
  if (action_->session) {
    action_->session->SetRefusal(std::move(code));
  }
}

void Control::Ask(Change change, base::OnceCallback<void(bool)> done) {
  waiting_.push_back({.change = std::move(change), .done = std::move(done)});
  if (action_->session) {
    action_->session->ShowWaiting();
  }
  AskNext();
}

void Control::AskNext() {
  if (waiting_.empty()) {
    RunNext();
  } else if (!queued_ && !prompt_) {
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
  ++action_->questions;
  // The answer covers what the question shows: requests of one kind from one
  // site to one other, or one DELETE.
  const Change first = waiting_.front().change;
  const auto to = url::Origin::Create(first.url);
  const bool deletes = first.kind == Kind::kDelete;
  int count = 0;
  for (auto& item : waiting_) {
    item.shown = item.change.kind == first.kind &&
                 item.change.from == first.from &&
                 url::Origin::Create(item.change.url) == to &&
                 !(deletes && count);
    count += item.shown;
  }
  const std::string from = SiteName(first.from);
  Question question;
  question.title = base::StrCat(
      {"Let “", action_->name, "” ", deletes ? "delete something on " : "send data to ",
       SiteName(to), "?"});
  question.text.push_back(
      base::StrCat({"The agent ", action_->deed.what, ". Then a page of ", from,
                    " wanted to ", deletes ? "delete" : "send or change",
                    " something. It waits for your answer."}));
  question.text.push_back(
      count == 1
          ? base::StrCat({"Your answer is for one request: ",
                          Quote(base::StrCat({SiteName(to),
                                              first.url.path()}))})
          : base::StrCat({"Your answer is for the ",
                          base::NumberToString(count),
                          " requests that wait now."}));
  std::ranges::move(TypedText(), std::back_inserter(question.text));
  if (IsOrdinary(first) && action_->session) {
    question.remember = base::StrCat(
        {"Allow ordinary requests on ", from, " for this session"});
  }
  turn_ = std::move(turn);
  prompt_ = Prompt::Show(tab->GetBrowserWindowInterface(), question,
                         base::BindOnce(&Control::OnAnswer, weak_.GetWeakPtr()));
}

void Control::OnAnswer(Answer answer) {
  ClosePrompt();
  if (!answer.allowed) {
    return Refuse(answer.given ? "refused" : "no_answer");
  }
  // The person can move the tab away while the question is open.
  auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents());
  if (action_->session && !(tab && action_->session->InScope(tab))) {
    return Refuse("no_tab");
  }
  std::deque<Waiting> items = std::exchange(waiting_, {});
  if (answer.remember && action_->session) {
    const auto shown = std::ranges::find_if(items, &Waiting::shown);
    if (shown != items.end()) {
      action_->session->Allow(shown->change.from.Serialize());
    }
  }
  // The page continues only now.
  action_->Extend();
  for (auto& item : items) {
    const Verdict verdict =
        item.shown ? Verdict::kPass : Check(item.change);
    if (verdict == Verdict::kAsk) {
      waiting_.push_back(std::move(item));
    } else {
      Later(base::BindOnce(std::move(item.done), verdict == Verdict::kPass));
    }
  }
  AskNext();
}

void Control::Refuse(const std::string& code) {
  if (code == "refused") {
    for (const auto& item : waiting_) {
      if (item.shown) {
        refused_.insert(Address(item.change));
      }
    }
  }
  Stop(*action_, code);
}

void Control::Drop(std::string code) {
  ClosePrompt();
  if (!waiting_.empty()) {
    Tell(std::move(code));
  }
  // An answer can close this tab, so it runs later.
  for (auto& item : std::exchange(waiting_, {})) {
    Later(base::BindOnce(std::move(item.done), false));
  }
  RunNext();
}

void Control::ClosePrompt() {
  if (prompt_) {
    Prompt::End(std::move(prompt_));
    turn_.RunAndReset();
  }
}

void Control::WhenFree(base::OnceClosure next) {
  for (Control* control : Controls()) {
    if (control->action_ == action_ &&
        (control->running_ || !control->waiting_.empty())) {
      return control->next_.push_back(std::move(next));
    }
  }
  content::GetUIThreadTaskRunner({})->PostDelayedTask(
      FROM_HERE, std::move(next), action_->until - base::TimeTicks::Now());
}

void Control::RunNext() {
  for (auto& next : std::exchange(next_, {})) {
    Later(std::move(next));
  }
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
  Drop("paused");
  // What the page does from here is the person's doing.
  action_ = base::MakeRefCounted<Action>(*action_);
  refused_.clear();
  holder_ = Holder::kPerson;
  if (!TakenOver(web_contents())) {
    holder_ = Holder::kNobody;  // No agent can come here any more.
  }
}

void Control::DidStartNavigation(content::NavigationHandle* handle) {
  // The person goes somewhere else after the agent left.
  if (held() && handle->IsInPrimaryMainFrame() &&
      !handle->IsRendererInitiated() && !InReach(web_contents())) {
    holder_ = Holder::kNobody;
  }
}

void Control::ReadyToCommitNavigation(content::NavigationHandle* handle) {
  // The old page cancels its requests when it learns of the new one, and then
  // nothing waits any more that the agent could hear of.
  if (action_ && handle->IsInPrimaryMainFrame() && !handle->IsSameDocument()) {
    Drop("no_answer");
  }
  // Page tools (WebMCP) are off for the person's own pages, and for an agent
  // that cannot use them.
  if (held() && !handle->IsSameDocument() && action_->session &&
      action_->session->MayAct()) {
    handle->GetMutableRuntimeFeatureStateContext().SetWebMCPEnabled(true);
  }
}

void Control::DidFinishNavigation(content::NavigationHandle* handle) {
  if (!action_ || !handle->HasCommitted() || handle->IsSameDocument()) {
    return;
  }
  AddSite(handle->GetRenderFrameHost());
  if (handle->IsPost()) {
    action_->deed.approvals.clear();  // The form that the person allowed.
  }
  if (handle->IsInPrimaryMainFrame()) {
    // The page that asked is gone, and its requests with it.
    Drop("no_answer");
    action_->deed.approvals.clear();
    action_->typed.clear();
    if (!handle->IsRendererInitiated()) {
      // The agent opened an address. That is not what the old page did.
      action_ = base::MakeRefCounted<Action>(*action_);
      refused_.clear();
    }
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
  AttachOpened(web_contents(), new_contents);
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
