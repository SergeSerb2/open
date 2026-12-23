#ifndef OPEN_AUTOMATION_COMMANDS_H_
#define OPEN_AUTOMATION_COMMANDS_H_

#include <string_view>

#include "base/functional/callback.h"
#include "base/values.h"
#include "build/build_config.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/native_ui_types.h"

class BrowserView;
class BrowserWindowInterface;
namespace views {
class WebView;
class Widget;
}

namespace open_desktop::automation {

using Reply = base::OnceCallback<void(base::DictValue)>;

base::DictValue Success(base::Value result = {});
base::DictValue Error(std::string_view code,
                      std::string_view message,
                      base::DictValue data = {});
base::ListValue Windows();
void Dispatch(std::string_view command,
              const base::DictValue& args,
              Reply reply);

void PanelCommand(std::string_view command,
                  BrowserWindowInterface* window,
                  const base::DictValue& args,
                  Reply reply);

base::DictValue SendKey(BrowserWindowInterface* window,
                        const base::DictValue& args);
base::DictValue SendText(BrowserWindowInterface* window, std::string_view text);
base::DictValue SendClick(BrowserWindowInterface* window,
                          gfx::Point point,
                          const base::DictValue& args);
base::DictValue SendDrag(BrowserWindowInterface* window,
                         gfx::Point from,
                         gfx::Point to,
                         int steps,
                         bool cancel);
base::DictValue SendKeyNative(gfx::NativeWindow native,
                              const base::DictValue& args);
base::DictValue SendTextNative(gfx::NativeWindow native,
                               views::WebView* web,
                               std::string_view text);
base::DictValue SendClickNative(gfx::NativeWindow native,
                                gfx::Point point,
                                const base::DictValue& args);
#if BUILDFLAG(IS_MAC)
base::DictValue MacScreenGeometry(BrowserView* view);
base::DictValue MacDialogGeometry(views::Widget* widget);
void ClickMacCloseButton(views::Widget* widget);
base::DictValue SetMacMenubarProgress(BrowserWindowInterface* window,
                                      int percent);
base::DictValue DragMacCaption(BrowserWindowInterface* window,
                               const base::DictValue& args);
// Send a window-local move through the sidebar's native event handler.
base::DictValue MoveInWindow(BrowserWindowInterface* window, gfx::Point point);
// Chooses "new-tab" or "settings" in the application's menu bar.
base::DictValue ChooseMenuBarItem(std::string_view item);
#endif

}  // namespace open_desktop::automation
#endif  // OPEN_AUTOMATION_COMMANDS_H_
