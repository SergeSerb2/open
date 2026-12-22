#include "open/agents/session.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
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
    {"site", Level::kRead},      {"click", Level::kInteract},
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
                 base::BindOnce(&Arrival::Finish, base::Unretained(this),
                                std::string()));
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
  if (waiting_.size() >= kMaxWaiting) {
    return End();
  }
  waiting_.push_back(std::move(line));
  Next();
}

void Session::Next() {
  if (busy_ || ended_ || waiting_.empty()) {
    return;
  }
  auto request =
      base::JSONReader::ReadDict(waiting_.front(), base::JSON_PARSE_RFC);
  waiting_.pop_front();
  const auto id = request ? request->FindInt("id") : std::nullopt;
  const auto* command = request ? request->FindString("cmd") : nullptr;
  if (!id || !command) {
    return End();
  }
  busy_ = true;
  const auto* given = request->FindDict("args");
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

void Session::Respond(int id, State result) {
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
  name_ = CleanName(Text(args, "name"));
  if (name_.empty() || args.FindInt("version") != kVersion) {
    return End();
  }
  const std::string key = Text(args, "key");
  if (!key.empty()) {
    const std::string hash = HashKey(key);
    for (Profile* profile :
         g_browser_process->profile_manager()->GetLoadedProfiles()) {
      const auto entry = Load(profile, name_);
      if (!entry || entry->key != hash) {
        continue;
      }
      if (entry->level == Level::kOff) {
        return std::move(reply).Run(base::unexpected("not_allowed"));
      }
      profile_ = profile->GetWeakPtr();
      return Welcome("", std::move(reply));
    }
  }
  auto* window = FindWindow(nullptr);
  if (!window) {
    return std::move(reply).Run(base::unexpected("no_window"));
  }
  // The person refused this name, or turned it off.
  const auto entry = Load(window->GetProfile(), name_);
  if (entry && entry->level == Level::kOff) {
    return std::move(reply).Run(base::unexpected("not_allowed"));
  }
  greeting_ = std::move(reply);
  delegate_->RequestPrompt(this);
}

void Session::Ask() {
  auto* window = FindWindow(nullptr);
  if (!window) {
    std::move(greeting_).Run(base::unexpected("no_window"));
    return delegate_->PromptDone();
  }
  profile_ = window->GetProfile()->GetWeakPtr();
  prompt_ = Prompt::Show(
      window, name_, link_->program(), link_->parent_program(),
      base::BindOnce(&Session::OnAnswer, weak_.GetWeakPtr()),
      base::BindOnce(&Session::OnPromptGone, weak_.GetWeakPtr()));
}

void Session::OnAnswer(std::optional<Level> level) {
  ClosePrompt();
  Entry entry = Load(profile_.get(), name_).value_or(Entry());
  entry.level = level.value_or(Level::kOff);
  entry.program = (link_->parent_program().empty() ? link_->program()
                                                   : link_->parent_program())
                      .AsUTF8Unsafe();
  entry.last = base::Time::Now().InMillisecondsFSinceUnixEpoch();
  const std::string key = level ? NewKey() : std::string();
  entry.key = level ? HashKey(key) : std::string();
  Save(profile_.get(), name_, entry);
  if (level) {
    Welcome(key, std::move(greeting_));
  } else {
    std::move(greeting_).Run(base::unexpected("not_allowed"));
  }
}

void Session::OnPromptGone() {
  ClosePrompt();
  std::move(greeting_).Run(base::unexpected("not_allowed"));
}

void Session::ClosePrompt() {
  if (prompt_) {
    // The dialog can be on the stack.
    content::GetUIThreadTaskRunner({})->DeleteSoon(FROM_HERE,
                                                   std::move(prompt_));
    delegate_->PromptDone();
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
  auto entry = profile_ ? Load(profile_.get(), name_) : std::nullopt;
  if (entry) {
    entry->last = base::Time::Now().InMillisecondsFSinceUnixEpoch();
    Save(profile_.get(), name_, *entry);
  }
}

// --- Scope ---

Level Session::level() const {
  const auto entry = Load(profile_.get(), name_);
  return entry ? entry->level : Level::kOff;
}

BrowserWindowInterface* Session::Window() const {
  return profile_ ? FindWindow(profile_.get()) : nullptr;
}

std::string Session::EnsureSpace(BrowserWindowInterface* window) {
  auto& spaces = WindowSpaces::From(window);
  auto entry = Load(profile_.get(), name_).value_or(Entry());
  if (entry.space.empty() || !spaces.Find(entry.space)) {
    if (!SidebarStore::For(profile_.get())->Refusal().empty()) {
      return "";
    }
    entry.space = spaces.Create(window, name_, std::nullopt);
    Save(profile_.get(), name_, entry);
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
          (control->agent() == name_ ||
           pages_.contains(OpenTabData::Id(tab)))) {
        paused.push_back(control);
      }
    }
  }
  return paused;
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
  if (command == "tabs") {
    return ListTabs(std::move(reply));
  }
  if (command == "open") {
    return Open(args, std::move(reply));
  }
  const std::string id = Text(args, "tab");
  auto* tab = FindTab(id);
  if (!tab) {
    return std::move(reply).Run(base::unexpected("no_tab"));
  }
  if (command == "state") {
    return std::move(reply).Run(Describe(tab));
  }
  auto* contents = tab->GetContents();
  auto& page = pages_[id];
  if (!page || page->web_contents() != contents) {
    page = std::make_unique<Page>(contents, name_);
  }
  SetCurrent(id);
  if (!Control::For(contents).Take(name_)) {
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
                weak_.GetWeakPtr(), id, known->level == Level::kInteract,
                std::move(reply)));
}

Dict Session::Describe(ModelTab* tab) const {
  auto* contents = tab->GetContents();
  Dict state;
  state.Set("tab", OpenTabData::Id(tab));
  state.Set("url", contents->GetVisibleURL().spec());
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
  bool blocked = false;
  if (auto* window = Window()) {
    for (auto* tab : SidebarTabs(window)) {
      if (!InScope(tab)) {
        continue;
      }
      auto* control = Control::FromWebContents(tab->GetContents());
      if (control && control->agent() == name_ && control->TakeBlocked()) {
        blocked = true;
      }
      if (IsWebPage(tab->GetContents()->GetVisibleURL())) {
        list.Append(Describe(tab));
      }
    }
  }
  // A page can submit a form some time after the click.
  if (blocked) {
    return std::move(reply).Run(base::unexpected("approval_needed"));
  }
  std::move(reply).Run(Dict().Set("tabs", std::move(list)));
}

void Session::Open(const Dict& args, Reply reply) {
  const std::string text = Text(args, "url");
  const GURL url(text);
  if (!url.is_valid() || !IsWebPage(url) || text.size() > kMaxUrl ||
      url.has_username() || url.has_password()) {
    return std::move(reply).Run(base::unexpected("blocked_url"));
  }
  const std::string id = Text(args, "tab");
  ModelTab* tab = nullptr;
  if (!id.empty() && !(tab = FindTab(id))) {
    return std::move(reply).Run(base::unexpected("no_tab"));
  }
  if (tab && !Control::For(tab->GetContents()).Take(name_)) {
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
  Control::For(contents).Take(name_);
  if (!pages_.contains(id)) {
    pages_[id] = std::make_unique<Page>(contents, name_);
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
