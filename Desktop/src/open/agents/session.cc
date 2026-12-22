#include "open/agents/session.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/agents/guard.h"
#include "open/sidebar_store.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace open_desktop::agents {
namespace {

using Window = BrowserWindowInterface;
using ModelTab = tabs::TabInterface;

constexpr int kVersion = 1;
constexpr size_t kMaxWaiting = 8;
constexpr size_t kMaxUrl = 8192;

struct Command {
  std::string_view name;
  Level level;
};
constexpr Command kCommands[] = {
    {"tabs", Level::kRead},      {"open", Level::kRead},
    {"go", Level::kRead},        {"state", Level::kRead},
    {"close", Level::kRead},     {"tree", Level::kRead},
    {"node", Level::kRead},      {"value", Level::kRead},
    {"scroll", Level::kRead},    {"shot", Level::kRead},
    {"site", Level::kInteract},  {"click", Level::kInteract},
    {"type", Level::kInteract},  {"key", Level::kInteract},
    {"select", Level::kInteract}, {"download", Level::kInteract},
    {"upload", Level::kInteract}, {"call", Level::kInteract},
    {"cookies", Level::kFull},
};

std::string Text(const Dict& args, std::string_view key) {
  const auto* text = args.FindString(key);
  return text ? *text : std::string();
}

// A window whose sidebar the person sees. Never private, never a Little window.
bool IsPersonsWindow(Window* window) {
  if (window->GetType() != Window::TYPE_NORMAL ||
      !window->GetProfile()->IsRegularProfile() ||
      window->IsDeleteScheduled()) {
    return false;
  }
  const auto& spaces = WindowSpaces::From(window);
  return spaces.synced() && !spaces.little() && !spaces.closing();
}

Window* FindWindow(Profile* profile) {
  Window* found = nullptr;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](Window* window) {
        if ((!profile || window->GetProfile() == profile) &&
            IsPersonsWindow(window)) {
          found = window;
        }
        return !found;
      },
      BrowserCollection::Order::kActivation);
  return found;
}

// Waits until a page has loaded, failed, or taken 20 seconds.
class Arrival : public content::WebContentsObserver {
 public:
  using Done = base::OnceCallback<void(std::string error)>;
  static void Wait(content::WebContents* contents, Done done) {
    new Arrival(contents, std::move(done));
  }

 private:
  Arrival(content::WebContents* contents, Done done)
      : content::WebContentsObserver(contents), done_(std::move(done)) {
    limit_.Start(FROM_HERE, base::Seconds(20),
                 base::BindOnce(&Arrival::OnLimit, base::Unretained(this)));
  }

  // A page that still loads is useful to the agent. Describe() says so.
  void OnLimit() {
    if (committed_) {
      return Finish("");
    }
    web_contents()->Stop();  // The tab stays where it was.
    Finish("navigation_failed");
  }

  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!handle->IsInPrimaryMainFrame()) {
      return;
    }
    if (handle->IsSameDocument()) {
      return Finish("");
    }
    if (handle->IsErrorPage() || !handle->HasCommitted()) {
      return Finish("navigation_failed");
    }
    committed_ = true;
    if (!web_contents()->IsLoading()) {
      Finish("");
    }
  }
  void DidStopLoading() override {
    if (committed_) {
      Finish("");
    }
  }
  void WebContentsDestroyed() override { Finish("no_tab"); }

  void Finish(std::string error) {
    Observe(nullptr);
    limit_.Stop();
    if (done_) {
      content::GetUIThreadTaskRunner({})->PostTask(
          FROM_HERE, base::BindOnce(std::move(done_), std::move(error)));
      content::GetUIThreadTaskRunner({})->DeleteSoon(FROM_HERE, this);
    }
  }

  Done done_;
  bool committed_ = false;
  base::OneShotTimer limit_;
};

}  // namespace

Session::Session(std::unique_ptr<Link> link, Delegate* delegate)
    : link_(std::move(link)), delegate_(delegate) {
  link_->Start(
      base::BindRepeating(&Session::OnLine, weak_.GetWeakPtr()),
      base::BindOnce(&Session::End, weak_.GetWeakPtr()));
}

Session::~Session() = default;

// --- The connection ---

void Session::OnLine(std::string line) {
  if (ended_) {
    return;
  }
  auto request = base::JSONReader::ReadDict(line, base::JSON_PARSE_RFC);
  if (!request || waiting_.size() >= kMaxWaiting) {
    return End();
  }
  if (Text(*request, "cmd") == "cancel") {
    return Cancel(request->FindInt("id").value_or(0), /*pressed=*/false);
  }
  waiting_.push_back(std::move(*request));
  Next();
}

