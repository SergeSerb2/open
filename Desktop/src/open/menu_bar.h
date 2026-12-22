#ifndef OPEN_MENU_BAR_H_
#define OPEN_MENU_BAR_H_

#include "ui/gfx/native_ui_types.h"

class BrowserWindowInterface;
class Profile;

// The macOS menu bar's own path to Open's surfaces. This header has its own
// GN target, because //chrome/browser/ui/cocoa cannot depend on
// //chrome/browser:core, which holds the definitions (overlays.cc).
namespace open_desktop {

// The window of `profile` that a menu command should use when the key window
// cannot run it, or null. A Little window counts only if it was active last.
BrowserWindowInterface* MenuTargetWindow(Profile* profile);

// Whether New Tab can run in this normal window.
bool CanOpenNewTab(BrowserWindowInterface* window);

// File > New Tab while `window` is key. From a window without Open's surfaces
// it uses, or opens, a normal window.
bool CanRunNewTabItem(gfx::NativeWindow window);
void RunNewTabItem(gfx::NativeWindow window);

// True when Open Desktop's on-device translation feature is configured.
bool IsTranslateFeatureAvailable();

// Syncs NSApp.mainMenu item key equivalents with `profile`'s effective
// shortcuts and records overridden commands for hidden macOS shortcut tables.
void SyncMenuBarShortcuts(Profile* profile);

// True when a hidden macOS shortcut for `command_id` has been overridden in
// Open's shortcut settings and must not fire under its stock key.
bool IsMenuCommandShortcutOverridden(int command_id);

}  // namespace open_desktop

#endif  // OPEN_MENU_BAR_H_
