#import <Cocoa/Cocoa.h>

#include "base/strings/string_split.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "open/automation/commands.h"
#include "ui/base/base_window.h"
#include "ui/events/keycodes/keyboard_code_conversion_mac.h"
#include "ui/gfx/native_ui_types.h"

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

void DispatchKey(NSWindow* window,
                 uint16_t code,
                 NSEventModifierFlags flags,
                 NSString* characters,
                 NSString* unmodified) {
  for (NSEventType type : {NSEventTypeKeyDown, NSEventTypeKeyUp}) {
    NSEvent* event =
        [NSEvent keyEventWithType:type
                               location:NSZeroPoint
                          modifierFlags:flags
                              timestamp:NSProcessInfo.processInfo.systemUptime
                           windowNumber:window.windowNumber
                                context:nil
                             characters:characters
            charactersIgnoringModifiers:unmodified
                              isARepeat:NO
                                keyCode:code];
    if (type == NSEventTypeKeyDown) {
      [NSApp sendEvent:event];
    } else {
      // AppKit drops key-up when there is no system key window.
      [window sendEvent:event];
    }
  }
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
    DispatchKey(native, code, flags,
                [NSString stringWithCharacters:&character length:1],
                [NSString stringWithCharacters:&plain length:1]);
  }
  return Success();
}

base::DictValue SendText(BrowserWindowInterface* window,
                         std::string_view text) {
  NSWindow* native = window->GetWindow()->GetNativeWindow().GetNativeNSWindow();
  NSString* string = base::SysUTF8ToNSString(text);
  // Feed text through the same in-process event path as a physical key.
  // A composed character travels whole, including surrogate pairs.
  [string
      enumerateSubstringsInRange:NSMakeRange(0, string.length)
                         options:NSStringEnumerationByComposedCharacterSequences
                      usingBlock:^(NSString* character, NSRange, NSRange,
                                   BOOL*) {
                        auto key = [character characterAtIndex:0] == ' '
                                       ? ui::VKEY_SPACE
                                       : ui::KeyboardCodeFromCharCode(
                                             [character characterAtIndex:0]);
                        unichar plain, modified;
                        const int code = ui::MacKeyCodeForWindowsKeyCode(
                            key, 0, &plain, &modified);
                        DispatchKey(native, code < 0 ? UINT16_MAX : code, 0,
                                    character, character);
                      }];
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
  if (button && *button != "left") {
    return Error("not_implemented", "Mouse button",
                 base::DictValue().Set("arg", "button").Set("value", *button));
  }
  NSWindow* native = window->GetWindow()->GetNativeWindow().GetNativeNSWindow();
  NSView* content = native.contentView;
  NSPoint local = NSMakePoint(
      point.x(),
      content.isFlipped ? point.y() : NSHeight(content.bounds) - point.y());
  NSPoint location = [content convertPoint:local toView:nil];
  // Headless NSWindows are never ordered onto the display. Resolve the
  // responder through AppKit's window-wide hit test and deliver both halves
  // to it, as NSWindow does for an ordinary mouse sequence.
  NSView* hit = [content hitTest:[content.superview convertPoint:location
                                                        fromView:nil]];
  if (!hit) {
    return Error("not_visible", "No view at target center");
  }
  for (int i = 0; i < count; ++i) {
    for (NSEventType type :
         {NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp}) {
      NSEvent* event =
          [NSEvent mouseEventWithType:type
                             location:location
                        modifierFlags:flags
                            timestamp:NSProcessInfo.processInfo.systemUptime
                         windowNumber:native.windowNumber
                              context:nil
                          eventNumber:0
                           clickCount:i + 1
                             pressure:type == NSEventTypeLeftMouseDown ? 1 : 0];
      if (type == NSEventTypeLeftMouseDown) {
        [hit mouseDown:event];
      } else {
        [hit mouseUp:event];
      }
    }
  }
  return Success(
      base::Value(base::DictValue().Set("x", point.x()).Set("y", point.y())));
}

}  // namespace open_desktop::automation