void Session::Next() {
  if (busy_ || ended_ || waiting_.empty()) {
    return;
  }
  const Dict request = std::move(waiting_.front());
  waiting_.pop_front();
  const auto id = request.FindInt("id");
  const auto* command = request.FindString("cmd");
  if (!id || !command) {
    return End();
  }
  busy_ = true;
  command_ = *id;
  const auto* given = request.FindDict("args");
  const Dict args = given ? given->Clone() : Dict();
  Reply reply =
      base::BindOnce(&Session::Respond, weak_.GetWeakPtr(), *id);
  if (allowed_) {
    Dispatch(*command, args, std::move(reply));
  } else if (*command == "hello") {
    Hello(args, std::move(reply));
  } else {
    End();
  }
}

// Nobody waits for the running command any more. This only takes back: it
// closes the command's question and refuses what waited for the answer.
void Session::Cancel(int id, bool pressed) {
  if (!Runs(id)) {
    return;
  }
  if (greeting_) {
    ClosePrompt();
    return std::move(greeting_).Run(base::unexpected("cancelled"));
  }
  if (!allowed_) {
    return;  // The person just said yes. The answer has the key.
  }
  const auto page = pages_.find(target_);
  if (page != pages_.end() && page->second->pressing() && !pressed) {
    // What reached the page is not undone, so the button also goes up.
    content::GetUIThreadTaskRunner({})->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&Session::Cancel, weak_.GetWeakPtr(), id,
                       /*pressed=*/true),
        base::Milliseconds(100));
    return;
  }
  if (auto* tab = FindTab(target_)) {
    // Another agent's question in this tab stays.
    auto* control = Control::FromWebContents(tab->GetContents());
    if (control && control->AsksFor(*this)) {
      control->Refuse("cancelled");
      TakeRefusal();  // The next command has nothing to do with it.
    }
  }
  if (page != pages_.end()) {
    page->second->Fail("cancelled");
  }
  Respond(id, base::unexpected("cancelled"));
}

void Session::Respond(int id, State result) {
  if (!Runs(id)) {
    return;  // It was cancelled.
  }
  Dict message;
  message.Set("id", id);
  if (result.has_value()) {
    message.Set("result", std::move(*result));
  } else {
    message.Set("error", std::move(result.error()));
  }
  link_->Send(base::WriteJson(message).value_or("") + "\n");
  busy_ = false;
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&Session::Next, weak_.GetWeakPtr()));
}

void Session::ShowWaiting() {
  if (busy_) {
    link_->Send(base::WriteJson(Dict().Set("id", command_).Set("waiting", true))
                    .value_or("") +
                "\n");
  }
}

void Session::End() {
  if (std::exchange(ended_, true)) {
    return;
  }
  weak_.InvalidateWeakPtrs();
  ClosePrompt();
  pages_.clear();
  if (std::exchange(allowed_, false)) {
    SaveUse();
    ShowChange();
  }
  // Closes the connection. open-agent reports `stopped`.
  content::GetUIThreadTaskRunner({})->DeleteSoon(FROM_HERE, std::move(link_));
  delegate_->SessionEnded(this);
}

// --- Permission ---

