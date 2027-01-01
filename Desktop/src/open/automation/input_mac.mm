#include "open/automation/commands.h"

#import <Cocoa/Cocoa.h>

#include <array>
#include <optional>

#include "base/command_line.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/app/chrome_command_ids.h"
#import "chrome/browser/app_controller_mac.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_frame_view_mac.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/layout/browser_view_layout_params.h"
#include "components/remote_cocoa/app_shim/native_widget_ns_window_bridge.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "open/chrome_views.h"
#include "open/overlays.h"
#include "open/panels.h"
#include "open/site_control.h"
#include "open/surfaces.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/base/base_window.h"
#include "ui/base/hit_test.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_code_conversion_mac.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/cocoa/native_widget_mac_ns_window_host.h"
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
  if (name == "F1")
    return ui::VKEY_F1;
  if (name == "F2")
    return ui::VKEY_F2;
  if (name == "F3")
    return ui::VKEY_F3;
  if (name == "F4")
    return ui::VKEY_F4;
  if (name == "F5")
    return ui::VKEY_F5;
  if (name == "F6")
    return ui::VKEY_F6;
  if (name == "F7")
    return ui::VKEY_F7;
  if (name == "F8")
    return ui::VKEY_F8;
  if (name == "F9")
    return ui::VKEY_F9;
  if (name == "F10")
    return ui::VKEY_F10;
  if (name == "F11")
    return ui::VKEY_F11;
  if (name == "F12")
    return ui::VKEY_F12;
  if (name == "Space" || name == " ")
    return ui::VKEY_SPACE;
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
  if (name == "Delete")
    return ui::VKEY_DELETE;
  if (name == "ArrowLeft")
    return ui::VKEY_LEFT;
  if (name == "ArrowRight")
    return ui::VKEY_RIGHT;
  if (name == "ArrowUp")
    return ui::VKEY_UP;
  if (name == "ArrowDown")
    return ui::VKEY_DOWN;
  if (name == "PageUp")
    return ui::VKEY_PRIOR;
  if (name == "PageDown")
    return ui::VKEY_NEXT;
  return ui::VKEY_UNKNOWN;
}

base::DictValue DispatchMacKey(NSWindow* native,
                               const base::DictValue& args,
                               bool via_app) {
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
  // The converter applies Shift only to its first output. For Shift alone
  // AppKit delivers that same character in both strings of the key event.
  if (flags == NSEventModifierFlagShift)
    character = plain;
  // A physical backward Delete produces DEL. Forward Delete has its own
  // function character and key code.
  if (key == ui::VKEY_BACK)
    plain = character = NSDeleteCharacter;
  const bool arrow = key >= ui::VKEY_LEFT && key <= ui::VKEY_DOWN;
  if (arrow)
    flags |= NSEventModifierFlagNumericPad;
  // Real function keys carry this flag. Without it Chromium drops their Shift.
  if (plain >= NSUpArrowFunctionKey && plain <= NSModeSwitchFunctionKey)
    flags |= NSEventModifierFlagFunction;
  const bool headless_edit =
      (arrow || key == ui::VKEY_BACK || key == ui::VKEY_DELETE) &&
      base::CommandLine::ForCurrentProcess()->HasSwitch("headless");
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
      if (via_app && type == NSEventTypeKeyDown && headless_edit &&
          native.firstResponder == native.contentView) {
        // Headless windows have no system key window for AppKit to route
        // editing keys to. Give Views its normal keyDown: after the overlay.
        // Web contents still need NSApp's performKeyEquivalent: path.
        if (!HandleOverlayEvent(event))
          [native.firstResponder keyDown:event];
      } else if (via_app && type == NSEventTypeKeyDown) {
        [NSApp sendEvent:event];
      } else {
        // AppKit drops key-up when there is no system key window, and
        // standalone dialogs receive direct window key events.
        [native sendEvent:event];
      }
    }
  }
  return Success();
}

