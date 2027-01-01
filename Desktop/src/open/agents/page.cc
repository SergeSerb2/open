#include "open/agents/page.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "components/download/public/common/download_item.h"
#include "components/tabs/public/tab_interface.h"
#include "components/translate/core/browser/language_state.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "crypto/hash.h"
#include "open/agents/page_script.h"
#include "open/agents/session.h"
#include "open/agents/store.h"
#include "open/agents/words.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "url/gurl.h"

namespace open_desktop::agents {
namespace {

using base::ListValue;

int g_next_call = 0;
int g_next_document = 0;

const Dict& Child(const Dict& dict, std::string_view key) {
  static const base::NoDestructor<Dict> empty;
  const auto* child = dict.FindDict(key);
  return child ? *child : *empty;
}

std::string Text(const Dict& dict, std::string_view key) {
  const auto* text = dict.FindString(key);
  return text ? *text : std::string();
}

double Number(const Dict& dict, std::string_view key) {
  return dict.FindDouble(key).value_or(0);
}

const ListValue& Items(const Dict& dict, std::string_view key) {
  static const base::NoDestructor<ListValue> empty;
  const auto* list = dict.FindList(key);
  return list ? *list : *empty;
}

// 0118 gives one dot, and Blink gives dots, for the text of a field that ever
// was a password field, or that is for a code or a card.
bool IsProtected(const Dict& node) {
  const auto text = base::UTF8ToUTF16(Text(Child(node, "value"), "value"));
  return !text.empty() && base::ContainsOnlyChars(text, u"\u2022");
}

// A page can hide a part of a control in a closed shadow root.
bool HasClosedPart(const Dict& node) {
  for (const auto& root : Items(node, "shadowRoots")) {
    if (Text(root.GetDict(), "shadowRootType") == "closed" ||
        HasClosedPart(root.GetDict())) {
      return true;
    }
  }
  return std::ranges::any_of(Items(node, "children"), [](const auto& child) {
    return HasClosedPart(child.GetDict());
  });
}

std::string Node(int document, const Dict& node, std::string_view key) {
  return base::StrCat({base::NumberToString(document), ".",
                       base::NumberToString(node.FindInt(key).value_or(0))});
}

std::optional<gfx::PointF> Center(const Dict& quads) {
  for (const auto& item : Items(quads, "quads")) {
    const auto* quad = item.GetIfList();
    if (!quad || quad->size() != 8) {
      continue;
    }
    auto at = [&](size_t i) { return (*quad)[i].GetIfDouble().value_or(0); };
    if (std::hypot(at(2) - at(0), at(3) - at(1)) > 1 &&
        std::hypot(at(6) - at(0), at(7) - at(1)) > 1) {
      return gfx::PointF((at(0) + at(2) + at(4) + at(6)) / 4,
                         (at(1) + at(3) + at(5) + at(7)) / 4);
    }
  }
  return std::nullopt;
}

struct KeyInfo {
  std::string_view name;
  int code;
  std::string_view text;
};
// The only keys an agent can press. None has a browser shortcut without a
// modifier, and Shift is the only modifier.
constexpr KeyInfo kKeys[] = {
    {"Enter", 13, "\r"},   {"Tab", 9, ""},         {"Escape", 27, ""},
    {"Backspace", 8, ""},  {"Delete", 46, ""},     {"ArrowLeft", 37, ""},
    {"ArrowUp", 38, ""},   {"ArrowRight", 39, ""}, {"ArrowDown", 40, ""},
    {"Home", 36, ""},      {"End", 35, ""},        {"PageUp", 33, ""},
    {"PageDown", 34, ""},  {"Space", 32, " "},
};

}  // namespace

bool IsWebPage(const GURL& url) {
  return url.SchemeIsHTTPOrHTTPS();
}

// Follows the file that a click on a download link starts.
class Page::Download : public content::DownloadManager::Observer,
                       public download::DownloadItem::Observer {
 public:
  explicit Download(Page* page) : page_(page->running_.GetWeakPtr()) {
    manager_.Observe(
        page->web_contents()->GetBrowserContext()->GetDownloadManager());
  }

  bool started() const { return item_.IsObserving(); }

 private:
  void OnDownloadCreated(content::DownloadManager*,
                         download::DownloadItem* item) override {
    if (page_ && !started() &&
        content::DownloadItemUtils::GetWebContents(item) ==
            page_->web_contents()) {
      item_.Observe(item);
    }
  }
  void ManagerGoingDown(content::DownloadManager*) override {
    manager_.Reset();
  }

  void OnDownloadUpdated(download::DownloadItem* item) override {
    if (!page_) {
      return;
    }
    // Both wait until the person keeps the file.
    if (item->IsDangerous() || item->IsInsecure()) {
      return page_->Fail("download_held");
    }
    if (item->GetState() == download::DownloadItem::COMPLETE) {
      const auto& path = item->GetTargetFilePath();
      return page_->Finish(
          Dict()
              .Set("file", path.BaseName().AsUTF8Unsafe())
              .Set("path", path.AsUTF8Unsafe())
              .Set("bytes", static_cast<double>(item->GetReceivedBytes())));
    }
    if (item->GetState() != download::DownloadItem::IN_PROGRESS) {
      page_->Fail("download_failed");
    }
  }
  void OnDownloadDestroyed(download::DownloadItem*) override {
    item_.Reset();
    if (page_) {
      page_->Fail("download_failed");
    }
  }

  // Null after the command. This object lives a moment longer.
  const base::WeakPtr<Page> page_;
  base::ScopedObservation<content::DownloadManager,
                          content::DownloadManager::Observer>
      manager_{this};
  base::ScopedObservation<download::DownloadItem,
                          download::DownloadItem::Observer>
      item_{this};
};

Page::Page(Session& session, content::WebContents* contents)
    : content::WebContentsObserver(contents), session_(session) {}

Page::~Page() {
  if (picker_) {
    picker_->ListenerDestroyed();
  }
  if (host_) {
    std::exchange(host_, nullptr)->DetachClient(this);
  }
}

// --- The DevTools session ---

void Page::Attach() {
  sessions_ = {""};
  documents_.clear();
  numbers_.clear();
  tools_.clear();
  preparing_.clear();
  dialog_ = false;
  host_ = content::DevToolsAgentHost::GetOrCreateFor(web_contents());
  if (!host_->AttachClient(this)) {
    host_ = nullptr;
    return;
  }
  Prepare("");
}

void Page::Prepare(const std::string& session) {
  // Makes the frames and workers of this session ask for their connection to
  // the network again. Then it goes through guard.cc, also in a page that
  // loaded before the agent came.
  auto send = [&](std::string_view method, Dict params) {
    ++preparing_[session];
    Send(session, method, std::move(params),
         base::BindOnce(&Page::OnPrepared, weak_.GetWeakPtr(), session), "");
  };
  send("Fetch.enable", Dict().Set("patterns", ListValue()));
  send("Fetch.disable", Dict());
  send("Page.enable", Dict());
  send("WebMCP.enable", Dict());
  // This answers after it told about the frames in other processes.
  send("Target.setAutoAttach", Dict()
                                   .Set("autoAttach", true)
                                   .Set("waitForDebuggerOnStart", false)
                                   .Set("flatten", true));
}

void Page::OnPrepared(std::string session, Dict) {
  const auto found = preparing_.find(session);
  if (found != preparing_.end() && !--found->second) {
    preparing_.erase(found);
  }
  if (preparing_.empty() && prepared_) {
    std::move(prepared_).Run();
  }
}

bool Page::MayAttachToURL(const GURL& url, bool is_webui) {
  // A frame starts at about:blank. Leaving the web ends the session.
  return !is_webui && (IsWebPage(url) || url.SchemeIs("about") ||
                       url.SchemeIs("blob") || url.SchemeIs("data"));
}

bool Page::MayAttachToWorker(content::DevToolsAgentHost*) {
  return false;
}

bool Page::IsTrusted() {
  return false;
}

bool Page::MayWriteLocalFiles() {
  return false;
}

void Page::DispatchProtocolMessage(content::DevToolsAgentHost*,
                                   base::span<const uint8_t> message) {
  auto parsed = base::JSONReader::ReadDict(
      base::as_string_view(message),
      base::JSON_PARSE_CHROMIUM_EXTENSIONS |
          base::JSON_REPLACE_INVALID_CHARACTERS);
  if (parsed) {
    // The host can answer inside Send(), so handle every message later.
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(&Page::Handle, weak_.GetWeakPtr(), std::move(*parsed)));
  }
}

