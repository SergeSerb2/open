#include "open/automation/commands.h"

#include "base/numerics/safe_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "open/chrome_views.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/base_window.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/events/keycodes/keyboard_code_conversion.h"

namespace open_desktop::automation {
namespace {

bool AddModifier(std::string_view name, int& flags) {
  if (name == "Accel" || name == "Ctrl") {
    flags |= ui::EF_CONTROL_DOWN;
  } else if (name == "Meta") {
    flags |= ui::EF_COMMAND_DOWN;
  } else if (name == "Alt") {
    flags |= ui::EF_ALT_DOWN;
  } else if (name == "Shift") {
    flags |= ui::EF_SHIFT_DOWN;
  } else {
    return false;
  }
  return true;
}

}  // namespace

base::DictValue SendKeyNative(gfx::NativeWindow native,
                              const base::DictValue& args) {
  auto chord =
      base::SplitStringPiece(*args.FindString("chord"), "+",
                             base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  const int repeat = args.FindInt("repeat").value_or(1);
  if (chord.empty() || repeat < 1)
    return Error("invalid_args", "Expected chord and positive repeat");

  const auto key = ui::KeycodeConverter::KeyStringToDomKey(chord.back());
  const auto code = ui::UsLayoutDomKeyToDomCode(key);
  if (code == ui::DomCode::NONE)
    return Error("invalid_args", "Unknown key");
  chord.pop_back();
  int flags = 0;
  for (auto modifier : chord) {
    if (!AddModifier(modifier, flags))
      return Error("invalid_args", "Unknown modifier");
  }

  auto* host = native->GetHost();
  for (int i = 0; i < repeat; ++i) {
    for (auto type : {ui::EventType::kKeyPressed, ui::EventType::kKeyReleased}) {
      ui::KeyEvent event(type, ui::DomCodeToUsLayoutKeyboardCode(code), code,
                         flags, ui::EventTimeForNow());
      if (host->SendEventToSink(&event).dispatcher_destroyed)
        return Success();
    }
  }
  return Success();
}

base::DictValue SendKey(BrowserWindowInterface* window,
                        const base::DictValue& args) {
  return SendKeyNative(window->GetWindow()->GetNativeWindow(), args);
}

base::DictValue SendTextNative(gfx::NativeWindow native,
                               views::WebView* /*web*/,
                               std::string_view text) {
  auto* host = native->GetHost();
  auto* client = host->GetInputMethod()->GetTextInputClient();
  if (!client)
    return Error("not_visible", "No focused text input");
  client->InsertText(
      base::UTF8ToUTF16(text),
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  return Success();
}

base::DictValue SendText(BrowserWindowInterface* window, std::string_view text) {
  return SendTextNative(window->GetWindow()->GetNativeWindow(), nullptr, text);
}

base::DictValue SendClickNative(gfx::NativeWindow native,
                                gfx::Point point,
                                const base::DictValue& args) {
  int flags = 0;
  if (auto* modifiers = args.FindList("modifiers")) {
    for (const auto& modifier : *modifiers) {
      if (!modifier.is_string() || !AddModifier(modifier.GetString(), flags))
        return Error("invalid_args", "Unknown modifier");
    }
  }
  const auto* button = args.FindString("button");
  const int count = args.FindInt("count").value_or(1);
  if (count < 1 || count > 3)
    return Error("invalid_args", "Expected one to three clicks");
  if (button && *button != "left" && *button != "right")
    return Error("not_implemented", "Mouse button",
                 base::DictValue().Set("arg", "button").Set("value", *button));
  const int changed = button && *button == "right" ? ui::EF_RIGHT_MOUSE_BUTTON
                                                   : ui::EF_LEFT_MOUSE_BUTTON;

  // Aura hit-tests host pixels. The socket addresses the client in DIPs.
  auto* host = native->GetHost();
  gfx::PointF location(point);
  aura::Window::ConvertPointToTarget(native, host->window(), &location);
  host->ConvertDIPToPixels(&location);
  for (int i = 1; i <= count; ++i) {
    for (auto type :
         {ui::EventType::kMousePressed, ui::EventType::kMouseReleased}) {
      ui::MouseEvent event(type, location, location, ui::EventTimeForNow(),
                           flags | changed, changed);
      event.SetClickCount(i);
      if (host->SendEventToSink(&event).dispatcher_destroyed)
        return Error("not_visible", "Window closed during click");
    }
  }
  // Headless Aura can retain the Views press capture after a toolbar
  // button opens a WebView. End the synthetic sequence on release.
  if (native->HasCapture())
    native->ReleaseCapture();
  return Success(
      base::Value(base::DictValue().Set("x", point.x()).Set("y", point.y())));
}

base::DictValue SendClick(BrowserWindowInterface* window,
                          gfx::Point point,
                          const base::DictValue& args) {
  return SendClickNative(window->GetWindow()->GetNativeWindow(), point, args);
}

base::DictValue SendDrag(BrowserWindowInterface* window,
                         gfx::Point from,
                         gfx::Point to,
                         int steps,
                         bool cancel) {
  auto* view = BrowserView::GetBrowserViewForBrowser(window);
  if (!view || !view->GetWidget() || view->GetWidget()->IsClosed())
    return Error("no_such_window", "Window closed");
  view->GetWidget()->LayoutRootViewIfNecessary();
  gfx::NativeWindow native = window->GetWindow()->GetNativeWindow();
  auto* host = native->GetHost();
  auto to_pixels = [&](gfx::Point p) {
    gfx::PointF loc(p);
    aura::Window::ConvertPointToTarget(native, host->window(), &loc);
    host->ConvertDIPToPixels(&loc);
    return loc;
  };
  const gfx::PointF start_px = to_pixels(from);
  ui::MouseEvent down(ui::EventType::kMousePressed, start_px, start_px,
                      ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                      ui::EF_LEFT_MOUSE_BUTTON);
  down.SetClickCount(1);
  if (host->SendEventToSink(&down).dispatcher_destroyed)
    return Error("not_visible", "Window closed during drag");
  for (int i = 1; i <= steps; ++i) {
    const double t = static_cast<double>(i) / steps;
    const gfx::PointF cur_px = to_pixels(
        gfx::Point(base::ClampRound(from.x() + (to.x() - from.x()) * t),
                   base::ClampRound(from.y() + (to.y() - from.y()) * t)));
    ui::MouseEvent move(ui::EventType::kMouseDragged, cur_px, cur_px,
                        ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0);
    if (host->SendEventToSink(&move).dispatcher_destroyed)
      return Error("not_visible", "Window closed during drag");
  }
  const auto drag_state = GetSplitPaneDragState(view);
  if (cancel) {
    base::DictValue esc;
    esc.Set("chord", "Escape");
    SendKey(window, esc);
  }
  const gfx::PointF end_px = to_pixels(to);
  ui::MouseEvent up(ui::EventType::kMouseReleased, end_px, end_px,
                    ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                    ui::EF_LEFT_MOUSE_BUTTON);
  up.SetClickCount(1);
  if (host->SendEventToSink(&up).dispatcher_destroyed)
    return Error("not_visible", "Window closed during drag");
  if (native->HasCapture())
    native->ReleaseCapture();
  return Success(base::Value(
      base::DictValue()
          .Set("lifted", drag_state.active)
          .Set("dragged", drag_state.dragged_tab)
          .Set("target", drag_state.target_tab)
          .Set("picture_width", drag_state.picture_width)
          .Set("picture_height", drag_state.picture_height)));
}

}  // namespace open_desktop::automation
