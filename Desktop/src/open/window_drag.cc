// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Adapted from Zen src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs
// and ZenWindowDragParent.sys.mjs, a9b6d24f.
#include "open/window_drag.h"
#include "base/command_line.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/views/widget/widget.h"

namespace open_desktop {
namespace {
using Input = blink::WebInputEvent;
using Mouse = blink::WebMouseEvent;
void Send(content::RenderWidgetHost* host,
          Input::Type type,
          gfx::PointF point) {
  host->ForwardMouseEvent(
      Mouse(type, point, point, Mouse::Button::kLeft, 1,
            type == Input::Type::kMouseUp ? 0 : Input::kLeftButtonDown,
            base::TimeTicks::Now()));
}
}  // namespace

WindowDrag::WindowDrag(BrowserView* owner) : owner_(owner) {}
WindowDrag::~WindowDrag() {
  Attach(nullptr);
}
void WindowDrag::Attach(content::WebContents* web) {
  Reset();
  if (host_.IsObserving())
    host_.GetSource()->RemoveInputEventObserver(this);
  host_.Reset();
  if (web) {
    auto* host = web->GetPrimaryMainFrame()->GetRenderWidgetHost();
    host_.Observe(host);
    host->AddInputEventObserver(this);
  }
}
void WindowDrag::RenderWidgetHostDestroyed(content::RenderWidgetHost*) {
  Attach(nullptr);
}
void WindowDrag::Reset() {
  weak_.InvalidateWeakPtrs();
  tracking_ = false;
  moved_ = false;
  eligible_.reset();
  if (simulation_)
    std::move(simulation_).Run(false);
}
void WindowDrag::OnInputEvent(const content::RenderWidgetHost& host,
                              const Input& event,
                              InputEventSource) {
  if (event.GetType() == Input::Type::kMouseUp) {
    Reset();
    return;
  }
  if (event.GetType() == Input::Type::kMouseMove && tracking_) {
    if (!(event.GetModifiers() & Input::kLeftButtonDown)) {
      Reset();
      return;
    }
    auto delta = static_cast<const Mouse&>(event).PositionInScreen() - origin_;
    if (delta.Length() >= (owner_->GetWidget()->IsMaximized() ? 50 : 4)) {
      moved_ = true;
      TryMove();
    }
    return;
  }
  if (event.GetType() != Input::Type::kMouseDown)
    return;
  Reset();
  const auto& mouse = static_cast<const Mouse&>(event);
  auto* web = owner_->GetActiveWebContents();
  if (!web ||
      !owner_->browser()->GetProfile()->GetPrefs()->GetBoolean(
          "open.window_drag.enabled") ||
      owner_->IsFullscreen() || mouse.button != Mouse::Button::kLeft ||
      mouse.ClickCount() != 1 ||
      (mouse.GetModifiers() &
       (Input::kAltKey | Input::kControlKey | Input::kMetaKey |
        Input::kShiftKey | Input::kRightButtonDown | Input::kMiddleButtonDown)))
    return;
  const auto& url = web->GetLastCommittedURL();
  if (!url.SchemeIsHTTPOrHTTPS() && !url.SchemeIsFile())
    return;
  origin_ = mouse.PositionInScreen();
  auto point = mouse.PositionInWidget();
  if (point.y() > web->GetContainerBounds().height() * 0.05f)
    return;
  tracking_ = true;
  // Isolated world, top-level frame only. A page cannot trigger the browser's
  // move loop by dispatching a synthetic DOM event.
  std::string script = base::StringPrintf(R"JS((() => {
    const x=%f, y=%f;
    if (document.pointerLockElement || document.fullscreenElement ||
        y>innerHeight*0.05 || x>=document.documentElement.clientWidth) return false;
    let e=document.elementFromPoint(x,y);
    if (!e) return false;
    while (e.shadowRoot?.elementFromPoint(x,y) && e.shadowRoot.elementFromPoint(x,y)!==e)
      e=e.shadowRoot.elementFromPoint(x,y);
    const style=getComputedStyle(e);
    if (style.userSelect!=='none' ||
        /pointer|cell|crosshair|text|move|grab|resize|all-scroll/.test(style.cursor)) return false;
    for (;e;e=e.assignedSlot||e.parentElement||e.getRootNode().host) {
      if (e.isContentEditable || e.draggable ||
          e.matches('iframe,frame,embed,object,a[href],area[href],button,input,label,select,textarea,summary,audio,video,canvas') ||
          (e.tabIndex>=0 && !e.matches('html,body')) ||
          /^(button|checkbox|combobox|grid|link|listbox|menu|menubar|menuitem|option|radio|scrollbar|searchbox|slider|spinbutton|switch|tab|textbox|toolbar|tree|treegrid)$/.test(e.role))
          return false;
    }
    return true;
  })())JS",
                                          point.x(), point.y());
  web->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      base::UTF8ToUTF16(script),
      base::BindOnce(&WindowDrag::HitTested, weak_.GetWeakPtr()),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}
void WindowDrag::HitTested(base::Value result) {
  eligible_ = result.is_bool() && result.GetBool();
  if (simulation_) {
    if (!*eligible_) {
      Finish(false);
      return;
    }
    Send(host_.GetSource(), Input::Type::kMouseMove, end_);
    if (simulation_)
      Finish(false);
  } else
    TryMove();
}
void WindowDrag::TryMove() {
  if (!moved_ || !eligible_.has_value())
    return;
  Finish(*eligible_ && !owner_->IsFullscreen());
}
void WindowDrag::Finish(bool started) {
  auto done = std::move(simulation_);
  Reset();
  if (done) {
    Send(host_.GetSource(), Input::Type::kMouseUp, end_);
    std::move(done).Run(started);
  } else if (started && !base::CommandLine::ForCurrentProcess()->HasSwitch(
                            "automation-socket")) {
    auto* widget = owner_->GetWidget();
    auto offset = gfx::ToRoundedPoint(origin_) -
                  widget->GetWindowBoundsInScreen().origin();
    widget->RunMoveLoop(offset, views::Widget::MoveLoopSource::kMouse,
                        views::Widget::MoveLoopEscapeBehavior::kDontHide);
  }
}
void WindowDrag::Simulate(gfx::PointF start,
                          gfx::PointF end,
                          base::OnceCallback<void(bool)> reply) {
  if (!host_.IsObserving() || simulation_)
    return std::move(reply).Run(false);
  Send(host_.GetSource(), Input::Type::kMouseDown, start);
  simulation_ = std::move(reply);
  end_ = end;
  if (!tracking_)
    Finish(false);
}
}  // namespace open_desktop