base::DictValue DispatchMacClick(NSWindow* native,
                                 gfx::Point point,
                                 const base::DictValue& args,
                                 bool check_overlay) {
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
  NSView* content = native.contentView;
  NSPoint local = NSMakePoint(
      point.x(),
      content.isFlipped ? point.y() : NSHeight(content.bounds) - point.y());
  NSPoint location = [content convertPoint:local toView:nil];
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
        if (check_overlay && HandleOverlayEvent(event))
          break;
        hit = [content hitTest:[content.superview convertPoint:location
                                                      fromView:nil]];
        if (!hit)
          return Error("not_visible", "No view at target center");
        if (right) {
          [hit rightMouseDown:event];
        } else {
          // Direct mouseDown: bypasses NSWindow's first-responder transfer.
          if (hit.acceptsFirstResponder && native.firstResponder != hit)
            [native makeFirstResponder:hit];
          [hit mouseDown:event];
        }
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

}  // namespace

base::DictValue SendKeyNative(gfx::NativeWindow native,
                              const base::DictValue& args) {
  return DispatchMacKey(native.GetNativeNSWindow(), args, false);
}

base::DictValue SendKey(BrowserWindowInterface* window,
                        const base::DictValue& args) {
  return DispatchMacKey(
      window->GetWindow()->GetNativeWindow().GetNativeNSWindow(), args, true);
}

base::DictValue SendTextNative(gfx::NativeWindow native_win,
                               views::WebView* web,
                               std::string_view text) {
  if (text.empty()) {
    return Success();
  }
  NSWindow* native = native_win.GetNativeNSWindow();
  NSResponder* responder = native.firstResponder;
  if (web && web->web_contents() &&
      web->web_contents()->GetRenderWidgetHostView()) {
    responder = web->web_contents()
                    ->GetRenderWidgetHostView()
                    ->GetNativeView()
                    .GetNativeNSView();
  }
  if (![responder conformsToProtocol:@protocol(NSTextInputClient)]) {
    return Error("not_visible", "No focused text input");
  }
  [(id<NSTextInputClient>)responder insertText:base::SysUTF8ToNSString(text)
                              replacementRange:NSMakeRange(NSNotFound, 0)];
  return Success();
}

base::DictValue SendText(BrowserWindowInterface* window,
                         std::string_view text) {
  if (text.empty()) {
    return Success();
  }
  views::WebView* web = nullptr;
  if (auto* view = BrowserView::GetBrowserViewForBrowser(window)) {
    auto* focused = view->GetFocusManager()->GetFocusedView();
    auto* sidebar =
        static_cast<views::WebView*>(view->GetViewByID(kSidebarViewId));
    auto* page = view->GetActiveContentsWebView();
    auto* ctrl = site_control::SiteControlController::From(window);
    auto* site = ctrl ? ctrl->overlay() : nullptr;
    auto* panels = GetPanels(window);
    auto* overlay = panels ? panels->overlay() : nullptr;
    web = (overlay && overlay->Contains(focused))  ? overlay
          : (site && site->Contains(focused))      ? site
          : (sidebar && sidebar->Contains(focused)) ? sidebar
          : (page && page->Contains(focused))       ? page
                                                    : nullptr;
  }
  return SendTextNative(window->GetWindow()->GetNativeWindow(), web, text);
}

base::DictValue SendClickNative(gfx::NativeWindow native,
                                gfx::Point point,
                                const base::DictValue& args) {
  return DispatchMacClick(native.GetNativeNSWindow(), point, args, false);
}

base::DictValue SendClick(BrowserWindowInterface* window,
                          gfx::Point point,
                          const base::DictValue& args) {
  return DispatchMacClick(
      window->GetWindow()->GetNativeWindow().GetNativeNSWindow(), point, args,
      true);
}