void Session::Hello(const Dict& args, Reply reply) {
  name_ = CleanText(Text(args, "name"), 40);
  if (name_.empty() || args.FindInt("version") != kVersion) {
    return End();
  }
  greeting_ = std::move(reply);
  // A greeting without an answer can come before this one.
  id_.clear();
  profile_.reset();
  // Each profile gave its own key.
  std::vector<std::string> hashes;
  if (const auto* keys = args.FindList("keys")) {
    for (const auto& key : *keys) {
      if (key.is_string()) {
        hashes.push_back(HashKey(key.GetString()));
      }
    }
  }
  auto* window = FindWindow(nullptr);
  auto profiles = g_browser_process->profile_manager()->GetLoadedProfiles();
  if (window) {
    // An agent can have a key for each profile. The one in front counts.
    std::ranges::stable_partition(profiles, [&](Profile* profile) {
      return profile == window->GetProfile();
    });
  }
  for (Profile* profile : profiles) {
    for (const auto& entry : LoadAll(profile)) {
      if (entry.blocked() ||
          !std::ranges::contains(hashes, entry.key)) {
        continue;
      }
      if (entry.level == Level::kOff) {
        return std::move(greeting_).Run(base::unexpected("not_allowed"));
      }
      // The key says who this is, whatever name it sends today.
      profile_ = profile->GetWeakPtr();
      id_ = entry.id;
      name_ = entry.name;
      if (!entry.ask) {
        return Welcome("", std::move(greeting_));
      }
      ShowWaiting();
      return Enqueue(base::BindOnce(&Session::Ask, weak_.GetWeakPtr()));
    }
  }
  if (!window) {
    return std::move(greeting_).Run(base::unexpected("no_window"));
  }
  profile_ = window->GetProfile()->GetWeakPtr();
  const std::string program = link_->program().AsUTF8Unsafe();
  const std::string parent = link_->parent_program().AsUTF8Unsafe();
  // Many agents run in the same program, such as node. One refusal blocks one
  // name there, and a second one blocks them all.
  // Without both paths nobody knows which program it is.
  int refusals = 0;
  for (const auto& entry : LoadAll(profile_.get())) {
    if (entry.blocked() && !program.empty() && !parent.empty() &&
        entry.program == program && entry.parent == parent &&
        (LookAlike(entry.name, name_) ||
         // Without the number that Ask() gives to a name in use.
         LookAlike(entry.name.substr(0, entry.name.rfind(" (")), name_) ||
         ++refusals == 2)) {
      return std::move(greeting_).Run(base::unexpected("not_allowed"));
    }
  }
  if (!AsksNewPrograms(profile_.get())) {
    return std::move(greeting_).Run(base::unexpected("not_asking"));
  }
  ShowWaiting();
  Enqueue(base::BindOnce(&Session::Ask, weak_.GetWeakPtr()));
}

void Session::Ask(base::ScopedClosureRunner turn) {
  if (!greeting_) {
    return;  // It was cancelled.
  }
  auto* window = Window();
  if (!window) {
    return std::move(greeting_).Run(base::unexpected("no_window"));
  }
  Question question;
  question.levels = true;
  if (!id_.empty()) {
    question.title = base::StrCat({"Let “", name_, "” use Open again?"});
    question.text.push_back("You stopped this agent before.");
  } else {
    // A second refusal can come while this program waits for its turn.
    if (!AsksNewPrograms(profile_.get())) {
      return std::move(greeting_).Run(base::unexpected("not_asking"));
    }
    const auto entries = LoadAll(profile_.get());
    const bool taken = std::ranges::any_of(entries, [&](const Entry& entry) {
      return !entry.blocked() && LookAlike(entry.name, name_);
    });
    if (taken) {
      question.title = base::StrCat(
          {"Another program calls itself “", name_, "”. Let it use Open?"});
      question.text.push_back(
          "It is not the agent that you allowed before. Your answer does not "
          "change that agent.");
      const std::string name = name_;
      int number = 2;
      do {
        name_ = base::StrCat({name, " (", base::NumberToString(number++), ")"});
      } while (std::ranges::contains(entries, name_, &Entry::name));
    } else {
      question.title = base::StrCat({"Let “", name_, "” use Open?"});
      question.text.push_back(
          "Any program can use any name. Allow this only if you just started "
          "this agent.");
    }
  }
  question.text.push_back(
      "It gets its own Space and works there with your sign-ins. You can "
      "watch it, take over or stop it at any time.");
  question.text.push_back(
      MostLevel() > Level::kRead
          ? "Open asks you each time before it buys, sends or deletes "
            "something. Settings > Agents says what Open cannot see."
          : "It can only read in this version of Open.");
  question.text.push_back(
      base::StrCat({"Program: ", CleanText(link_->program().AsUTF8Unsafe(), 200),
                    ". Started by: ",
                    CleanText(link_->parent_program().AsUTF8Unsafe(), 200)}));
  turn_ = std::move(turn);
  prompt_ = Prompt::Show(window, question,
                         base::BindOnce(&Session::OnAnswer, weak_.GetWeakPtr()));
}

