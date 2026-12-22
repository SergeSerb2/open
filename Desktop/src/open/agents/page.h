#ifndef OPEN_AGENTS_PAGE_H_
#define OPEN_AGENTS_PAGE_H_

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/gurl.h"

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
  Page(content::WebContents* contents,
       std::string agent,
       base::RepeatingClosure changed);
  ~Page() override;

  void Run(const std::string& command, const Dict& args, Reply reply);
  // Ends the running command with this code.
  void Fail(std::string code);
  bool paused() const { return paused_; }
  void Continue() { paused_ = false; }

  // The form throttle calls this. The agent hears about it with its next
  // command, because a page can submit long after the click.
  void SetBlocked() { blocked_ = true; }
  bool TakeBlocked() { return std::exchange(blocked_, false); }

 private:
  using Next = base::OnceCallback<void(Dict)>;
  struct Call {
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
    std::string session, object;
  };
  struct Button {
    bool right = false;
    int clicks = 1;
  };
  class Download;

  // content::DevToolsAgentHostClient:
  void DispatchProtocolMessage(content::DevToolsAgentHost* host,
                               base::span<const uint8_t> message) override;
  void AgentHostClosed(content::DevToolsAgentHost* host) override;
  bool MayAttachToURL(const GURL& url, bool is_webui) override;
  bool MayAttachToWorker(content::DevToolsAgentHost* host) override;
  bool IsTrusted() override;
  bool MayWriteLocalFiles() override;

  // content::WebContentsObserver:
  void DidGetUserInteraction(const blink::WebInputEvent& event) override;
  void DidStopLoading() override;
  void WebContentsDestroyed() override;

  // ui::SelectFileDialog::Listener:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override;
  void MultiFilesSelected(
      const std::vector<ui::SelectedFileInfo>& files) override;
  void FileSelectionCanceled() override;

  void Attach();
  void Prepare(const std::string& session);
  void Handle(Dict message);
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
  void Start(std::string command, Dict args);
  void Finish(Dict result);
  void Done(Dict);

  // Bound to the running command. Nothing runs after its reply.
  template <typename Method, typename... Args>
  auto Then(Method method, Args&&... args) {
    return base::BindOnce(method, running_.GetWeakPtr(),
                          std::forward<Args>(args)...);
  }

  void ListFrames(base::OnceClosure next);
  void ListSession(size_t index, base::OnceClosure next);
  void OnFrameTree(size_t index, base::OnceClosure next, Dict result);
  void AddFrames(const std::string& session, const Dict& tree);

  void ReadFrame(size_t index);
  void OnTree(size_t index, Dict result);
  void MarkFrame(size_t index);
  void MarkDocument(size_t index, Dict document);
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
  void Shoot(Dict metrics);
  void Click(Button button, Target control);
  void Aim(Button button, Target control, Dict quads);
  void Point(Button button, Target control, gfx::PointF at);
  void OnPointed(Button button, Target control, gfx::PointF at, Dict over);
  void Press(Button button, std::string session, gfx::PointF at, int step);
  void Mouse(const std::string& session,
             std::string_view type,
             gfx::PointF at,
             Dict params,
             Next next);
  void Type(std::string text, Target control);
  void Insert(std::string text, std::string session, Dict);
  void Key(const std::string& session, std::string name, int modifiers);
  void Scroll(Dict args);
  void Wheel(std::string to, Target over, Dict quads, Dict metrics);
  void SaveFile(Target link);
  void ExpectDownload();
  void PickFiles(Target field);
  void ShowPicker(Target field, Dict state);
  void SetFiles(const std::vector<ui::SelectedFileInfo>& files);
  void ListTools();
  void CallTool(std::string id, base::Value input);

  const std::string agent_;
  const base::RepeatingClosure changed_;
  scoped_refptr<content::DevToolsAgentHost> host_;
  // The page first, then its frames in other processes.
  std::vector<std::string> sessions_;
  std::map<int, Document> documents_;
  std::map<std::string, int> numbers_;  // Frame to its current document.
  std::map<std::string, Dict> tools_;
  std::map<int, Call> calls_;

  Reply reply_;
  bool paused_ = false;
  bool blocked_ = false;
  bool dialog_ = false;    // The person has to answer the page's dialog.
  bool pressing_ = false;  // A press can close the page.
  bool mark_ = false;
  base::OnceClosure loaded_;
  std::vector<Frame> frames_;
  base::ListValue output_;
  base::TimeTicks aim_until_;
  std::string invocation_;
  std::unique_ptr<Download> download_;
  scoped_refptr<ui::SelectFileDialog> picker_;
  Target field_;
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