base::DictValue SendDrag(BrowserWindowInterface* window,
                         gfx::Point from,
                         gfx::Point to,
                         int steps,
                         bool cancel) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* widget = view ? view->GetWidget() : nullptr;
  if (!widget || widget->IsClosed())
    return Error("no_such_window", "Window closed");
  widget->LayoutRootViewIfNecessary();
  NSWindow* native = widget->GetNativeWindow().GetNativeNSWindow();
  NSView* content = native.contentView;
  auto to_window = [&](gfx::Point p) {
    NSPoint local = NSMakePoint(
        p.x(), content.isFlipped ? p.y() : NSHeight(content.bounds) - p.y());
    return [content convertPoint:local toView:nil];
  };
  const NSPoint start_loc = to_window(from);
  NSEvent* down =
      [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                         location:start_loc
                    modifierFlags:0
                        timestamp:NSProcessInfo.processInfo.systemUptime
                     windowNumber:native.windowNumber
                          context:nil
                      eventNumber:0
                       clickCount:1
                         pressure:1];
  NSView* hit = [content hitTest:[content.superview convertPoint:start_loc
                                                        fromView:nil]];
  if (!hit)
    return Error("not_visible", "No view at drag start");
  if (hit.acceptsFirstResponder && native.firstResponder != hit)
    [native makeFirstResponder:hit];
  base::WeakPtr<BrowserWindowInterface> weak = window->GetWeakPtr();
  [hit mouseDown:down];
  if (!weak || widget->IsClosed())
    return Error("not_visible", "Window closed during drag");
  const auto to_screen =
      widget->GetClientAreaBoundsInScreen().OffsetFromOrigin();
  for (int i = 1; i <= steps; ++i) {
    const double t = static_cast<double>(i) / steps;
    const gfx::Point cur(base::ClampRound(from.x() + (to.x() - from.x()) * t),
                         base::ClampRound(from.y() + (to.y() - from.y()) * t));
    // Synthetic events never set NSEvent.pressedMouseButtons. Widget
    // therefore has no capture and treats a drag as an ordinary hover. Send
    // the move to the same RootView that handled the native press.
    if (hit == content) {
      ui::MouseEvent move(ui::EventType::kMouseDragged, gfx::PointF(cur),
                          gfx::PointF(cur), base::TimeTicks::Now(),
                          ui::EF_LEFT_MOUSE_BUTTON, 0);
      widget->GetRootView()->OnMouseDragged(move);
    } else if (auto* sidebar = VisibleSidebar(view);
               sidebar && sidebar->web_contents() &&
               sidebar->GetBoundsInScreen().Contains(from + to_screen)) {
      // Blink also reads the physical button mask for native moves. Preserve
      // the button held between mouseDown: and mouseUp: in the sidebar.
      const auto screen = cur + to_screen;
      const auto local =
          screen - sidebar->GetBoundsInScreen().OffsetFromOrigin();
      sidebar->web_contents()
          ->GetPrimaryMainFrame()
          ->GetRenderWidgetHost()
          ->ForwardMouseEvent(blink::WebMouseEvent(
              blink::WebInputEvent::Type::kMouseMove, gfx::PointF(local),
              gfx::PointF(screen), blink::WebMouseEvent::Button::kLeft, 0,
              blink::WebInputEvent::kLeftButtonDown, base::TimeTicks::Now()));
    } else {
      [hit mouseDragged:[NSEvent mouseEventWithType:NSEventTypeLeftMouseDragged
                                           location:to_window(cur)
                                      modifierFlags:0
                                          timestamp:NSProcessInfo.processInfo
                                                        .systemUptime
                                       windowNumber:native.windowNumber
                                            context:nil
                                        eventNumber:0
                                         clickCount:1
                                           pressure:1]];
    }
    if (!weak || widget->IsClosed())
      return Error("not_visible", "Window closed during drag");
  }
  const auto drag_state = GetSplitPaneDragState(view);
  if (cancel) {
    base::DictValue esc;
    esc.Set("chord", "Escape");
    DispatchMacKey(native, esc, true);
    if (!weak || widget->IsClosed())
      return Error("not_visible", "Window closed during drag");
  }
  NSEvent* up =
      [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp
                         location:to_window(to)
                    modifierFlags:0
                        timestamp:NSProcessInfo.processInfo.systemUptime
                     windowNumber:native.windowNumber
                          context:nil
                      eventNumber:0
                       clickCount:1
                         pressure:0];
  [hit mouseUp:up];
  return Success(base::Value(
      base::DictValue()
          .Set("lifted", drag_state.active)
          .Set("dragged", drag_state.dragged_tab)
          .Set("target", drag_state.target_tab)
          .Set("picture_width", drag_state.picture_width)
          .Set("picture_height", drag_state.picture_height)));
}