void Session::OnAnswer(Answer answer) {
  if (!greeting_) {
    return;  // It was cancelled.
  }
  ClosePrompt();
  if (!profile_) {
    return End();
  }
  if (!answer.given) {
    return std::move(greeting_).Run(base::unexpected("no_answer"));
  }
  Entry entry = Load(profile_.get(), id_).value_or(Entry());
  const bool known = !id_.empty();
  if (!known) {
    entry.id = NewId();
    entry.name = name_;
  }
  entry.level = answer.allowed ? answer.level : Level::kOff;
  entry.ask = false;
  entry.program = link_->program().AsUTF8Unsafe();
  entry.parent = link_->parent_program().AsUTF8Unsafe();
  entry.last = base::Time::Now().InMillisecondsFSinceUnixEpoch();
  const std::string key = answer.allowed && !known ? NewKey() : std::string();
  if (!key.empty()) {
    entry.key = HashKey(key);
  }
  // Without both paths, a block would hit any other unknown program.
  if (answer.allowed || known ||
      (!entry.program.empty() && !entry.parent.empty())) {
    Save(profile_.get(), entry);
  }
  if (answer.allowed) {
    if (entry.level > Level::kRead) {
      RestartWorkers(profile_.get());
    }
    id_ = entry.id;
    return Welcome(key, std::move(greeting_));
  }
  if (!known) {
    delegate_->Refused(profile_.get());
  }
  std::move(greeting_).Run(base::unexpected("not_allowed"));
}

void Session::ClosePrompt() {
  if (prompt_) {
    Prompt::End(std::move(prompt_));
    turn_.RunAndReset();
  }
}

void Session::Welcome(std::string key, Reply reply) {
  // Before the sidebar is loaded, the agent's Space looks deleted.
  SidebarStore::For(profile_.get())
      ->WhenSettled(base::BindOnce(&Session::Enter, weak_.GetWeakPtr(),
                                   std::move(key), std::move(reply)));
}

void Session::Enter(std::string key, Reply reply) {
  auto* window = Window();
  if (!window) {
    return std::move(reply).Run(base::unexpected("no_window"));
  }
  if (EnsureSpace(window).empty()) {
    return std::move(reply).Run(base::unexpected("sidebar_locked"));
  }
  allowed_ = true;
  SaveUse();
  Dict result;
  if (!key.empty()) {
    result.Set("key", key);
  }
  std::move(reply).Run(std::move(result));
  ShowChange();
}

void Session::SaveUse() {
  // Settings shows the time, and watches this preference.
  auto entry = profile_ ? Load(profile_.get(), id_) : std::nullopt;
  if (entry) {
    entry->last = base::Time::Now().InMillisecondsFSinceUnixEpoch();
    Save(profile_.get(), *entry);
  }
}

// --- Scope ---

Level Session::level() const {
  const auto entry = Load(profile_.get(), id_);
  return entry ? entry->level : Level::kOff;
}

BrowserWindowInterface* Session::Window() const {
  return profile_ ? FindWindow(profile_.get()) : nullptr;
}

std::string Session::EnsureSpace(BrowserWindowInterface* window) {
  auto& spaces = WindowSpaces::From(window);
  auto entry = Load(profile_.get(), id_).value_or(Entry());
  if (entry.space.empty() || !spaces.Find(entry.space)) {
    if (!SidebarStore::For(profile_.get())->Refusal().empty()) {
      return "";
    }
    entry.space = spaces.Create(window, name_, std::nullopt);
    Save(profile_.get(), entry);
    spaces.NotifyChanged();
    spaces.NotifyPeers(window);
  }
  space_ = entry.space;
  return space_;
}

bool Session::InScope(ModelTab* tab) const {
  auto* window = tab->GetBrowserWindowInterface();
  if (!window || !profile_ || window->GetProfile() != profile_.get() ||
      !IsPersonsWindow(window)) {
    return false;
  }
  const auto& data = OpenTabData::From(tab);
  return !data.lock_tab() && !data.parent() &&
         data.kind() != TabKind::kEssential &&
         !WindowSpaces::From(window).Locked(data.space()) &&
         (data.space() == space_ || level() == Level::kFull);
}

ModelTab* Session::FindTab(const std::string& id) const {
  auto* tab = OpenTabData::Find(id);
  return tab && InScope(tab) ? tab : nullptr;
}

bool Session::WorksIn(const std::string& space) const {
  if (space == space_) {
    return true;
  }
  auto* tab = OpenTabData::Find(current_);
  return tab && OpenTabData::From(tab).space() == space;
}

bool Session::WorksOn(ModelTab* tab) const {
  return pages_.contains(current_) && OpenTabData::Id(tab) == current_;
}

std::vector<Control*> Session::Paused() const {
  std::vector<Control*> paused;
  if (auto* window = Window()) {
    for (auto* tab : SidebarTabs(window)) {
      auto* control = Control::FromWebContents(tab->GetContents());
      if (control && control->paused() && InScope(tab) &&
          (control->agent() == id_ ||
           pages_.contains(OpenTabData::Id(tab)))) {
        paused.push_back(control);
      }
    }
  }
  return paused;
}