void Page::AgentHostClosed(content::DevToolsAgentHost*) {
  host_ = nullptr;
  calls_.clear();
  if (pressing_) {
    Finish(Dict());  // The press closed the page.
  } else {
    Fail("page_unavailable");
  }
}

void Page::WebContentsDestroyed() {
  if (host_) {
    std::exchange(host_, nullptr)->DetachClient(this);
  }
  AgentHostClosed(nullptr);
}

void Page::PrimaryPageChanged(content::Page&) {
  if (asking_) {
    Fail("stale_ref");  // The question was about another page.
  }
}

void Page::Handle(Dict message) {
  if (!host_) {
    return;  // The last words of a page that is gone.
  }
  if (auto id = message.FindInt("id")) {
    auto found = calls_.extract(*id);
    if (found.empty()) {
      return;
    }
    auto* result = message.FindDict("result");
    return OnReply(std::move(found.mapped()), result);
  }
  if (const auto* method = message.FindString("method")) {
    HandleEvent(*method, Text(message, "sessionId"), Child(message, "params"));
  }
}

void Page::OnReply(Call call, Dict* result) {
  if (call.next.IsCancelled()) {
    return;  // An answer to an earlier command.
  }
  if (!result && !call.error.empty()) {
    return Fail(std::move(call.error));
  }
  std::move(call.next).Run(result ? std::move(*result) : Dict());
}

void Page::HandleEvent(std::string_view method,
                       const std::string& session,
                       const Dict& params) {
  if (method == "Target.attachedToTarget") {
    if (Text(Child(params, "targetInfo"), "type") == "iframe") {
      sessions_.push_back(Text(params, "sessionId"));
      Prepare(sessions_.back());
    }
  } else if (method == "Target.detachedFromTarget") {
    const std::string gone = Text(params, "sessionId");
    std::erase(sessions_, gone);
    preparing_[gone] = 1;
    OnPrepared(gone, Dict());
    // Nobody answers these any more.
    std::vector<Call> lost;
    for (auto& call : calls_) {
      if (call.second.session == gone) {
        lost.push_back(std::move(call.second));
      }
    }
    std::erase_if(calls_, [](const auto& call) { return !call.second.next; });
    for (auto& call : lost) {
      OnReply(std::move(call), nullptr);
    }
  } else if (method == "Page.frameNavigated") {
    Forget(Text(Child(params, "frame"), "id"));
  } else if (method == "Page.frameDetached") {
    Forget(Text(params, "frameId"));
  } else if (method == "Page.navigatedWithinDocument") {
    // A route change can reuse a control for something else.
    const auto number = numbers_.find(Text(params, "frameId"));
    if (number != numbers_.end() &&
        documents_[number->second].url != Text(params, "url")) {
      documents_.erase(number->second);
      numbers_.erase(number);
    }
  } else if (method == "Page.javascriptDialogOpening") {
    dialog_ = true;
    Fail("dialog_open");
  } else if (method == "Page.javascriptDialogClosed") {
    dialog_ = false;
  } else if (method == "WebMCP.toolsAdded") {
    for (const auto& tool : Items(params, "tools")) {
      if (const auto* entry = tool.GetIfDict()) {
        tools_[Text(*entry, "toolId")] =
            entry->Clone().Set("session", session);
      }
    }
  } else if (method == "WebMCP.toolsRemoved") {
    for (const auto& tool : Items(params, "tools")) {
      if (const auto* entry = tool.GetIfDict()) {
        tools_.erase(Text(*entry, "toolId"));
      }
    }
  } else if (method == "WebMCP.toolResponded" && !invocation_.empty() &&
             Text(params, "invocationId") == invocation_) {
    Control::End(*action_, /*mute=*/false);  // The Yes was for this call.
    if (Text(params, "status") != "Completed") {
      return Fail("page_tool_failed");
    }
    const auto* output = params.Find("output");
    Settle(Dict().Set("output", output ? output->Clone() : base::Value()));
  }
}

// The page's tools go with the page. The browser sends no event for that.
void Page::Forget(const std::string& frame) {
  if (auto number = numbers_.extract(frame); !number.empty()) {
    documents_.erase(number.mapped());
  }
  std::erase_if(tools_, [&](const auto& tool) {
    return Text(tool.second, "frameId") == frame;
  });
}

void Page::Send(const std::string& session,
                std::string_view method,
                Dict params,
                Next next,
                std::string error) {
  const int id = ++g_next_call;
  Dict message;
  message.Set("id", id);
  message.Set("method", method);
  message.Set("params", std::move(params));
  if (!session.empty()) {
    message.Set("sessionId", session);
  }
  calls_[id] = {session, std::move(next), std::move(error)};
  const std::string json = base::WriteJson(message).value_or("");
  host_->DispatchProtocolMessage(this, base::as_byte_span(json));
}

// --- Commands ---

void Page::Run(const std::string& command, const Dict& args, Reply reply) {
  reply_ = std::move(reply);
  if (dialog_) {
    return Fail("dialog_open");
  }
  StartTimeout();
  control().SetRunning(*session_, true);
  sleep_.Stop();
  if (!awake_) {
    awake_ = web_contents()->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/false,
        /*is_activity=*/false);
  }
  auto& controller = web_contents()->GetController();
  if (controller.NeedsReload()) {
    // The person's browser put this tab to sleep.
    loaded_ = Then(&Page::Start, command, args.Clone());
    controller.LoadIfNecessary();
    return;
  }
  Start(command, args.Clone());
}

void Page::StartTimeout() {
  timeout_.Start(FROM_HERE, base::Minutes(2),
                 base::BindOnce(&Page::Fail, base::Unretained(this),
                                std::string("timeout")));
}

