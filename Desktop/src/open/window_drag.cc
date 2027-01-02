// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Adapted from Zen src/zen/window-drag/actors/ZenWindowDragChild.sys.mjs
// and ZenWindowDragParent.sys.mjs, a9b6d24f.
#include "open/window_drag.h"
#include <algorithm>
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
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

WindowDrag::WindowDrag(BrowserView* owner) : owner_(owner) {
  if (auto* prefs = owner_->browser()->GetProfile()->GetPrefs()) {
    pref_registrar_.Init(prefs);
    pref_registrar_.Add("open.window_drag.enabled",
                        base::BindRepeating(&WindowDrag::OnEnabledChanged,
                                            base::Unretained(this)));
  }
}
WindowDrag::~WindowDrag() {
  Attach(nullptr);
}
void WindowDrag::OnEnabledChanged() {
  if (owner_->browser()->GetProfile()->GetPrefs()->GetBoolean(
          "open.window_drag.enabled")) {
    Attach(owner_->GetActiveWebContents());
  } else {
    Reset();
  }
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
    const auto& url = web->GetLastCommittedURL();
    if (owner_->browser()->GetProfile()->GetPrefs()->GetBoolean(
            "open.window_drag.enabled") &&
        web->GetPrimaryMainFrame()->IsRenderFrameLive() &&
        (url.SchemeIsHTTPOrHTTPS() || url.SchemeIsFile())) {
      web->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
          uR"JS((() => {
            if (window.openWindowPress) return;
            const state = window.openWindowPress = {};
            addEventListener('mousedown', e => {
              if (!e.isTrusted) return;
              state.down = e;
              state.drag = false;
            }, true);
            addEventListener('dragstart', e => {
              if (e.isTrusted) state.down = null;
            }, true);
            addEventListener('mousemove', e => {
              if (e.isTrusted && state.drag && e.buttons & 1) e.preventDefault();
            }, true);
            addEventListener('mouseup', e => {
              if (!e.isTrusted) return;
              state.down = null;
              if (state.drag) e.preventDefault();
            }, true);
            addEventListener('click', e => {
              if (e.isTrusted && state.drag && e.detail) {
                state.drag = false;
                e.preventDefault();
                e.stopImmediatePropagation();
              }
            }, true);
          })())JS",
          base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
    }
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
void WindowDrag::OnInputEvent(const content::RenderWidgetHost&,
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
    bool snapped = owner_->GetWidget()->IsMaximized();
#if BUILDFLAG(IS_LINUX)
    snapped |= owner_->browser_widget()->tiled();
#endif
    if (delta.Length() >= (snapped ? 50 : 4)) {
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
  auto* prefs = owner_->browser()->GetProfile()->GetPrefs();
  if (!web || !prefs->GetBoolean("open.window_drag.enabled") ||
      owner_->IsFullscreen() || mouse.button != Mouse::Button::kLeft ||
      mouse.ClickCount() != 1 ||
      (mouse.GetModifiers() &
       (Input::kAltKey | Input::kControlKey | Input::kMetaKey |
        Input::kShiftKey | Input::kRightButtonDown | Input::kMiddleButtonDown)))
    return;
  const auto& url = web->GetLastCommittedURL();
  if (!url.SchemeIsHTTPOrHTTPS() && !url.SchemeIsFile())
    return;
  const int percent = std::clamp(
      prefs->GetInteger("open.window_drag.height_percentage"), 0, 100);
  if (percent <= 0)
    return;
  const gfx::PointF press_point = mouse.PositionInWidget();
  // Pre-filter clicks outside the top drag band in C++ before sending a
  // hit-test IPC to the renderer. Both PositionInWidget and
  // GetVisibleViewportSize are in DIPs, so page zoom cancels in the ratio;
  // leave a 2 DIP margin for rounding and let JS do the exact boundary check.
  if (auto* view =
          host_.IsObserving() ? host_.GetSource()->GetView() : nullptr) {
    const int height = view->GetVisibleViewportSize().height();
    if (height > 0 &&
        press_point.y() > static_cast<float>(height * percent) / 100.f + 2.f)
      return;
  }
  origin_ = mouse.PositionInScreen();
  press_point_ = press_point;
  press_ = event.TimeStamp();
  tracking_ = true;
}

void WindowDrag::OnInputEventAck(const content::RenderWidgetHost&,
                                 blink::mojom::InputEventResultSource,
                                 blink::mojom::InputEventResultState,
                                 const Input& event) {
  if (!tracking_ || event.GetType() != Input::Type::kMouseDown ||
      press_ != event.TimeStamp())
    return;
  auto* web = owner_->GetActiveWebContents();
  int percent =
      std::clamp(owner_->browser()->GetProfile()->GetPrefs()->GetInteger(
                     "open.window_drag.height_percentage"),
                 0, 100);
  // Read the trusted event after dispatch so page listeners have had a
  // chance to prevent the default action. Use CSS coordinates at page zoom.
  // Isolated world, top-level frame only. A page cannot trigger the browser's
  // move loop by dispatching a synthetic DOM event.
  std::string script = base::StringPrintf(R"JS((() => {
    const down = window.openWindowPress?.down;
    if (!down || down.defaultPrevented || down.buttons !== 1 ||
        document.pointerLockElement || document.fullscreenElement) return false;
    const {clientX:x,clientY:y} = down;
    if (y>innerHeight*%d/100 || x>=document.documentElement.clientWidth ||
        y>=document.documentElement.clientHeight) return false;
    let e=document.elementFromPoint(x,y);
    if (!e) return false;
    while (e.shadowRoot?.elementFromPoint(x,y) && e.shadowRoot.elementFromPoint(x,y)!==e)
      e=e.shadowRoot.elementFromPoint(x,y);
    // A caret hit alone returns the nearest text even in empty margins.
    // Require the pointer to intersect an actual text fragment.
    const caret = document.caretPositionFromPoint(x,y);
    if (caret?.offsetNode.nodeType === Node.TEXT_NODE) {
      const text = caret.offsetNode;
      const range = document.createRange();
      range.setStart(text, Math.max(0, caret.offset-1));
      range.setEnd(text, Math.min(text.length, caret.offset+1));
      if (text.parentElement && getComputedStyle(text.parentElement).userSelect !== 'none' &&
          [...range.getClientRects()].some(r => x>=r.left && x<r.right &&
                                                 y>=r.top && y<r.bottom)) return false;
    }
    const cursor=getComputedStyle(e).cursor.split(',').pop().trim();
    if (/^(pointer|cell|crosshair|text|vertical-text|move|grab|grabbing|[a-z]+-resize|all-scroll)$/.test(cursor)) return false;
    for (;e;e=e.assignedSlot||e.parentElement||e.getRootNode().host) {
      if (e.isContentEditable || e.draggable ||
          e.matches('iframe,frame,embed,object,a[href],area[href],button,input,label,select,textarea,summary,audio,video,canvas') ||
          (e.tabIndex>=0 && !e.matches('html,body')) ||
          /^(button|checkbox|combobox|grid|link|listbox|menu|menubar|menuitem|option|radio|scrollbar|searchbox|slider|spinbutton|switch|tab|textbox|toolbar|tree|treegrid)$/i.test(e.getAttribute('role')))
          return false;
    }
    return true;
  })())JS",
                                          percent);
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
    if (simulation_ && !moved_)
      Finish(false);
  } else
    TryMove();
}
void WindowDrag::TryMove() {
  if (!moved_ || !eligible_.has_value())
    return;
  tracking_ = false;
  if (!*eligible_ || owner_->IsFullscreen())
    return Finish(false);
  // A page dragstart or mouseup can cancel the gesture after hit testing.
  // Claim the gesture in the renderer before entering the native move loop.
  owner_->GetActiveWebContents()
      ->GetPrimaryMainFrame()
      ->ExecuteJavaScriptInIsolatedWorld(
          uR"JS((() => {
        const press = window.openWindowPress;
        if (!press?.down || document.pointerLockElement || document.fullscreenElement)
          return false;
        press.drag = true;
        getSelection()?.removeAllRanges();
        return true;
      })())JS",
          base::BindOnce(
              [](base::WeakPtr<WindowDrag> drag, base::Value result) {
                if (drag)
                  drag->Finish(result.is_bool() && result.GetBool() &&
                               !drag->owner_->IsFullscreen());
              },
              weak_.GetWeakPtr()),
          ISOLATED_WORLD_ID_CHROME_INTERNAL);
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
    auto drag = weak_.GetWeakPtr();
    widget->RunMoveLoop(offset, views::Widget::MoveLoopSource::kMouse,
                        views::Widget::MoveLoopEscapeBehavior::kDontHide);
#if !BUILDFLAG(IS_MAC)
    // The system's move loop takes the release, so the page would keep a
    // pressed button. AppKit passes the release on. A release that did reach
    // the page has already reset this gesture and its weak pointers.
    if (drag && host_.IsObserving())
      Send(host_.GetSource(), Input::Type::kMouseUp, press_point_);
#endif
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