void Session::Lower() {
  for (const auto& page : pages_) {
    page.second->Fail(MayAct() ? "needs_full" : "needs_interact");
  }
}

void Session::Continue() {
  for (auto* control : Paused()) {
    control->Continue();
  }
  ShowChange();
}

Page* Session::FindPage(content::WebContents* contents) const {
  for (const auto& page : pages_) {
    if (page.second->web_contents() == contents) {
      return page.second.get();
    }
  }
  return nullptr;
}

void Session::ShowChange() {
  if (auto* window = Window()) {
    WindowSpaces::From(window).NotifyChanged();
    WindowSpaces::From(window).NotifyPeers(window);
  }
}

void Session::SetCurrent(const std::string& id) {
  if (std::exchange(current_, id) != id) {
    ShowChange();
  }
}

// --- Commands ---

void Session::Dispatch(const std::string& command,
                       const Dict& args,
                       Reply reply) {
  const auto* known = std::ranges::find(kCommands, command, &Command::name);
  if (known == std::end(kCommands)) {
    return std::move(reply).Run(base::unexpected("invalid_arguments"));
  }
  const Level now = profile_ ? level() : Level::kOff;
  if (now == Level::kOff) {
    return End();
  }
  if (known->level > MostLevel()) {
    return std::move(reply).Run(base::unexpected("read_only"));
  }
  if (now < known->level) {
    return std::move(reply).Run(base::unexpected(
        known->level == Level::kFull ? "needs_full" : "needs_interact"));
  }
  // A page can send something some time after the click that caused it.
  if (std::string refusal = TakeRefusal(); !refusal.empty()) {
    return std::move(reply).Run(base::unexpected(std::move(refusal)));
  }
  const std::string id = Text(args, "tab");
  target_ = id;
  if (command == "tabs") {
    return ListTabs(std::move(reply));
  }
  auto* tab = FindTab(id);
  if (command == "open" && id.empty()) {
    return Open(nullptr, args, std::move(reply));
  }
  if (!tab) {
    return std::move(reply).Run(base::unexpected("no_tab"));
  }
  if (command == "state") {
    return std::move(reply).Run(Describe(tab));
  }
  auto* contents = tab->GetContents();
  // Nothing else happens in a tab that waits for the person, or where another
  // agent's command runs.
  if (auto& control = Control::For(contents); control.Busy(*this)) {
    if (control.asking()) {
      ShowWaiting();
    }
    return control.WhenFree(base::BindOnce(
        [](base::WeakPtr<Session> session, int id, std::string command,
           Dict args, Reply reply) {
          if (session && session->Runs(id)) {
            session->Dispatch(command, args, std::move(reply));
          }
        },
        weak_.GetWeakPtr(), command_, command, args.Clone(),
        std::move(reply)));
  }
  if (command == "open") {
    return Open(tab, args, std::move(reply));
  }
  auto& page = pages_[id];
  if (!page || page->web_contents() != contents) {
    page = std::make_unique<Page>(contents);
  }
  SetCurrent(id);
  if (!Control::For(contents).Take(*this)) {
    return std::move(reply).Run(base::unexpected("paused"));
  }
  if (command == "close") {
    pages_.erase(id);
    CloseTab(tab);
    return std::move(reply).Run(Dict());
  }
  if (command == "go") {
    return Go(tab, Text(args, "to"), std::move(reply));
  }
  // The person can move the tab away while the command runs.
  page->Run(command, args,
            base::BindOnce(
                [](base::WeakPtr<Session> session, std::string id, bool acts,
                   Reply reply, State result) {
                  if (session && !acts && !session->FindTab(id)) {
                    result = base::unexpected("no_tab");
                  }
                  std::move(reply).Run(std::move(result));
                },
                // What a page tool returns is something to read.
                weak_.GetWeakPtr(), id,
                known->level == Level::kInteract && command != "call",
                std::move(reply)));
}