void Page::Start(std::string command, Dict args) {
  if (!IsWebPage(web_contents()->GetLastCommittedURL())) {
    return Fail("unsupported_page");
  }
  if (!host_) {
    Attach();
  }
  if (!host_) {
    return Fail("unsupported_page");
  }
  if (!preparing_.empty()) {
    // Until then, a request of a frame can still pass the guard.
    prepared_ = Then(&Page::Start, command, std::move(args));
    return;
  }
  const std::string node = Text(args, "node");
  const std::string option = Text(args, "to");
  shooting_ = command == "shot";
  if (command == "tree" || shooting_) {
    mark_ = args.FindBool("mark").value_or(false);
    ListFrames(Then(&Page::ReadFrame, 0));
  } else if (command == "site") {
    ListFrames(Then(&Page::ListTools));
  } else if (command == "call") {
    const auto* input = args.Find("input");
    ListFrames(Then(&Page::CallTool, Text(args, "tool"),
                    input && input->is_dict() ? input->Clone()
                                              : base::Value(Dict())));
  } else if (command == "cookies") {
    Send("", "Network.getCookies",
         Dict().Set("urls", ListValue().Append(
                                web_contents()->GetLastCommittedURL().spec())),
         Then(
             [](Page* page, Dict result) {
               ListValue cookies;
               for (const auto& item : Items(result, "cookies")) {
                 cookies.Append(Dict()
                                    .Set("name", Text(item.GetDict(), "name"))
                                    .Set("value",
                                         Text(item.GetDict(), "value")));
               }
               page->Finish(Dict().Set("cookies", std::move(cookies)));
             }));
  } else if (command == "key") {
    std::string name = Text(args, "key");
    const bool shift = name.starts_with("Shift+");
    // The page's session finds the focused frame.
    if (shift) {
      name = name.substr(6);
    }
    if (!std::ranges::contains(kKeys, name, &KeyInfo::name)) {
      return Fail("invalid_arguments");
    }
    PressKey(name, shift ? 8 : 0);
  } else if (command == "scroll" && !option.empty()) {
    Scroll(std::move(args));
  } else if (int id = 0; const auto* document = Locate(node, &id)) {
    if (command == "node" || command == "value") {
      Send(document->session, "Accessibility.getPartialAXTree",
           Dict().Set("backendNodeId", id).Set("fetchRelatives", false),
           Then(&Page::OnNode,
                Dict().Set("node", node).Set("read", command == "value")),
           "stale_ref");
    } else if (command == "click") {
      Resolve(node, Then(&Page::Click,
                         Button{Text(args, "button") == "right",
                                args.FindBool("double").value_or(false) ? 2
                                                                        : 1}));
    } else if (command == "type") {
      Resolve(node, Then(&Page::Type, Text(args, "text")));
    } else if (command == "scroll") {
      Resolve(node, Then(
                        [](Page* page, Target control) {
                          if (page->Begin(page->Scrolled())) {
                            page->Script(control, "show", base::Value(),
                                         /*by_value=*/true,
                                         page->Then(&Page::Finish));
                          }
                        }));
    } else if (command == "select") {
      Resolve(node, Then(&Page::Select, Items(args, "options").Clone()));
    } else if (command == "download") {
      Resolve(node, Then(&Page::SaveFile));
    } else if (command == "upload") {
      Resolve(node, Then(&Page::PickFiles));
    } else {
      Fail("invalid_arguments");
    }
  } else {
    Fail(node.empty() ? "invalid_arguments" : "stale_ref");
  }
}

void Page::Finish(Dict result) {
  running_.InvalidateWeakPtrs();
  timeout_.Stop();
  loaded_.Reset();
  prepared_.Reset();
  invocation_.clear();
  pressing_ = false;
  held_.reset();
  action_.reset();
  asked_ = 0;
  allowed_.reset();
  ClosePrompt();
  for (const auto& field : std::exchange(covered_, {})) {
    if (host_) {
      Send(field.session, "Runtime.callFunctionOn",
           Dict()
               .Set("functionDeclaration", kPageScript)
               .Set("objectId", field.object)
               .Set("arguments",
                    ListValue()
                        .Append(Dict().Set("value", "cover"))
                        .Append(Dict().Set("value", false))),
           base::DoNothing(), "");
    }
  }
  if (auto* control = FindControl()) {
    control->SetRunning(*session_, false);
  }
  if (picker_) {
    std::exchange(picker_, nullptr)->ListenerDestroyed();
  }
  // Keeps the page responsive between two commands, not for the whole day.
  sleep_.Start(FROM_HERE, base::Seconds(10),
               base::BindOnce(&base::ScopedClosureRunner::RunAndReset,
                              base::Unretained(&awake_)));
  // This function can run inside the observer.
  if (download_) {
    content::GetUIThreadTaskRunner({})->DeleteSoon(FROM_HERE,
                                                   std::move(download_));
  }
  if (reply_) {
    std::move(reply_).Run(std::move(result));
  }
}

void Page::Done(Dict) {
  Settle(Dict());
}

void Page::Settle(Dict result) {
  action_->Extend();
  content::GetUIThreadTaskRunner({})->PostDelayedTask(
      FROM_HERE, Then(&Page::Report, std::move(result)),
      base::Milliseconds(30));
}

void Page::Report(Dict result) {
  if (control().asking()) {
    timeout_.Stop();
    return control().WhenFree(Then(&Page::Report, std::move(result)));
  }
  if (std::string refusal = session_->TakeRefusal(); !refusal.empty()) {
    return Fail(std::move(refusal));
  }
  Finish(std::move(result));
}

void Page::Fail(std::string code) {
  Reply reply = std::move(reply_);
  if (!invocation_.empty() && host_) {
    for (const auto& session : sessions_) {
      Send(session, "WebMCP.cancelInvocation",
           Dict().Set("invocationId", invocation_), base::DoNothing(), "");
    }
  }
  if (held_ && host_) {
    // Up again, where it presses nothing.
    Send(held_->session, held_->method, std::move(held_->event),
         base::DoNothing(), "");
  }
  // After the person answered the page's own dialog, the action goes on.
  if (action_ && code != "dialog_open") {
    const bool mute =
        code == "timeout" || code == "cancelled" || code == "stopped";
    Control::End(*action_, mute);
    if (mute) {
      session_->TakeRefusal();
    }
  }
  Finish(Dict());
  if (reply) {
    std::move(reply).Run(base::unexpected(std::move(code)));
  }
}

void Page::DidStopLoading() {
  if (loaded_) {
    std::move(loaded_).Run();
  }
}

// --- Reading ---

void Page::ListFrames(base::OnceClosure next) {
  frames_.clear();
  ListSession(0, std::move(next));
}

void Page::ListSession(size_t index, base::OnceClosure next) {
  if (index >= sessions_.size()) {
    return std::move(next).Run();
  }
  // A frame can go away in the middle. The page itself cannot.
  Send(sessions_[index], "Page.getFrameTree", Dict(),
       Then(&Page::OnFrameTree, index, std::move(next)),
       index ? "" : "page_unavailable");
}

void Page::OnFrameTree(size_t index, base::OnceClosure next, Dict result) {
  if (const auto* tree = result.FindDict("frameTree");
      tree && index < sessions_.size()) {
    AddFrames(sessions_[index], *tree);
  }
  ListSession(index + 1, std::move(next));
}

void Page::AddFrames(const std::string& session, const Dict& tree) {
  const auto& frame = Child(tree, "frame");
  frames_.push_back({session, Text(frame, "id"),
                     Text(frame, "url") + Text(frame, "urlFragment"),
                     Text(frame, "securityOrigin"), Text(frame, "parentId")});
  for (const auto& child : Items(tree, "childFrames")) {
    AddFrames(session, child.GetDict());
  }
}

void Page::ReadFrame(size_t index) {
  if (index == 0) {
    output_.clear();
    secrets_.clear();
  }
  if (index >= frames_.size()) {
    if (shooting_) {
      return CoverSecrets(0);
    }
    return Finish(Dict().Set("frames", std::move(output_)));
  }
  Send(frames_[index].session, "Accessibility.getFullAXTree",
       Dict().Set("frameId", frames_[index].id),
       Then(&Page::OnTree, index), index ? "" : "page_unavailable");
}

void Page::OnTree(size_t index, Dict result) {
  const Frame& frame = frames_[index];
  if (!result.FindList("nodes")) {
    return ReadFrame(index + 1);
  }
  int& number = numbers_[frame.id];
  if (!number) {
    number = ++g_next_document;
    documents_[number] = {frame.session, frame.id, frame.url};
  }
  ListValue nodes;
  base::flat_set<std::string> hidden;
  // A parent comes before its children.
  for (const auto& item : Items(result, "nodes")) {
    const auto& node = item.GetDict();
    const bool drop = hidden.contains(Text(node, "nodeId")) ||
                      Text(Child(node, "role"), "value") == "InlineTextBox";
    Dict kept = Trim(node, number);
    if (drop || Text(kept, "editable") == "plaintext" || IsProtected(node)) {
      // The text of a field is inside it. See `value`.
      for (const auto& child : Items(node, "childIds")) {
        hidden.insert(child.GetString());
      }
      kept.Remove("children");
    }
    if (IsProtected(node) && kept.contains("node")) {
      secrets_.push_back(Text(kept, "node"));
    }
    if (!drop) {
      nodes.Append(std::move(kept));
    }
  }
  output_.Append(Dict().Set("doc", number).Set("nodes", std::move(nodes)));
  if (mark_) {
    return MarkFrame(index);
  }
  OnMarked(index);
}

