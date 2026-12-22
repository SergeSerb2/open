#ifndef OPEN_AGENTS_PROMPT_H_
#define OPEN_AGENTS_PROMPT_H_

#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/values.h"
#include "open/agents/store.h"

class BrowserWindowInterface;

namespace open_desktop::agents {

struct Question {
  std::string title;
  std::vector<std::string> text;
  bool levels = false;   // Let the person pick a level.
  std::string remember;  // The label of a checkbox. Empty: no checkbox.
};

struct Answer {
  bool allowed = false;
  // False if the dialog closed by itself, for example after two minutes. That
  // is a no, but not a refusal by the person.
  bool given = false;
  Level level = Level::kRead;
  bool remember = false;
};

// A native question over the browser window. Don't Allow is the default. A page
// cannot reach it, and an agent has no input for it.
class Prompt {
 public:
  using Callback = base::OnceCallback<void(Answer)>;
  virtual ~Prompt() = default;
  static std::unique_ptr<Prompt> Show(BrowserWindowInterface* window,
                                      const Question& question,
                                      Callback answer);
  // Closes the dialog. The callback does not run any more. Safe inside the
  // callback too, when the dialog is still on the stack.
  static void End(std::unique_ptr<Prompt> prompt);

  // For the automation socket of the tests. `button` is `accept` or `cancel`.
  static base::Value Read();
  static bool Respond(const std::string& button, Level level, bool remember);

 private:
  virtual void Close() = 0;
};

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_PROMPT_H_