Session::State Session::Describe(ModelTab* tab) const {
  auto* contents = tab->GetContents();
  if (!IsWebPage(contents->GetLastCommittedURL()) &&
      !contents->GetLastCommittedURL().IsAboutBlank()) {
    return base::unexpected("unsupported_page");
  }
  Dict state;
  state.Set("tab", OpenTabData::Id(tab));
  // Never the address of a page that is still on its way.
  const GURL& url = contents->GetLastCommittedURL();
  state.Set("url", url.IsAboutBlank() ? std::string() : url.spec());
  state.Set("title", base::UTF16ToUTF8(contents->GetTitle()));
  state.Set("loading", contents->IsLoading());
  const auto& space = OpenTabData::From(tab).space();
  if (space != space_) {
    const auto* other =
        WindowSpaces::From(tab->GetBrowserWindowInterface()).Find(space);
    state.Set("space", other ? other->name : std::string());
  }
  return state;
}

void Session::ListTabs(Reply reply) {
  base::ListValue list;
  if (auto* window = Window()) {
    for (auto* tab : SidebarTabs(window)) {
      if (!InScope(tab)) {
        continue;
      }
      if (!IsWebPage(tab->GetContents()->GetVisibleURL())) {
        continue;
      }
      if (State state = Describe(tab); state.has_value()) {
        list.Append(std::move(*state));
      }
    }
  }
  std::move(reply).Run(Dict().Set("tabs", std::move(list)));
}

void Session::Open(ModelTab* tab, const Dict& args, Reply reply) {
  const std::string text = Text(args, "url");
  const GURL url(text);
  if (!url.is_valid() || !IsWebPage(url) || text.size() > kMaxUrl ||
      url.has_username() || url.has_password()) {
    return std::move(reply).Run(base::unexpected("blocked_url"));
  }
  if (tab && !Control::For(tab->GetContents()).Take(*this)) {
    return std::move(reply).Run(base::unexpected("paused"));
  }
  auto* window = tab ? tab->GetBrowserWindowInterface() : Window();
  if (!window) {
    return std::move(reply).Run(base::unexpected("no_window"));
  }
  NavigateParams params(window, url, ui::PAGE_TRANSITION_LINK);
  // The agent stays in its Space, whatever the person's routes say.
  params.open_skip_space_routing = true;
  auto& spaces = WindowSpaces::From(window);
  std::optional<base::AutoReset<std::string>> insertion;
  if (tab) {
    params.source_contents = tab->GetContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  } else {
    const std::string space = EnsureSpace(window);
    if (space.empty()) {
      return std::move(reply).Run(base::unexpected("sidebar_locked"));
    }
    if (spaces.Locked(space)) {
      return std::move(reply).Run(base::unexpected("space_locked"));
    }
    params.open_container = spaces.Find(space)->container;
    params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
    insertion.emplace(spaces.SetInsertionSpace(space));
  }
  Navigate(&params);
  auto* contents = params.navigated_or_inserted_contents.get();
  if (!contents) {
    return std::move(reply).Run(base::unexpected("navigation_failed"));
  }
  Arrive(contents, OpenTabData::Id(contents), !tab, std::move(reply));
}

void Session::Go(ModelTab* tab, const std::string& to, Reply reply) {
  auto* contents = tab->GetContents();
  auto& controller = contents->GetController();
  if ((to == "back" && !controller.CanGoBack()) ||
      (to == "forward" && !controller.CanGoForward())) {
    return std::move(reply).Run(base::unexpected("no_history"));
  }
  if (to == "back") {
    controller.GoBack();
  } else if (to == "forward") {
    controller.GoForward();
  } else if (to == "reload") {
    // The person answers if this would send a form again.
    controller.Reload(content::ReloadType::NORMAL, /*check_for_repost=*/true);
  } else {
    return std::move(reply).Run(base::unexpected("invalid_arguments"));
  }
  Arrive(contents, OpenTabData::Id(tab), /*created=*/false, std::move(reply));
}

void Session::Arrive(content::WebContents* contents,
                     std::string id,
                     bool created,
                     Reply reply) {
  Control::For(contents).Take(*this);
  if (!pages_.contains(id)) {
    pages_[id] = std::make_unique<Page>(contents);
  }
  SetCurrent(id);
  Arrival::Wait(
      contents,
      base::BindOnce(
          [](base::WeakPtr<Session> session, std::string id, bool created,
             Reply reply, std::string error) {
            auto* tab = session ? session->FindTab(id) : nullptr;
            if (!tab) {
              return std::move(reply).Run(base::unexpected("no_tab"));
            }
            if (!error.empty()) {
              if (created) {
                session->pages_.erase(id);
                CloseTab(tab);
              }
              return std::move(reply).Run(base::unexpected(error));
            }
            std::move(reply).Run(session->Describe(tab));
          },
          weak_.GetWeakPtr(), id, created, std::move(reply)));
}

}  // namespace open_desktop::agents