void Page::OpenDocument(size_t index, base::OnceCallback<void(Target)> next) {
  const Frame& frame = frames_[index];
  Send(frame.session, "Page.createIsolatedWorld",
       Dict().Set("frameId", frame.id).Set("worldName", "OpenAgent"),
       Then(
           [](Page* page, std::string session, std::string frame,
              base::OnceCallback<void(Target)> next, Dict world) {
             page->Send(
                 session, "Runtime.evaluate",
                 Dict()
                     .Set("expression", "document")
                     .Set("contextId",
                          world.FindInt("executionContextId").value_or(0)),
                 page->Then(
                     [](Page*, std::string session, std::string frame,
                        base::OnceCallback<void(Target)> next, Dict result) {
                       std::move(next).Run(
                           {session, Text(Child(result, "result"), "objectId"),
                            frame});
                     },
                     session, frame, std::move(next)));
           }, frame.session, frame.id, std::move(next)));
}

// The agent is about to see where each control leads, so page.js notes it.
void Page::MarkFrame(size_t index) {
  OpenDocument(index,
               Then(
                   [](Page* page, size_t index, Target document) {
                     page->Script(document, "mark", base::Value(),
                                  /*by_value=*/true,
                                  page->Then(
                                      [](Page* page, size_t index, Dict) {
                                        page->OnMarked(index);
                                      },
                                      index));
                   }, index));
}

void Page::OnMarked(size_t index) {
  const Frame& frame = frames_[index];
  if (frame.parent.empty()) {
    return ReadFrame(index + 1);
  }
  const auto parent = std::ranges::find(frames_, frame.parent, &Frame::id);
  if (parent == frames_.end()) {
    return ReadFrame(index + 1);
  }
  // The owner is in the parent's process.
  Send(parent->session, "DOM.getFrameOwner", Dict().Set("frameId", frame.id),
       Then(&Page::OnOwner, index), "");
}

void Page::OnOwner(size_t index, Dict result) {
  if (result.contains("backendNodeId")) {
    output_.back().GetDict().Set(
        "owner", Node(numbers_[frames_[index].parent], result,
                      "backendNodeId"));
  } else {
    output_.erase(output_.end() - 1);  // The frame is gone.
  }
  ReadFrame(index + 1);
}

// Keeps the fields that an agent may see. The text of an editable control is
// never one of them. See "value" in page.js.
Dict Page::Trim(const Dict& node, int document) const {
  Dict out;
  out.Set("id", Text(node, "nodeId"));
  out.Set("role", Text(Child(node, "role"), "value"));
  out.Set("name", Text(Child(node, "name"), "value"));
  if (node.contains("backendDOMNodeId")) {
    out.Set("node", Node(document, node, "backendDOMNodeId"));
  }
  out.Set("children", Items(node, "childIds").Clone());
  out.Set("ignored", node.FindBool("ignored").value_or(false));
  static constexpr std::string_view kKept[] = {
      "busy",      "checked", "disabled", "editable", "expanded", "focusable",
      "invalid",   "level",   "pressed",  "readonly", "required", "selected"};
  for (const auto& item : Items(node, "properties")) {
    const std::string name = Text(item.GetDict(), "name");
    const auto* value = Child(item.GetDict(), "value").Find("value");
    if (value && std::ranges::contains(kKept, name) &&
        ((!(value->is_bool() && !value->GetBool()) &&
          !(value->is_string() && value->GetString() == "false")) ||
         name == "checked" || name == "pressed")) {
      out.Set(name, value->Clone());
    }
    if (value && value->is_string() && name == "url") {
      // The agent does not see where a link leads, only that it changed.
      out.Set("target",
              base::HexEncode(base::span(crypto::hash::Sha256(value->GetString()))
                                  .first<8>()));
    }
  }
  std::string text;
  if (const auto* value = Child(node, "value").Find("value")) {
    text = value->is_string() ? value->GetString()
                              : base::WriteJson(*value).value_or("");
  }
  if (out.contains("editable")) {
    out.Set("filled", !text.empty());
  } else if (!text.empty()) {
    out.Set("value", text);
  }
  return out;
}

const Page::Document* Page::Locate(const std::string& node, int* id) {
  const auto parts = base::SplitStringOnce(node, '.');
  int number = 0;
  if (!parts || !base::StringToInt(parts->first, &number) ||
      !base::StringToInt(parts->second, id)) {
    return nullptr;
  }
  const auto found = documents_.find(number);
  return found == documents_.end() ? nullptr : &found->second;
}

void Page::OnNode(Dict args, Dict result) {
  const auto& nodes = Items(result, "nodes");
  if (nodes.empty()) {
    return Fail("stale_ref");
  }
  const std::string node = Text(args, "node");
  const auto& found = nodes.front().GetDict();
  const bool read = args.FindBool("read").value_or(false);
  if (read && found.FindBool("ignored").value_or(false)) {
    return Fail("stale_ref");  // Nobody can see this field any more.
  }
  if (!read) {
    int id = 0;
    const auto dot = node.find('.');
    base::StringToInt(node.substr(0, dot), &id);
    return Finish(Trim(found, id));
  }
  if (IsProtected(found)) {
    return Fail("protected_field");
  }
  Resolve(node, Then(
                    [](Page* page, Target control) {
                      page->Script(control, "value", base::Value(),
                                   /*by_value=*/true,
                                   page->Then(&Page::Finish));
                    }));
}

void Page::CoverSecrets(size_t index) {
  if (index >= secrets_.size()) {
    return Send("", "Page.getLayoutMetrics", Dict(), Then(&Page::Shoot));
  }
  Resolve(secrets_[index],
          Then(
              [](Page* page, size_t index, Target field) {
                page->covered_.push_back(field);
                page->Script(field, "cover", base::Value(true),
                             /*by_value=*/true,
                             page->Then(
                                 [](Page* page, size_t index, Dict) {
                                   page->CoverSecrets(index + 1);
                                 },
                                 index));
              }, index));
}

void Page::Shoot(Dict metrics) {
  const auto& view = Child(metrics, "cssVisualViewport");
  const double width = Number(view, "clientWidth");
  Send("", "Page.captureScreenshot",
       Dict()
           .Set("format", "jpeg")
           .Set("quality", 70)
           .Set("clip", Dict()
                            .Set("x", Number(view, "pageX"))
                            .Set("y", Number(view, "pageY"))
                            .Set("width", width)
                            .Set("height", Number(view, "clientHeight"))
                            .Set("scale", std::min(1.0, 1024 / width))),
       Then(
           [](Page* page, Dict result) {
             page->CheckCovers(0, Text(result, "data"));
           }));
}

void Page::CheckCovers(size_t index, std::string image) {
  if (index >= covered_.size()) {
    return Finish(Dict().Set("image", std::move(image)));
  }
  Script(covered_[index], "cover", base::Value("check"), /*by_value=*/true,
         Then(
             [](Page* page, size_t index, std::string image, Dict) {
               page->CheckCovers(index + 1, std::move(image));
             },
             index, std::move(image)));
}

// --- Acting ---

