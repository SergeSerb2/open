#ifndef OPEN_AUTOMATION_EXTENSIONS_H_
#define OPEN_AUTOMATION_EXTENSIONS_H_

#include <optional>
#include <string>

#include "base/callback_list.h"
#include "open/automation/commands.h"

namespace open_desktop::automation {

base::RepeatingCallbackList<void(const std::string&, int)>& InstallPrompts();
std::optional<base::DictValue> InstallDialog(BrowserWindowInterface* window);
void ExtensionCommand(std::string_view command,
                      BrowserWindowInterface* window,
                      const base::DictValue& args,
                      Reply reply);
void EvaluatePopup(const std::string& popup,
                   const std::string& script,
                   Reply reply);

}  // namespace open_desktop::automation

#endif  // OPEN_AUTOMATION_EXTENSIONS_H_
