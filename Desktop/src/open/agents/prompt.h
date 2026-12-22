#ifndef OPEN_AGENTS_PROMPT_H_
#define OPEN_AGENTS_PROMPT_H_

#include <memory>
#include <string>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/values.h"
#include "open/agents/store.h"

class BrowserWindowInterface;

namespace open_desktop::agents {

// The native question "May this agent use your browser?". Destroy it to close
// the dialog without an answer.
class Prompt {
 public:
  // No level: the person refused. The callback does not run when the dialog
  // goes away without an answer, for example with its window.
  using Answer = base::OnceCallback<void(std::optional<Level>)>;
  virtual ~Prompt() = default;
  static std::unique_ptr<Prompt> Show(BrowserWindowInterface* window,
                                      const std::string& name,
                                      const base::FilePath& program,
                                      const base::FilePath& parent,
                                      Answer answer,
                                      base::OnceClosure gone);

  // For the automation socket of the tests. `button` is `accept` or `cancel`.
  static base::Value Read();
  static bool Respond(const std::string& button, Level level);
};

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_PROMPT_H_