void Page::Resolve(const std::string& node,
                   base::OnceCallback<void(Target)> next) {
  int id = 0;
  const auto* document = Locate(node, &id);
  if (!document) {
    return Fail("stale_ref");
  }
  Send(document->session, "Page.createIsolatedWorld",
       Dict().Set("frameId", document->frame).Set("worldName", "OpenAgent"),
       Then(
           [](Page* page, std::string session, std::string frame, int id,
              base::OnceCallback<void(Target)> next, Dict world) {
             page->Send(
                 session, "DOM.resolveNode",
                 Dict().Set("backendNodeId", id).Set(
                     "executionContextId",
                     world.FindInt("executionContextId").value_or(0)),
                 page->Then(
                     [](Page*, std::string session, std::string frame,
                        base::OnceCallback<void(Target)> next, Dict result) {
                       std::move(next).Run(
                           {session, Text(Child(result, "object"), "objectId"),
                            frame});
                     },
                     session, frame, std::move(next)),
                 "stale_ref");
           }, document->session, document->frame, id, std::move(next)),
       "stale_ref");
}

void Page::Script(const Target& on,
                  std::string command,
                  base::Value argument,
                  bool by_value,
                  Next next) {
  Send(on.session, "Runtime.callFunctionOn",
       Dict()
           .Set("functionDeclaration", kPageScript)
           .Set("objectId", on.object)
           .Set("arguments",
                ListValue()
                    .Append(Dict().Set("value", command))
                    .Append(Dict().Set("value", std::move(argument))))
           .Set("returnByValue", by_value),
       Then(
           [](Page* page, bool by_value, Next next,
              Dict result) {
             auto* object = result.FindDict("result");
             if (!object || result.contains("exceptionDetails")) {
               return page->Fail("page_unavailable");
             }
             if (const auto* code = object->FindString("value")) {
               return page->Fail(*code);
             }
             if (!by_value) {
               return std::move(next).Run(std::move(*object));
             }
             auto* value = object->FindDict("value");
             std::move(next).Run(value ? std::move(*value) : Dict());
           }, by_value, std::move(next)));
}

void Page::Click(Button button, Target control) {
  Script(control, download_ ? "download" : "click", base::Value(),
         /*by_value=*/false,
         Then(
             [](Page* page, Button button, Target control,
                Dict aim) {
               page->Send(control.session, "DOM.getContentQuads",
                          Dict().Set("objectId", Text(aim, "objectId")),
                          page->Then(&Page::Aim, button, control), "hidden");
             }, button, control));
}

void Page::Aim(Button button, Target control, Dict quads) {
  const auto at = Center(quads);
  if (!at) {
    return Fail("hidden");
  }
  // The page notices the pointer before the press.
  Watch("clicked ", control,
        Then(
            [](Page* page, Button button, Target control,
               gfx::PointF at) {
              page->aim_until_ = base::TimeTicks::Now() + base::Seconds(1);
              page->Point(button, control, at);
            }, button, control, *at));
}

// The frame's own session takes the frame's own coordinates. The browser finds
// the frame under the pointer from the last drawn picture, which can be older
// than the scroll. So press only when the pointer has arrived.
void Page::Point(Button button, Target control, gfx::PointF at) {
  Mouse(control.session, "mouseMoved", at, Dict(),
        Then(
            [](Page* page, Button button, Target control,
               gfx::PointF at, Dict) {
              page->Inspect(control, "over", base::Value(true),
                            page->Then(&Page::OnPointed, button, control, at));
            }, button, control, at));
}

void Page::OnPointed(Button button, Target control, gfx::PointF at, Dict over) {
  if (over.FindBool("ok").value_or(false)) {
    Step step = Judge("click ", "clicked ", over, /*enter=*/false, control);
    auto next = Then(&Page::Press, button, control, at, step, 0);
    return Decide(std::move(step), std::move(next),
                  Then(&Page::Click, button, control));
  }
  if (base::TimeTicks::Now() > aim_until_) {
    return Fail("covered");
  }
  content::GetUIThreadTaskRunner({})->PostDelayedTask(
      FROM_HERE, Then(&Page::Point, button, control, at),
      base::Milliseconds(20));
}

// `count` is the number of presses and releases that are done. The page can put
// something else under the pointer at any time, also while the button is down.
void Page::Press(Button button,
                 Target control,
                 gfx::PointF at,
                 Step step,
                 int count) {
  if (count == 2 * button.clicks) {
    return Pressed();
  }
  Inspect(control, "over", base::Value("again"),
          Then(
              [](Page* page, Button button, Target control, gfx::PointF at,
                 Step step, int count, Dict over) {
                const bool same =
                    over.FindBool("ok").value_or(false) &&
                    page->Judge("click ", "clicked ", over, /*enter=*/false,
                                control)
                        .IsSame(step);
                if (!same && count == 0) {
                  return page->Fail("stale_ref");
                }
                const bool up = count % 2;
                if (!same && !up) {
                  return page->Pressed();
                }
                Dict params = Dict()
                                  .Set("button", button.right ? "right" : "left")
                                  .Set("clickCount", count / 2 + 1);
                if (!same) {
                  // Up again, where it presses nothing.
                  at = gfx::PointF(-1, -1);
                  count = 2 * button.clicks - 1;
                }
                if (up) {
                  page->held_.reset();
                } else {
                  page->pressing_ = !page->download_;
                  page->held_ = Held{control.session,
                                     "Input.dispatchMouseEvent",
                                     params.Clone()
                                         .Set("type", "mouseReleased")
                                         .Set("x", -1)
                                         .Set("y", -1)};
                }
                page->Mouse(control.session,
                            up ? "mouseReleased" : "mousePressed", at,
                            std::move(params),
                            page->Then(
                                [](Page* page, Button button, Target control,
                                   gfx::PointF at, Step step, int count, Dict) {
                                  page->Press(button, control, at,
                                              std::move(step), count);
                                },
                                button, control, at, std::move(step),
                                count + 1));
              },
              button, control, at, std::move(step), count));
}

void Page::Pressed() {
  if (!download_) {
    return Settle(Dict());
  }
  action_->Extend();
  content::GetUIThreadTaskRunner({})->PostDelayedTask(
      FROM_HERE, Then(&Page::ExpectDownload), base::Seconds(5));
}

void Page::Mouse(const std::string& session,
                 std::string_view type,
                 gfx::PointF at,
                 Dict params,
                 Next next) {
  params.Set("type", type);
  params.Set("x", at.x());
  params.Set("y", at.y());
  Send(session, "Input.dispatchMouseEvent", std::move(params),
       std::move(next));
}

// Runs a command of page.js that gives facts about a control, and adds what only
// the browser can see.
void Page::Inspect(const Target& on,
                   std::string command,
                   base::Value argument,
                   Next next) {
  Script(on, std::move(command), std::move(argument), /*by_value=*/true,
         Then(
             [](Page* page, Target on, Next next, Dict facts) {
               if (!facts.contains("names") || facts.contains("none")) {
                 return std::move(next).Run(std::move(facts));
               }
               page->Script(on, "top", base::Value(), /*by_value=*/false,
                            page->Then(&Page::InspectTop, on.session,
                                       std::move(next), std::move(facts)));
             },
             on, std::move(next)));
}

void Page::InspectTop(std::string session, Next next, Dict facts, Dict top) {
  const std::string object = Text(top, "objectId");
  // The accessibility name also has text from the page's styles.
  Send(session, "Accessibility.getPartialAXTree",
       Dict().Set("objectId", object).Set("fetchRelatives", false),
       Then(
           [](Page* page, std::string session, std::string object, Next next,
              Dict facts, Dict tree) {
             for (const auto& node : Items(tree, "nodes")) {
               facts.EnsureList("names")->Append(
                   Text(Child(node.GetDict(), "name"), "value"));
             }
             page->Send(session, "DOM.describeNode",
                        Dict()
                            .Set("objectId", object)
                            .Set("depth", -1)
                            .Set("pierce", true),
                        page->Then(
                            [](Page*, Next next, Dict facts, Dict result) {
                              if (HasClosedPart(Child(result, "node"))) {
                                facts.Set("hidden", true);
                              }
                              std::move(next).Run(std::move(facts));
                            },
                            std::move(next), std::move(facts)),
                        "stale_ref");
           },
           session, object, std::move(next), std::move(facts)),
       "stale_ref");
}