base::DictValue MacDialogGeometry(views::Widget* widget) {
  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  const auto bounds = widget->GetWindowBoundsInScreen();
  return base::DictValue()
      .Set("number", static_cast<int>(window.windowNumber))
      .Set("x", bounds.x())
      .Set("y", bounds.y())
      .Set("titlebar_height", DialogTitlebarHeight(widget))
      .Set("buttons", WindowButtonFrames(widget))
      .Set("titled", (window.styleMask & NSWindowStyleMaskTitled) != 0)
      .Set("full_size",
           (window.styleMask & NSWindowStyleMaskFullSizeContentView) != 0)
      .Set("transparent", static_cast<bool>(window.titlebarAppearsTransparent))
      .Set("shadow", static_cast<bool>(window.hasShadow))
      .Set("key", static_cast<bool>(window.isKeyWindow))
      .Set("on_space", static_cast<bool>(window.isOnActiveSpace))
      .Set("opacity", window.alphaValue);
}

void ClickMacCloseButton(views::Widget* widget) {
  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  [[window standardWindowButton:NSWindowCloseButton] performClick:nil];
}

base::DictValue MacScreenGeometry(BrowserView* view) {
  NSWindow* window = view->GetNativeWindow().GetNativeNSWindow();
  NSScreen* screen = window.screen;
  auto* host = views::NativeWidgetMacNSWindowHost::GetFromNativeWindow(
      view->GetNativeWindow());
  auto* bridge = host ? host->GetInProcessNSWindowBridge() : nullptr;
  return base::DictValue()
      .Set("transitioning", bridge && bridge->in_fullscreen_transition())
      .Set("window_top", NSMaxY(screen.frame) - NSMaxY(window.frame))
      .Set("safe_top", screen.safeAreaInsets.top)
      .Set("screen_height", NSHeight(screen.frame))
      .Set("reveal_inset", FullscreenTopInset(view))
      .Set("titlebar_offset", view->browser_widget()->GetFrameView()
                                  ->GetBrowserLayoutParams().open_titlebar_offset)
      .Set("native_fullscreen",
           (window.styleMask & NSWindowStyleMaskFullScreen) != 0);
}

base::DictValue SetMacMenubarProgress(BrowserWindowInterface* window,
                                      int percent) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  if (!view || !view->GetIsNormalType() || !view->IsFullscreen() ||
      !UsesSidebarLayout(view) || percent < 0 || percent > 100)
    return Error("invalid_args", "Expected browser fullscreen and 0..100");
  // The Mac frame factory uses BrowserFrameViewMac for normal windows.
  auto* frame = static_cast<BrowserFrameViewMac*>(
      view->browser_widget()->GetFrameView());
  frame->SetMenubarProgressForTesting(percent / 100.0);
  return Success();
}

