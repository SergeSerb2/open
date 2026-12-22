#ifndef OPEN_AGENTS_PAGE_H_
#define OPEN_AGENTS_PAGE_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/agents/control.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace open_desktop::agents {

using Dict = base::DictValue;
// An error is a code from open/agent/errors.go.
using Reply = base::OnceCallback<void(base::expected<Dict, std::string>)>;

bool IsWebPage(const GURL& url);

// One tab for one connected agent. It runs one command at a time through a
// DevTools client inside this process. The agent never sees that protocol.
// isolated.go has the same steps for a separate browser.
class Page : public content::DevToolsAgentHostClient,
             public content::WebContentsObserver,
             public ui::SelectFileDialog::Listener {
 public:
  Page(Session& session, content::WebContents* contents);
  ~Page() override;

  void Run(const std::string& command, const Dict& args, Reply reply);
  // Ends the running command with this code.
  void Fail(std::string code);

 private:
  using Next = base::OnceCallback<void(Dict)>;
  struct Call {
    std::string session;
    Next next;
    std::string error;
  };
  // One page load in one frame. Its number is never used again, so a node
  // such as "3.41" cannot reach a later document.
  struct Document {
    std::string session, frame, url;
  };
  struct Frame {
    std::string session, id, url, origin, parent;
  };
  struct Target {
    std::string session, object, frame;
  };
  struct Button {
    bool right = false;
    int clicks = 1;
  };
  class Download;
  // What the browser knows about a control before it presses.
  struct Step {
    std::string ask, done;       // "click “Send”" and "clicked “Send”"
    std::vector<std::string> about;  // Lines for the question.
    std::string reason;          // Empty: no question is necessary.
    bool ordinary = false;       // Proven to be harmless. See Deed.
    bool deletes = false;
    url::Origin site;
    std::optional<url::Origin> to;  // Null: nobody knows where the form goes.
    std::string session;            // Of the control's frame.
    bool operator==(const Step&) const = default;
    // The same control still does the same. Text around it can change.
    bool IsSame(const Step& other) const {
      return ask == other.ask && reason == other.reason &&
             ordinary == other.ordinary && deletes == other.deletes &&
             site == other.site && to == other.to && session == other.session;
    }
  };
  // The event that ends a press.
  struct Held {
    std::string session, method;
    Dict event;
  };

  // content::DevToolsAgentHostClient:
  void DispatchProtocolMessage(content::DevToolsAgentHost* host,
                               base::span<const uint8_t> message) override;
  void AgentHostClosed(content::DevToolsAgentHost* host) override;
  bool MayAttachToURL(const GURL& url, bool is_webui) override;
  bool MayAttachToWorker(content::DevToolsAgentHost* host) override;
  bool IsTrusted() override;
  bool MayWriteLocalFiles() override;

  // content::WebContentsObserver:
  void DidStopLoading() override;
  void WebContentsDestroyed() override;
  void PrimaryPageChanged(content::Page& page) override;

  // ui::SelectFileDialog::Listener:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override;
  void MultiFilesSelected(
      const std::vector<ui::SelectedFileInfo>& files) override;
  void FileSelectionCanceled() override;

  void Attach();
  void Prepare(const std::string& session);
  void OnPrepared(std::string session, Dict);
  void Handle(Dict message);
  // Null `result`: the call failed.
  void OnReply(Call call, Dict* result);
  void HandleEvent(std::string_view method,
                   const std::string& session,
                   const Dict& params);
  void Forget(const std::string& frame);

  // Sends one protocol message. A failed one ends the command with `error`.
  // With an empty `error`, `next` gets an empty result.
  void Send(const std::string& session,
            std::string_view method,
            Dict params,
            Next next,
            std::string error = "page_unavailable");
  void StartTimeout();
  void Start(std::string command, Dict args);
  void Finish(Dict result);
  void Done(Dict);
  // Finishes after an action. A page answers an event at once in most cases,
  // so this waits a moment for the request that needs the person.
  void Settle(Dict result);
  void Report(Dict result);

  // Bound to the running command. Nothing runs after its reply.
  template <typename Method, typename... Args>
  auto Then(Method method, Args&&... args) {
    return base::BindOnce(method, running_.GetWeakPtr(),
                          std::forward<Args>(args)...);
  }
  // The same for a small step without a name: [](Page* page, ...) { ... }.
  // Do not give a WeakPtr to a lambda. That does not cancel it.
  template <typename Step, typename... Args>
    requires(std::is_class_v<Step>)
  auto Then(Step step, Args&&... args) {
    return Bind(step, +step, std::forward<Args>(args)...);
  }
  template <typename Step, typename... All, typename... Args>
  auto Bind(Step step, void (*)(Page*, All...), Args&&... args) {
    return base::BindOnce(&Page::Do<Step, All...>, running_.GetWeakPtr(),
                          step, std::forward<Args>(args)...);
  }
  template <typename Step, typename... All>
  void Do(Step step, All... args) {
    step(this, std::move(args)...);
  }

  void ListFrames(base::OnceClosure next);
  void ListSession(size_t index, base::OnceClosure next);
  void OnFrameTree(size_t index, base::OnceClosure next, Dict result);
  void AddFrames(const std::string& session, const Dict& tree);

  void ReadFrame(size_t index);
  void OnTree(size_t index, Dict result);
  void OpenDocument(size_t index, base::OnceCallback<void(Target)> next);
  void MarkFrame(size_t index);
  void OnMarked(size_t index);
  void OnOwner(size_t index, Dict result);
  Dict Trim(const Dict& node, int document) const;

  const Document* Locate(const std::string& node, int* id);
  // Gives the control to `next` as an object of the agent's own script world.
  void Resolve(const std::string& node, base::OnceCallback<void(Target)> next);
  // Runs a command of page.js on the control.
  void Script(const Target& on,
              std::string command,
              base::Value argument,
              bool by_value,
              Next next);

  void OnNode(Dict args, Dict result);
  void CoverSecrets(size_t index);
  void Shoot(Dict metrics);
  // Gives the picture only if every cover is still there.
  void CheckCovers(size_t index, std::string image);
  void Click(Button button, Target control);
  void Aim(Button button, Target control, Dict quads);
  void Point(Button button, Target control, gfx::PointF at);
  void OnPointed(Button button, Target control, gfx::PointF at, Dict over);
  // Begins an action that asks nothing by itself: the pointer comes, or text.
  void Watch(std::string_view done, Target control, base::OnceClosure next);
  void Inspect(const Target& on,
               std::string command,
               base::Value argument,
               Next next);
  void InspectTop(std::string session, Next next, Dict facts, Dict top);
  url::Origin OriginOf(const std::string& frame) const;
  Step Judge(std::string_view ask,
             std::string_view done,
             const Dict& facts,
             bool enter,
             const Target& on) const;
  Deed DeedOf(const Step& step, bool allowed) const;
  Deed Scrolled() const;
  // Opens the window for the requests of an action. False: the command ended,
  // because the tab is not the agent's any more.
  bool Begin(Deed deed, base::TimeDelta window = base::Seconds(5));
  // Continues with `next`, or asks the person first. After an answer it runs
  // `again`, because the page can be different then.
  void Decide(Step step, base::OnceClosure next, base::OnceClosure again);
  void AskPerson(Question question, base::OnceCallback<void(Answer)> next);
  void ShowQuestion(Question question,
                    base::OnceCallback<void(Answer)> next,
                    base::ScopedClosureRunner turn);
  void OnAnswer(base::OnceCallback<void(Answer)> next, Answer answer);
  void ClosePrompt();
  Control& control() const { return Control::For(web_contents()); }
  Control* FindControl() const {
    return web_contents() ? Control::FromWebContents(web_contents()) : nullptr;
  }
  void Press(Button button,
             Target control,
             gfx::PointF at,
             Step step,
             int count);
  void Pressed();
  void Mouse(const std::string& session,
             std::string_view type,
             gfx::PointF at,
             Dict params,
             Next next);
  void Select(base::ListValue options, Target control);
  void Type(std::string text, Target control);
  void Focus(std::string text, Target control);
  void Insert(std::string text, std::string session, Dict);
  void PressKey(std::string name, int modifiers);
  void FindFocus(std::string name, base::OnceCallback<void(Step)> next);
  void OnFocus(std::string name,
               Target document,
               base::OnceCallback<void(Step)> next,
               Dict facts);
  // Without a `step`, the key is one that presses nothing.
  void Key(const std::string& session,
           std::string name,
           int modifiers,
           std::optional<Step> step);
  void Scroll(Dict args);
  void Wheel(std::string to, Target over, Dict quads, Dict metrics);
  void SaveFile(Target link);
  void ExpectDownload();
  void PickFiles(Target field);
  void ShowPicker(Target field, Dict state);
  void SetFiles(const std::vector<ui::SelectedFileInfo>& files);
  void ListTools();
  void CallTool(std::string id, base::Value input);
  std::string GrantFor(const Dict& tool) const;
  void StartTool(Dict tool, base::Value input);

  const raw_ref<Session> session_;  // It owns this object.
  scoped_refptr<content::DevToolsAgentHost> host_;
  // The page first, then its frames in other processes.
  std::vector<std::string> sessions_;
  std::map<int, Document> documents_;
  std::map<std::string, int> numbers_;  // Frame to its current document.
  std::map<std::string, Dict> tools_;
  std::map<int, Call> calls_;
  std::map<std::string, int> preparing_;  // Open setup calls of each session.
  base::OnceClosure prepared_;

  Reply reply_;
  bool dialog_ = false;    // The person has to answer the page's dialog.
  bool pressing_ = false;  // A press can close the page.
  std::optional<Held> held_;
  scoped_refptr<Action> action_;  // What the command began.
  int asked_ = 0;
  bool mark_ = false;
  bool shooting_ = false;
  std::vector<std::string> secrets_;  // Fields that a picture must not show.
  std::vector<Target> covered_;
  base::OnceClosure loaded_;
  std::vector<Frame> frames_;
  base::ListValue output_;
  base::TimeTicks aim_until_;
  std::string invocation_;
  std::unique_ptr<Download> download_;
  scoped_refptr<ui::SelectFileDialog> picker_;
  Target field_;
  std::optional<Step> allowed_;  // The step that the person allowed.
  bool asking_ = false;
  std::unique_ptr<Prompt> prompt_;
  base::ScopedClosureRunner turn_;
  base::OneShotTimer timeout_;
  // A hidden page handles input seconds late. This keeps it awake while the
  // agent works.
  base::ScopedClosureRunner awake_;
  base::OneShotTimer sleep_;

  base::WeakPtrFactory<Page> running_{this};
  base::WeakPtrFactory<Page> weak_{this};
};

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_PAGE_H_