void Page::Watch(std::string_view done,
                 Target control,
                 base::OnceClosure next) {
  Inspect(control, "facts", base::Value(),
          Then(
              [](Page* page, std::string done, Target control,
                 base::OnceClosure next, Dict facts) {
                if (page->Begin(page->DeedOf(
                        page->Judge("", done, facts, /*enter=*/false, control),
                        /*allowed=*/false))) {
                  std::move(next).Run();
                }
              },
              std::string(done), control, std::move(next)));
}

url::Origin Page::OriginOf(const std::string& frame) const {
  url::Origin origin;
  web_contents()->ForEachRenderFrameHost([&](content::RenderFrameHost* host) {
    // The page before this one can live on with the same token.
    if (host->IsActive() &&
        host->GetDevToolsFrameToken().ToString() == frame) {
      origin = host->GetLastCommittedOrigin();
    }
  });
  return origin;
}

Page::Step Page::Judge(std::string_view ask,
                       std::string_view done,
                       const Dict& facts,
                       bool enter,
                       const Target& on) const {
  const std::vector<std::string> languages = {
      Text(facts, "language"), ChromeTranslateClient::FromWebContents(
                                   web_contents())
                                   ->GetLanguageState()
                                   .source_language()};
  auto is = [&](std::string_view key) {
    return facts.FindBool(key).value_or(false);
  };
  const GURL link(Text(facts, "link"));
  std::string label;
  auto read = [&](std::string_view key) {
    std::vector<std::u16string> names;
    for (const auto& name : Items(facts, key)) {
      names.push_back(base::UTF8ToUTF16(name.GetString()));
      if (label.empty()) {
        label = name.GetString();
      }
    }
    return ReadNames(names, languages, link.is_valid());
  };
  Meaning meaning = read("names");
  const bool clear = meaning >= Meaning::kOrdinary && !is("partial");
  Step step;
  step.ordinary = clear && meaning == Meaning::kOrdinary;
  if (is("editor")) {
    // The name of a field is not what a press on it does. Enter presses the
    // button of its form.
    meaning = read("button");
    if (!enter) {
      step.ordinary = !is("partial");
    } else if (facts.FindList("button")) {
      step.ordinary &= meaning == Meaning::kOrdinary;
    } else {
      step.ordinary &= is("search");
    }
  }
  if (is("submits") && meaning < Meaning::kSend) {
    // "Apply" does what the list next to it says.
    meaning = std::max(meaning, read("chosen"));
  }
  const bool plain = is("submits") && is("plain");
  if (is("field")) {
    // The submit asks. What the page sends before it waits as usual.
  } else if (meaning == Meaning::kPay) {
    step.reason = "This can order something or spend money.";
  } else if (meaning == Meaning::kDelete) {
    step.reason = "This can delete, remove or cancel something.";
  } else if (meaning == Meaning::kSend) {
    step.reason = "This can send or publish something.";
  } else if (meaning == Meaning::kConfirm) {
    step.reason = "This can confirm something.";
  } else if (is("submits") && !plain) {
    step.reason = "This sends a form.";
  } else if (enter && is("editor") && !plain && !is("search")) {
    step.reason = "Enter can send this text.";
  } else if (is("hidden")) {
    step.reason = "The page hides a part of this control from Open.";
  } else if (link.is_valid() &&
             LinkActs(base::UTF8ToUTF16(link.PathForRequestPiece()))) {
    step.reason = "The address of this link says that it changes something.";
    step.about.push_back("Address: " + Quote(link.spec()));
  }
  step.ordinary &= step.reason.empty() && !is("hidden");
  step.deletes = meaning == Meaning::kDelete;

  const std::string name =
      label.empty() ? "a control without a name" : Quote(label);
  step.ask = base::StrCat({ask, name});
  step.done = base::StrCat({done, name});
  step.session = on.session;
  step.site = OriginOf(on.frame);
  step.to = step.site;
  const auto top =
      web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  step.about.insert(
      step.about.begin(),
      step.site.IsSameOriginWith(top)
          ? "Site: " + SiteName(top)
          : base::StrCat({"Site: ", SiteName(step.site), ", inside a page of ",
                          SiteName(top)}));
  if (!clear) {
    step.about.push_back("Open cannot tell what this control does.");
  }
  if (const std::string amount = Text(facts, "amount"); !amount.empty()) {
    step.about.push_back("The only amount near it on the page: " +
                         Quote(amount));
  }
  if (is("submits")) {
    const GURL to(Text(facts, "to"));
    if (to.SchemeIsHTTPOrHTTPS()) {
      step.to = url::Origin::Create(to);
      step.about.push_back("The form goes to: " + SiteName(*step.to));
    } else {
      step.to.reset();
      step.about.push_back("Open cannot tell where the form goes.");
    }
    std::vector<std::string> fields;
    for (const auto& field : Items(facts, "fields")) {
      fields.push_back(Quote(field.GetString()));
    }
    if (!fields.empty()) {
      step.about.push_back("Fields of the form: " +
                           base::JoinString(fields, ", "));
    }
  }
  return step;
}

Deed Page::DeedOf(const Step& step, bool allowed) const {
  Deed deed;
  deed.what = step.done;
  deed.ordinary = step.ordinary;
  deed.site = step.site;
  if (allowed && step.to) {
    // A page often sends more than one request for one click.
    deed.approvals.push_back({Kind::kSend, step.site, *step.to, 3});
    if (step.deletes) {
      deed.approvals.push_back({Kind::kDelete, step.site, *step.to, 1});
    }
  }
  return deed;
}

Deed Page::Scrolled() const {
  Deed deed;
  deed.what = "scrolled";
  deed.ordinary = true;
  deed.site = web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  return deed;
}

bool Page::Begin(Deed deed, base::TimeDelta window) {
  auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents());
  // The person can move the tab away while a question is open.
  if (!tab || !session_->InScope(tab)) {
    Fail("no_tab");
    return false;
  }
  action_ = control().Begin(std::move(deed), window);
  return true;
}

void Page::Decide(Step step, base::OnceClosure next, base::OnceClosure again) {
  if (control().asking()) {
    // The page already sent something when the pointer came.
    timeout_.Stop();
    return control().WhenFree(Then(&Page::Decide, std::move(step),
                                   std::move(next), std::move(again)));
  }
  StartTimeout();
  if (std::string refusal = session_->TakeRefusal(); !refusal.empty()) {
    return Fail(std::move(refusal));
  }
  const bool allowed = allowed_ == step;
  if (step.reason.empty() || allowed) {
    if (Begin(DeedOf(step, allowed))) {
      std::move(next).Run();
    }
    return;
  }
  // The control changes each time that the person says yes.
  if (++asked_ > 2) {
    return Fail("stale_ref");
  }
  Question question;
  question.title =
      base::StrCat({"Let “", session_->name(), "” ", step.ask, "?"});
  question.text = step.about;
  question.text.push_back(step.reason);
  if (step.to) {
    question.text.push_back(
        base::StrCat({"Your answer covers this step and what it sends to ",
                      SiteName(*step.to), " at once. Nothing else."}));
  }
  std::ranges::move(control().TypedText(), std::back_inserter(question.text));
  AskPerson(std::move(question),
            Then(
                [](Page* page, Step step, base::OnceClosure again,
                   Answer) {
                  page->allowed_ = std::move(step);
                  std::move(again).Run();
                }, std::move(step), std::move(again)));
}