base::DictValue DragMacCaption(BrowserWindowInterface* window,
                               const base::DictValue& args) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* widget = view ? view->GetWidget() : nullptr;
  if (!widget || widget->IsClosed())
    return Error("no_such_window", "Window closed");
  widget->LayoutRootViewIfNecessary();
  NSWindow* native = widget->GetNativeWindow().GetNativeNSWindow();
  NSView* content = native.contentView;
  const gfx::Point start(*args.FindInt("x"), *args.FindInt("y"));
  const NSPoint local = NSMakePoint(
      start.x(),
      content.isFlipped ? start.y() : NSHeight(content.bounds) - start.y());
  if (!native.movable || widget->GetNonClientComponent(start) != HTCAPTION ||
      [content hitTest:[content convertPoint:local toView:content.superview]])
    return Error("not_visible", "Window did not yield this point to AppKit");

  // Stop at performWindowDragWithEvent: which tracks the system pointer.
  // Apply the synthetic drag delta only after both real hit tests pass.
  auto bounds = widget->GetWindowBoundsInScreen();
  const auto origin = bounds.origin();
  bounds.Offset(*args.FindInt("dx"), *args.FindInt("dy"));
  widget->SetBounds(bounds);
  const auto moved = widget->GetWindowBoundsInScreen().origin() - origin;
  return Success(base::Value(
      base::DictValue().Set("dx", moved.x()).Set("dy", moved.y())));
}

base::DictValue MoveInWindow(BrowserWindowInterface* window, gfx::Point point) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  auto* widget = view ? view->browser_widget() : nullptr;
  if (!widget || widget->IsClosed())
    return Error("no_such_window", "Window closed");
  NSWindow* native = widget->GetNativeWindow().GetNativeNSWindow();
  NSView* content = native.contentView;
  const NSPoint local = NSMakePoint(
      point.x(),
      content.isFlipped ? point.y() : NSHeight(content.bounds) - point.y());
  HandleOverlayEvent([NSEvent
      mouseEventWithType:NSEventTypeMouseMoved
                location:[content convertPoint:local toView:nil]
           modifierFlags:0
               timestamp:NSProcessInfo.processInfo.systemUptime
            windowNumber:native.windowNumber
                 context:nil
             eventNumber:0
              clickCount:0
                pressure:0]);
  return Success();
}

