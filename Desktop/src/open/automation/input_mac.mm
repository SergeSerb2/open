#include "open/automation/commands.h"

#import <Cocoa/Cocoa.h>

#include "base/strings/string_split.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "open/overlays.h"
#include "open/surfaces.h"
#include "ui/base/base_window.h"
#include "ui/events/keycodes/keyboard_code_conversion_mac.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"

namespace open_desktop::automation {
namespace {

bool AddModifier(std::string_view name, NSEventModifierFlags& flags) {
  if (name == "Accel" || name == "Meta") {
    flags |= NSEventModifierFlagCommand;
  } else if (name == "Ctrl") {
    flags |= NSEventModifierFlagControl;
  } else if (name == "Alt") {
    flags |= NSEventModifierFlagOption;
  } else if (name == "Shift") {
    flags |= NSEventModifierFlagShift;
  } else {
    return false;
  }
  return true;
}

ui::KeyboardCode Key(std::string_view name) {
  if (name == "*")
    return ui::VKEY_8;
  if (name == "F3")
    return ui::VKEY_F3;
  if (name == "F5")
    return ui::VKEY_F5;
  if (name.size() == 1) {
    return ui::KeyboardCodeFromCharCode(name.front());
  }
  if (name == "Tab")
    return ui::VKEY_TAB;
  if (name == "Enter")
    return ui::VKEY_RETURN;
  if (name == "Escape")
    return ui::VKEY_ESCAPE;
  if (name == "Backspace")
    return ui::VKEY_BACK;
  if (name == "ArrowLeft")
    return ui::VKEY_LEFT;
  if (name == "ArrowRight")
    return ui::VKEY_RIGHT;
  if (name == "ArrowUp")
    return ui::VKEY_UP;
  if (name == "ArrowDown")
    return ui::VKEY_DOWN;
  return ui::VKEY_UNKNOWN;
}

}  // namespace

base::DictValue SendKey(BrowserWindowInterface* window,
                        const base::DictValue& args) {
  auto chord =
      base::SplitStringPiece(*args.FindString("chord"), "+",
                             base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  const int repeat = args.FindInt("repeat").value_or(1);
  if (chord.empty() || repeat < 1) {
    return Error("invalid_args", "Expected chord and positive repeat");
  }
  const auto key = Key(chord.back());
  chord.pop_back();
  NSEventModifierFlags flags = 0;
  for (auto modifier : chord) {
    if (!AddModifier(modifier, flags)) {
      return Error("invalid_args", "Unknown modifier");
    }
  }
  unichar plain, character;
  const int code =
      ui::MacKeyCodeForWindowsKeyCode(key, flags, &plain, &character);
  if (code < 0) {
    return Error("invalid_args", "Unknown key");
  }
  NSWindow* native = window->GetWindow()->GetNativeWindow().GetNativeNSWindow();
  for (int i = 0; i < repeat; ++i) {
    for (NSEventType type : {NSEventTypeKeyDown, NSEventTypeKeyUp}) {
      NSEvent* event = [NSEvent
                     keyEventWithType:type
                             location:NSZeroPoint
                        modifierFlags:flags
                            timestamp:NSProcessInfo.processInfo.systemUptime
                         windowNumber:native.windowNumber
                              context:nil
                           characters:[NSString stringWithCharacters:&character
                                                              length:1]
          charactersIgnoringModifiers:[NSString stringWithCharacters:&plain
                                                              length:1]
                            isARepeat:NO
                              keyCode:code];
      if (type == NSEventTypeKeyDown) {
        [NSApp sendEvent:event];
      } else {
        // AppKit drops key-up when there is no system key window.
        [native sendEvent:event];
      }
    }
  }
  return Success();
}

base::DictValue SendText(BrowserWindowInterface* window,
                         std::string_view text) {
  if (text.empty()) {
    return Success();
  }
  NSWindow* native = window->GetWindow()->GetNativeWindow().GetNativeNSWindow();
  NSResponder* responder = native.firstResponder;
  if (auto* view = BrowserView::GetBrowserViewForBrowser(window)) {
    auto* focused = view->GetFocusManager()->GetFocusedView();
    auto* sidebar =
        static_cast<views::WebView*>(view->GetViewByID(kSidebarViewId));
    auto* page = view->GetActiveContentsWebView();
    auto* web = (sidebar && sidebar->Contains(focused)) ? sidebar
                : (page && page->Contains(focused))     ? page
                                                        : nullptr;
    if (web && web->web_contents() &&
        web->web_contents()->GetRenderWidgetHostView()) {
      responder = web->web_contents()
                      ->GetRenderWidgetHostView()
                      ->GetNativeView()
                      .GetNativeNSView();
    }
  }
  if (![responder conformsToProtocol:@protocol(NSTextInputClient)]) {
    return Error("not_visible", "No focused text input");
  }
  // Commit through the same AppKit responder entry point used by input
  // methods. The whole string arrives before suggestions can move focus.
  [(id<NSTextInputClient>)responder insertText:base::SysUTF8ToNSString(text)
                              replacementRange:NSMakeRange(NSNotFound, 0)];
  return Success();
}

base::DictValue SendClick(BrowserWindowInterface* window,
                          gfx::Point point,
                          const base::DictValue& args) {
  NSEventModifierFlags flags = 0;
  if (auto* modifiers = args.FindList("modifiers")) {
    for (const auto& modifier : *modifiers) {
      if (!modifier.is_string() || !AddModifier(modifier.GetString(), flags)) {
        return Error("invalid_args", "Unknown modifier");
      }
    }
  }
  const auto* button = args.FindString("button");
  const int count = args.FindInt("count").value_or(1);
  if (count < 1) {
    return Error("invalid_args", "Expected positive click count");
  }
  const bool right = button && *button == "right";
  if (button && !right && *button != "left") {
    return Error("not_implemented", "Mouse button",
                 base::DictValue().Set("arg", "button").Set("value", *button));
  }
  NSWindow* native = window->GetWindow()->GetNativeWindow().GetNativeNSWindow();
  NSView* content = native.contentView;
  NSPoint local = NSMakePoint(
      point.x(),
      content.isFlipped ? point.y() : NSHeight(content.bounds) - point.y());
  NSPoint location = [content convertPoint:local toView:nil];
  // A headless Little Open window resizes before it is ordered. Its native
  // content view can still have the initial frame height. Convert the page
  // point through the live renderer while preserving AppKit hit testing.
  auto* browser = BrowserView::GetBrowserViewForBrowser(window);
  const auto* surface = args.FindStringByDottedPath("target.surface");
  if (surface && *surface == "page" && GetFrameMode(browser).little) {
    auto* page = browser->GetActiveContentsWebView();
    auto* renderer = page->web_contents()->GetRenderWidgetHostView();
    if (!renderer)
      return Error("not_visible", "Page renderer not attached");
    NSView* web = renderer->GetNativeView().GetNativeNSView();
    auto origin = page->GetBoundsInScreen().origin() -
                  browser->GetWidget()->GetClientAreaBoundsInScreen().origin();
    const auto p = point - origin;
    location =
        [web convertPoint:NSMakePoint(p.x(), web.isFlipped
                                                 ? p.y()
                                                 : NSHeight(web.bounds) - p.y())
                   toView:nil];
  }
  // Headless NSWindows are never ordered onto the display. Resolve the
  // responder through AppKit's window-wide hit test and deliver both halves
  // to it, as NSWindow does for an ordinary mouse sequence.
  for (int i = 0; i < count; ++i) {
    NSView* hit = nil;
    const auto down =
        right ? NSEventTypeRightMouseDown : NSEventTypeLeftMouseDown;
    const auto up = right ? NSEventTypeRightMouseUp : NSEventTypeLeftMouseUp;
    for (NSEventType type : {down, up}) {
      NSEvent* event =
          [NSEvent mouseEventWithType:type
                             location:location
                        modifierFlags:flags
                            timestamp:NSProcessInfo.processInfo.systemUptime
                         windowNumber:native.windowNumber
                              context:nil
                          eventNumber:0
                           clickCount:i + 1
                             pressure:type == down ? 1 : 0];
      if (type == down) {
        if (HandleOverlayEvent(event))
          break;
        // Dismissal can destroy the old responder.
        hit = [content hitTest:[content.superview convertPoint:location
                                                      fromView:nil]];
        if (!hit)
          return Error("not_visible", "No view at target center");
        if (right)
          [hit rightMouseDown:event];
        else
          [hit mouseDown:event];
      } else if (right) {
        [hit rightMouseUp:event];
      } else {
        [hit mouseUp:event];
      }
    }
  }
  return Success(
      base::Value(base::DictValue().Set("x", point.x()).Set("y", point.y())));
}

}  // namespace open_desktop::automation