void Page::AskPerson(Question question, base::OnceCallback<void(Answer)> next) {
  // The question has its own limit.
  timeout_.Stop();
  asking_ = true;
  session_->ShowWaiting();
  Enqueue(Then(&Page::ShowQuestion, std::move(question), std::move(next)));
}

void Page::ShowQuestion(Question question,
                        base::OnceCallback<void(Answer)> next,
                        base::ScopedClosureRunner turn) {
  auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents());
  if (!tab || !tab->GetBrowserWindowInterface()) {
    return Fail("no_answer");
  }
  turn_ = std::move(turn);
  prompt_ = Prompt::Show(tab->GetBrowserWindowInterface(), question,
                         Then(&Page::OnAnswer, std::move(next)));
}

void Page::OnAnswer(base::OnceCallback<void(Answer)> next, Answer answer) {
  ClosePrompt();
  if (!answer.allowed) {
    return Fail(answer.given ? "refused" : "no_answer");
  }
  StartTimeout();
  std::move(next).Run(answer);
}

void Page::ClosePrompt() {
  asking_ = false;
  if (prompt_) {
    Prompt::End(std::move(prompt_));
    turn_.RunAndReset();
  }
}

void Page::Select(ListValue options, Target control) {
  // An option can say "Delete".
  Inspect(control, "facts", base::Value(options.Clone()),
         Then(
             [](Page* page, ListValue options, Target control,
                Dict facts) {
               auto again = page->Then(&Page::Select, options.Clone(), control);
               page->Decide(
                   page->Judge("choose an option in ", "chose an option in ",
                               facts, /*enter=*/false, control),
                   page->Then(
                       [](Page* page, ListValue options,
                          Target control) {
                         page->Script(control, "select",
                                      base::Value(std::move(options)),
                                      /*by_value=*/true,
                                      page->Then(&Page::Settle));
                       },
                       std::move(options), control),
                   std::move(again));
             }, std::move(options), control));
}

void Page::Type(std::string text, Target control) {
  Watch("typed in ", control,
        Then(&Page::Focus, std::move(text), control));
}

void Page::Focus(std::string text, Target control) {
  action_->AddTyped(text);
  Script(control, "type", base::Value(text), /*by_value=*/true,
         Then(
             [](Page* page, std::string text, std::string session,
                Dict result) {
               if (result.FindBool("ok").value_or(false)) {
                 return page->Settle(Dict());  // A date has no text to select.
               }
               page->Send(session, "Input.dispatchKeyEvent",
                          Dict()
                              .Set("type", "rawKeyDown")
                              .Set("commands",
                                   ListValue().Append("selectAll")),
                          page->Then(&Page::Insert, text, session));
             }, text, control.session));
}

// Replaces the selected text as an input method would.
void Page::Insert(std::string text, std::string session, Dict) {
  if (text.empty()) {
    return Key(session, "Backspace", 0, std::nullopt);
  }
  Send(session, "Input.insertText", Dict().Set("text", text),
       Then(&Page::Done));
}

void Page::PressKey(std::string name, int modifiers) {
  ListFrames(Then(
      &Page::FindFocus, name,
      Then(
          [](Page* page, std::string name, int modifiers, Step step) {
            auto next = page->Then(&Page::Key, step.session, name, modifiers,
                                   std::optional(step));
            page->Decide(std::move(step), std::move(next),
                         page->Then(&Page::PressKey, name, modifiers));
          },
          name, modifiers)));
}

// Gives the step that this key takes now.
void Page::FindFocus(std::string name, base::OnceCallback<void(Step)> next) {
  auto* focused = web_contents()->GetFocusedFrame();
  const auto frame =
      focused ? std::ranges::find(frames_,
                                  focused->GetDevToolsFrameToken().ToString(),
                                  &Frame::id)
              : frames_.begin();
  if (frame == frames_.end()) {
    return Fail("covered");
  }
  OpenDocument(
      frame - frames_.begin(),
      Then(
          [](Page* page, std::string name, base::OnceCallback<void(Step)> next,
             Target document) {
            page->Inspect(document, "focus", base::Value(name),
                          page->Then(&Page::OnFocus, name, document,
                                     std::move(next)));
          },
          name, std::move(next)));
}

void Page::OnFocus(std::string name,
                   Target document,
                   base::OnceCallback<void(Step)> next,
                   Dict facts) {
  // The browser knows an editor that the script cannot see.
  if (web_contents()->IsFocusedElementEditable() &&
      !facts.FindBool("editor").value_or(false)) {
    facts.Set("editor", true);
    facts.Set("search", false);
    facts.Set("partial", true);
  }
  const bool editor = facts.FindBool("editor").value_or(false);
  const bool enter = name == "Enter";
  // Space in an editor is text. Other keys press nothing.
  Step step = Judge(base::StrCat({"press ", name, " in "}),
                    base::StrCat({"pressed ", name, " in "}), facts, enter,
                    document);
  if (name == "Delete" || name == "Backspace") {
    step.reason = editor ? "" : "This key can delete what is selected.";
    step.deletes = !editor;
    step.ordinary &= editor;
  } else if (!enter && (name != "Space" || editor)) {
    step.reason.clear();
  }
  std::move(next).Run(std::move(step));
}

void Page::Key(const std::string& session,
               std::string name,
               int modifiers,
               std::optional<Step> step) {
  const auto* key = std::ranges::find(kKeys, name, &KeyInfo::name);
  Dict event;
  event.Set("key", name == "Space" ? " " : name);
  event.Set("code", name);
  event.Set("windowsVirtualKeyCode", key->code);
  event.Set("modifiers", modifiers);
  Dict text = event.Clone().Set("type", "char").Set("text", key->text);
  Dict release = event.Clone().Set("type", "keyUp");
  event.Set("type", "rawKeyDown");
  // Space presses a button when it goes up. It goes up only here, never
  // because the command ended.
  if (!step || name != "Space") {
    held_ = Held{session, "Input.dispatchKeyEvent", release.Clone()};
  }
  pressing_ = true;
  auto up = Then(
      [](Page* page, std::string session, Dict release, Dict) {
        page->held_.reset();
        page->Send(session, "Input.dispatchKeyEvent", std::move(release),
                   page->Then(&Page::Done));
      },
      session, std::move(release));
  if (!step || key->text.empty()) {
    return Send(session, "Input.dispatchKeyEvent", std::move(event),
                std::move(up));
  }
  // The text of Enter and Space presses a button. The page hears of the key
  // first, and can move the focus. Then the text goes nowhere.
  Send(session, "Input.dispatchKeyEvent", std::move(event),
       Then(
           [](Page* page, std::string name, Step step, std::string session,
              Dict text, Next up, Dict) {
             page->FindFocus(
                 name, page->Then(
                           [](Page* page, Step step, std::string session,
                              Dict text, Next up, Step now) {
                             if (!now.IsSame(step)) {
                               // Space went nowhere, so it does not go up.
                               return page->held_
                                          ? std::move(up).Run(Dict())
                                          : page->Settle(Dict());
                             }
                             page->Send(session, "Input.dispatchKeyEvent",
                                        std::move(text), std::move(up));
                           },
                           std::move(step), session, std::move(text),
                           std::move(up)));
           },
           name, std::move(*step), session, std::move(text), std::move(up)));
}

void Page::Scroll(Dict args) {
  const std::string to = Text(args, "to");
  const std::string node = Text(args, "node");
  if (node.empty()) {
    Send("", "Page.getLayoutMetrics", Dict(),
         Then(&Page::Wheel, to, Target(), Dict()));
    return;
  }
  // Turn the wheel over this control, to scroll the list that holds it.
  Resolve(node, Then(
                    [](Page* page, std::string to,
                       Target control) {
                      page->Send(
                          control.session, "DOM.getContentQuads",
                          Dict().Set("objectId", control.object),
                          page->Then(
                              [](Page* page, std::string to,
                                 Target control, Dict quads) {
                                page->Send("", "Page.getLayoutMetrics", Dict(),
                                           page->Then(&Page::Wheel, to, control,
                                                      std::move(quads)));
                              },
                              to, control),
                          "hidden");
                    }, to));
}