base::DictValue ChooseMenuBarItem(std::string_view item) {
  // Limit the socket to known commands. Window and history menus can also
  // contain titles of open or recently visited pages.
  struct Command {
    std::string_view name;
    int tag;
  };
  static constexpr auto commands = std::to_array<Command>({
      {"new-tab", IDC_NEW_TAB},
      {"settings", IDC_OPTIONS},
      {"basics", IDC_CHROME_TIPS},
      {"news", IDC_CHROME_WHATS_NEW},
      {"copy-link", IDC_COPY_URL},
      {"send-tab", IDC_SEND_TAB_TO_SELF},
      {"qr-code", IDC_QRCODE_GENERATOR},
      {"create-shortcut", IDC_CREATE_SHORTCUT},
      {"translate", IDC_SHOW_TRANSLATE},
      {"reading-mode", IDC_SHOW_READING_MODE},
      {"search-tabs", IDC_TAB_SEARCH},
      {"new-tab-to-right", IDC_NEW_TAB_TO_RIGHT},
      {"pin-tab", IDC_WINDOW_PIN_TAB},
      {"duplicate-tab", IDC_DUPLICATE_TAB},
      {"bookmark", IDC_BOOKMARK_THIS_TAB},
      {"bookmark-all", IDC_BOOKMARK_ALL_TABS},
      {"print", IDC_PRINT},
      {"reload", IDC_RELOAD},
      {"reload-skip-cache", IDC_RELOAD_BYPASSING_CACHE},
      {"stop", IDC_STOP},
      {"zoom-in", IDC_ZOOM_PLUS},
      {"move-tab-to-window", IDC_MOVE_TAB_TO_NEW_WINDOW},
      {"web-store", IDC_EXTENSIONS_SUBMENU_VISIT_CHROME_WEB_STORE},
      {"extensions", IDC_MANAGE_EXTENSIONS},
      {"passwords", IDC_SHOW_PASSWORD_MANAGER},
      {"payments", IDC_SHOW_PAYMENT_METHODS},
      {"contact-info", IDC_SHOW_CONTACT_INFO},
      {"performance", IDC_PERFORMANCE},
      {"find", IDC_FIND},
      {"find-next", IDC_FIND_NEXT},
      {"find-previous", IDC_FIND_PREVIOUS},
      {"save-page", IDC_SAVE_PAGE},
      {"reopen-closed", IDC_RESTORE_TAB},
      {"open-location", IDC_FOCUS_LOCATION},
      {"open-file", IDC_OPEN_FILE},
      {"toggle-sidebar", IDC_TOGGLE_VERTICAL_TABS_COLLAPSE},
      {"back", IDC_BACK},
      {"forward", IDC_FORWARD},
      {"next-tab", IDC_CYCLE_TO_NEXT_TAB},
      {"previous-tab", IDC_CYCLE_TO_PREV_TAB},
  });
  const bool settings = item == "settings";
  const bool list = item == "list";
  int tag = 0;
  for (const auto& command : commands) {
    if (command.name == item)
      tag = command.tag;
  }
  if (!list && !settings && !tag)
    return Error("invalid_args", "Unknown menu bar item");
  auto modifiers_list = [](NSMenuItem* entry) {
    base::ListValue mods;
    const NSEventModifierFlags mask = entry.keyEquivalentModifierMask;
    const std::string key = base::SysNSStringToUTF8(entry.keyEquivalent);
    if (mask & NSEventModifierFlagCommand)
      mods.Append("Cmd");
    if (mask & NSEventModifierFlagControl)
      mods.Append("Ctrl");
    if (mask & NSEventModifierFlagOption)
      mods.Append("Alt");
    if ((mask & NSEventModifierFlagShift) ||
        (key.size() == 1 && key[0] >= 'A' && key[0] <= 'Z')) {
      mods.Append("Shift");
    }
    return mods;
  };
  base::ListValue entries;
  auto scan = [&](auto&& self, NSMenu* menu, NSString* top_title)
      -> std::optional<base::DictValue> {
    if (!menu)
      return std::nullopt;
    if (list)
      [menu update];
    for (NSMenuItem* entry in menu.itemArray) {
      if (entry.submenu) {
        if (auto found = self(self, entry.submenu, top_title))
          return found;
      }
      if (list) {
        for (const auto& command : commands) {
          if (entry.tag == command.tag) {
            entries.Append(
                base::DictValue()
                    .Set("item", std::string(command.name))
                    .Set("menu", base::SysNSStringToUTF8(top_title))
                    .Set("title", base::SysNSStringToUTF8(entry.title))
                    .Set("enabled", !!entry.enabled)
                    .Set("hidden", !!entry.hidden)
                    .Set("key_equivalent",
                         base::SysNSStringToUTF8(entry.keyEquivalent))
                    .Set("modifiers", modifiers_list(entry)));
          }
        }
        continue;
      }
      if (settings ? entry.action == @selector(showPreferences:)
                   : entry.tag == tag) {
        // Validates the item, then uses its real target and action.
        [menu update];
        // New Tab to the Right and New Tab Below share their command ID.
        // Dispatch only the variant that the menu actually presents.
        if (entry.hidden)
          continue;
        if (!entry.enabled)
          return Error("not_visible", "The menu bar item is disabled");
        [menu performActionForItemAtIndex:[menu indexOfItem:entry]];
        return Success();
      }
    }
    return std::nullopt;
  };
  for (NSMenuItem* top in NSApp.mainMenu.itemArray) {
    if (auto done = scan(scan, top.submenu, top.title))
      return std::move(*done);
  }
  if (list)
    return Success(base::Value(std::move(entries)));
  return Error("not_visible", "No such menu bar item");
}

}  // namespace open_desktop::automation