void Page::Wheel(std::string to, Target over, Dict quads, Dict metrics) {
  const auto& view = Child(metrics, "cssLayoutViewport");
  const double width = Number(view, "clientWidth");
  const double height = Number(view, "clientHeight");
  const auto at = over.object.empty()
                      ? gfx::PointF(width / 2, height / 2)
                      : Center(quads);
  if (!at) {
    return Fail("hidden");
  }
  constexpr double kPart = 0.9;
  constexpr double kFar = 1e6;
  double x = 0;
  double y = 0;
  if (to == "down" || to == "up") {
    y = height * (to == "down" ? kPart : -kPart);
  } else if (to == "right" || to == "left") {
    x = width * (to == "right" ? kPart : -kPart);
  } else if (to == "bottom" || to == "top") {
    y = to == "bottom" ? kFar : -kFar;
  } else {
    return Fail("invalid_arguments");
  }
  if (!Begin(Scrolled())) {
    return;
  }
  Mouse(over.session, "mouseWheel", *at,
        Dict().Set("deltaX", x).Set("deltaY", y), Then(&Page::Done));
}

// --- Files ---

void Page::SaveFile(Target link) {
  download_ = std::make_unique<Download>(this);
  Click({.right = false, .clicks = 1}, link);
}

void Page::ExpectDownload() {
  if (!download_->started()) {
    Fail("download_failed");
  }
}

void Page::PickFiles(Target field) {
  Script(field, "files", base::Value(), /*by_value=*/true,
         Then(&Page::ShowPicker, field));
}

// The system dialog. Only the person can choose, and the agent learns only the
// names.
void Page::ShowPicker(Target field, Dict state) {
  field_ = field;
  timeout_.Stop();  // It opens for the person, who can take any time.
  session_->ShowWaiting();
  picker_ = ui::SelectFileDialog::Create(
      this, std::make_unique<ChromeSelectFilePolicy>(web_contents()));
  const GURL page = web_contents()->GetLastCommittedURL();
  picker_->SelectFile(
      state.FindBool("multiple").value_or(false)
          ? ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE
          : ui::SelectFileDialog::SELECT_OPEN_FILE,
      base::UTF8ToUTF16(base::StrCat(
          {"Choose what ", session_->name(), " can upload to ",
           SiteName(OriginOf(field.frame))})),
      base::FilePath(), nullptr, 0, base::FilePath::StringType(),
      web_contents()->GetTopLevelNativeWindow(), &page);
}

void Page::FileSelected(const ui::SelectedFileInfo& file, int) {
  SetFiles({file});
}

void Page::MultiFilesSelected(const std::vector<ui::SelectedFileInfo>& files) {
  SetFiles(files);
}

void Page::FileSelectionCanceled() {
  Fail("not_picked");
}

void Page::SetFiles(const std::vector<ui::SelectedFileInfo>& files) {
  StartTimeout();
  ListValue paths;
  for (const auto& file : files) {
    paths.Append(file.path().AsUTF8Unsafe());
  }
  // The person chose these files for this site.
  Deed deed;
  deed.what = "added files that you chose";
  deed.site = OriginOf(field_.frame);
  deed.approvals.push_back({Kind::kSend, deed.site, deed.site, 3});
  if (!Begin(std::move(deed))) {
    return;
  }
  Send(field_.session, "DOM.setFileInputFiles",
       Dict()
           .Set("objectId", field_.object)
           .Set("files", std::move(paths)),
       Then(
           [](Page* page, Dict) {
             page->Script(page->field_, "files", base::Value(),
                          /*by_value=*/true, page->Then(&Page::Settle));
           }),
       "stale_ref");
}

// --- The page's own tools ---

void Page::ListTools() {
  ListValue tools;
  for (const auto& [id, tool] : tools_) {
    const auto frame =
        std::ranges::find(frames_, Text(tool, "frameId"), &Frame::id);
    if (frame == frames_.end()) {
      continue;
    }
    Dict entry;
    entry.Set("tool", id);
    entry.Set("name", Text(tool, "name"));
    entry.Set("origin", frame->origin);
    entry.Set("description", Text(tool, "description"));
    for (const auto [from, to] :
         {std::pair("inputSchema", "input"),
          std::pair("annotations", "annotations")}) {
      if (const auto* value = tool.Find(from)) {
        entry.Set(to, value->Clone());
      }
    }
    tools.Append(std::move(entry));
  }
  Finish(Dict().Set("tools", std::move(tools)));
}

// What a permission for this tool covers. Empty: there can be none.
std::string Page::GrantFor(const Dict& tool) const {
  const auto site = OriginOf(Text(tool, "frameId"));
  const auto* schema = tool.Find("inputSchema");
  return site.opaque() || Child(tool, "annotations")
                              .FindBool("consequential")
                              .value_or(false)
             ? std::string()
             : base::StrCat({"tool ", site.Serialize(), " ", Text(tool, "name"),
                             " ",
                             HashKey(base::StrCat(
                                 {Text(tool, "description"), "\n",
                                  schema ? base::WriteJson(*schema).value_or("")
                                         : std::string()}))});
}

void Page::CallTool(std::string id, base::Value input) {
  const auto tool = tools_.find(id);
  if (tool == tools_.end()) {
    return Fail("no_page_tool");
  }
  const std::string name = Text(tool->second, "name");
  // The page can say that a tool always needs the question.
  const std::string grant = GrantFor(tool->second);
  if (!grant.empty() && session_->Allows(grant)) {
    return StartTool(tool->second.Clone(), std::move(input));
  }
  const std::string site = SiteName(OriginOf(Text(tool->second, "frameId")));
  Question question;
  question.title =
      base::StrCat({"Let “", session_->name(), "” use the page tool ",
                    Quote(name), "?"});
  question.text = {
      "Site: " + site,
      "The page says that it does this: " +
          Quote(Text(tool->second, "description")),
      "The agent gives it: " + Quote(base::WriteJson(input).value_or("")),
      "Open cannot tell what a page tool does."};
  if (!grant.empty()) {
    question.remember =
        base::StrCat({"Allow this tool on ", site, " for this session"});
  }
  AskPerson(std::move(question),
            Then(
                [](Page* page, std::string grant, Dict tool,
                   base::Value input, Answer answer) {
                  if (answer.remember) {
                    page->session_->Allow(grant);
                  }
                  page->StartTool(std::move(tool), std::move(input));
                }, grant, tool->second.Clone(), std::move(input)));
}

void Page::StartTool(Dict tool, base::Value input) {
  // The page can change the tool while the person reads.
  const std::string id = Text(tool, "toolId");
  const auto now = tools_.find(id);
  if (now == tools_.end() || now->second != tool) {
    return Fail("no_page_tool");
  }
  Deed deed;
  deed.what = "used a page tool";
  deed.site = OriginOf(Text(tool, "frameId"));
  deed.approvals.push_back({Kind::kSend, deed.site, deed.site, 3});
  if (!Begin(std::move(deed), base::Minutes(2))) {
    return;
  }
  Send(Text(tool, "session"), "WebMCP.invokeTool",
       Dict()
           .Set("frameId", Text(tool, "frameId"))
           .Set("toolId", id)
           .Set("input", std::move(input)),
       Then(
           [](Page* page, Dict started) {
             page->invocation_ = Text(started, "invocationId");
           }),
       "no_page_tool");
}

}  // namespace open_desktop::agents
