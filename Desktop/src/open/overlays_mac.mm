/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 * Caller tracking adapted from Zen a9b6d24f,
 * src/zen/toolkit/common/cocoa/ZenPreviousApplication.mm. */

#include "open/overlays.h"
#include "open/chrome_views.h"
#include "open/little_window.h"
#include "open/menu_bar.h"
#include "open/panels.h"
#include "open/shortcuts.h"
#include "open/sidebar_reveal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

#include "base/containers/flat_set.h"
#include "base/no_destructor.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/layout/browser_view_layout_params.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "open/surfaces.h"
#include "ui/base/accelerators/platform_accelerator_cocoa.h"
#include "ui/events/keycodes/keyboard_code_conversion_mac.h"

#import <AppKit/AppKit.h>

#include "base/functional/bind.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/remote_cocoa/common/native_widget_ns_window.mojom.h"
#include "content/public/browser/web_contents.h"
#include "skia/ext/skia_utils_mac.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/native_widget_mac.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace open_desktop {

namespace {
constexpr std::array kWindowButtons = {NSWindowCloseButton,
                                       NSWindowMiniaturizeButton,
                                       NSWindowZoomButton};

// Set the mask before AppKit creates the frame. Changing it after Init()
// can change the client size and move the restored window.
class MacDialogWidget final : public views::NativeWidgetMac {
 public:
  explicit MacDialogWidget(views::Widget* widget)
      : views::NativeWidgetMac(widget) {}

 private:
  void PopulateCreateWindowParams(
      const views::Widget::InitParams& init,
      remote_cocoa::mojom::CreateWindowParams* params) override {
    views::NativeWidgetMac::PopulateCreateWindowParams(init, params);
    params->style_mask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                         NSWindowStyleMaskFullSizeContentView;
    params->titlebar_appears_transparent = true;
    params->window_title_hidden = true;
  }
};

NSRunningApplication* previous_application;

void RememberApplication(NSRunningApplication* app) {
  if (app && ![app isEqual:NSRunningApplication.currentApplication])
    previous_application = app;
}
}  // namespace

views::NativeWidget* CreateMacDialogWidget(views::Widget* widget) {
  return new MacDialogWidget(widget);
}

void Panel::FinishDialogReveal(bool timed_out) {
  auto* widget = GetWidget();
  if (!widget || widget->IsClosed() || widget->CanActivate())
    return;
  // A crash conceals the replacement document. Let it supply its own frame.
  // If loading never succeeds, retire the invisible singleton so opening
  // Settings or About again creates a fresh WebContents.
  if (concealed()) {
    if (timed_out)
      widget->Close();
    return;
  }

  // A hidden Space or sleeping display can delay presentation indefinitely.
  // Release our opacity hold, but don't take focus on a late wake-up.
  widget->SetOpacity(1.f);
  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  // Chromium can itself defer alpha until the first compositor frame.
  if (window.alphaValue < 1) {
    if (timed_out)
      widget->Close();
    return;
  }
  widget->widget_delegate()->SetCanActivate(true);
  if (!timed_out && NSApp.isActive && window.isVisible && window.isOnActiveSpace)
    widget->Activate();
}

// AppKit exposes the window itself beyond the last compositor frame while
// growing. Leave transparent windows to Chromium's glass frame controller.
void SetWindowFrameColor(views::Widget* widget, SkColor color) {
  if (!widget || widget->IsClosed())
    return;
  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  if (window.isOpaque)
    window.backgroundColor = skia::SkColorToSRGBNSColor(color);
}

int DialogTitlebarHeight(views::Widget* widget) {
  if (!widget || widget->IsClosed())
    return 0;
  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  if (!window)
    return 0;
  // The full-size content view extends under the title bar. Account for
  // the controls too, even on systems with a transparent layout guide.
  CGFloat top = NSHeight(window.frame) - NSMaxY(window.contentLayoutRect);
  for (auto kind : kWindowButtons) {
    NSButton* button = [window standardWindowButton:kind];
    if (button) {
      NSRect rect = [button convertRect:button.bounds toView:nil];
      top = std::max(top, NSHeight(window.frame) - NSMinY(rect));
    }
  }
  return std::ceil(top);
}

int CaptionWidth(BrowserView* view) {
  const auto params =
      view->browser_widget()->GetFrameView()->GetBrowserLayoutParams();
  return std::ceil(params.leading_exclusion.ContentWithPadding().width());
}

int FullscreenTopInset(views::View* view) {
  auto* widget = view->GetWidget();
  if (!widget || widget->IsClosed() || !widget->IsFullscreen())
    return 0;
  // Full travel before the frame applies the live AppKit reveal fraction.
  // A notched display already reserves the menu bar above the window.
  NSScreen* screen = widget->GetNativeWindow().GetNativeNSWindow().screen;
  const CGFloat menu = screen.safeAreaInsets.top > 0
                           ? 0
                           : NSApplication.sharedApplication.mainMenu.menuBarHeight;
  const NSRect title = [NSWindow frameRectForContentRect:NSZeroRect
                                               styleMask:NSWindowStyleMaskTitled];
  return std::ceil(menu + NSHeight(title));
}

void SidebarReveal::PositionWindowButtons() {
  // Popups and DevTools have a system title bar outside our client area.
  auto* widget = view_->browser_widget();
  if (!widget || widget->IsClosed() || !view_->GetIsNormalType())
    return;
  NSWindow* window = view_->GetNativeWindow().GetNativeNSWindow();
  if (!window)
    return;
  const auto mode = GetFrameMode(view_);
  if (mode.little) {
    // The Back button is fixed to the leading edge of this WebUI. The first
    // layout comes before the window is registered, and so before its panels.
    auto* panels = GetPanels(view_->browser());
    if (auto* little = panels ? panels->Find("little") : nullptr) {
      little->SetProperty(views::kViewIgnoredByLayoutKey, true);
      auto bounds = view_->GetLocalBounds();
      bounds.Inset(gfx::Insets::TLBR(0, CaptionWidth(view_), 0, 0));
      little->SetBoundsRect(bounds);
    }
  }
  const bool slides = !mode.little && !mode.welcome && !view_->IsFullscreen();
  const bool hidden = view_->IsFullscreen() ||
                      (slides && phase_ == Phase::kHidden);
  // On the opposite edge, mirror the motion out through the left edge.
  const double dx = slides && moving() ? -std::abs(offset_) : 0;
  const auto* header = view_->top_container();
  const int center = mode.little ? 26 : header->y() +
      (kSidebarHeaderHeight - kAddressToolbarHeight) / 2;
  std::array<double, 3> origins;
  for (size_t i = 0; i < kWindowButtons.size(); ++i) {
    NSButton* button = [window standardWindowButton:kWindowButtons[i]];
    NSView* parent = button.superview;
    NSRect frame = button.frame;
    origins[i] = button_origins_ ? (*button_origins_)[i] : frame.origin.x;
    frame.origin.x = origins[i] + dx;
    if (!hidden && !mode.welcome) {
      NSPoint mid = [parent convertPoint:NSMakePoint(0, NSHeight(window.frame) - center)
                                fromView:nil];
      frame.origin.y = mid.y - NSHeight(frame) / 2;
    }
    if (!NSEqualPoints(frame.origin, button.frame.origin))
      [button setFrameOrigin:frame.origin];
    if (button.hidden != hidden)
      button.hidden = hidden;
  }
  // Never integrate frame deltas. AppKit may relayout during the slide.
  if (moving())
    button_origins_ = origins;
  else
    button_origins_.reset();
}

base::ListValue WindowButtonFrames(views::Widget* widget) {
  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  base::ListValue result;
  for (auto kind : kWindowButtons) {
    NSButton* button = [window standardWindowButton:kind];
    if (!button)
      continue;
    NSRect rect = [button convertRect:button.bounds toView:window.contentView];
    result.Append(base::DictValue()
                      .Set("visible", !button.isHiddenOrHasHiddenAncestor)
                      .Set("enabled", static_cast<bool>(button.enabled))
                      .Set("x", NSMinX(rect))
                      .Set("y", window.contentView.isFlipped
                                    ? NSMinY(rect)
                                    : NSHeight(window.contentView.bounds) - NSMaxY(rect))
                      .Set("width", NSWidth(rect))
                      .Set("height", NSHeight(rect)));
  }
  return result;
}

void ObserveLittleCaller() {
  NSWorkspace* workspace = NSWorkspace.sharedWorkspace;
  RememberApplication(workspace.frontmostApplication);
  // Launch Services can activate the browser before delivering the URL.
  [workspace.notificationCenter
      addObserverForName:NSWorkspaceDidDeactivateApplicationNotification
                  object:nil
                   queue:NSOperationQueue.mainQueue
              usingBlock:^(NSNotification* event) {
                RememberApplication(event.userInfo[NSWorkspaceApplicationKey]);
              }];
}

base::OnceClosure CaptureLittleCaller() {
  RememberApplication(NSWorkspace.sharedWorkspace.frontmostApplication);
  NSRunningApplication* caller = previous_application;
  if (!caller || caller.terminated)
    return {};
  return base::BindOnce(^{
    if (!caller.terminated)
      [caller activateWithOptions:0];
  });
}

bool HandleOverlayEvent(NSEvent* event) {
  if (event.type != NSEventTypeKeyDown && event.type != NSEventTypeMouseMoved &&
      event.type != NSEventTypeMouseExited &&
      event.type != NSEventTypeLeftMouseDown &&
      event.type != NSEventTypeRightMouseDown &&
      event.type != NSEventTypeLeftMouseDragged) {
    return false;
  }
  if (!event.window)
    return false;
  auto* view = BrowserView::GetBrowserViewForNativeWindow(
      gfx::NativeWindow(event.window));
  if (!view) {
    return false;
  }
  if (event.type == NSEventTypeKeyDown) {
    return OverlayKey(view,
                      input::NativeWebKeyboardEvent(gfx::NativeEvent(event)));
  }
  NSView* client = event.window.contentView;
  // Views inside the window have tracking areas of their own.
  if (event.type == NSEventTypeMouseExited &&
      ![client.trackingAreas containsObject:event.trackingArea]) {
    return false;
  }
  auto point = [client convertPoint:event.locationInWindow fromView:nil];
  gfx::Point local(
      point.x, client.isFlipped ? point.y : NSHeight(client.bounds) - point.y);
  views::View::ConvertPointToTarget(view->GetWidget()->GetRootView(), view,
                                    &local);
  OverlayPointer(view, local,
                 event.type == NSEventTypeLeftMouseDown ||
                     event.type == NSEventTypeRightMouseDown);
  return false;
}

void RaiseNativeView(content::WebContents* contents) {
  if (!contents)
    return;
  NSView* view = contents->GetNativeView().GetNativeNSView();
  NSView* superview = view ? view.superview : nil;
  if (!superview || superview.subviews.lastObject == view)
    return;
  [superview addSubview:view positioned:NSWindowAbove relativeTo:nil];
}

base::ScopedClosureRunner ObserveMenuTracking(
    base::RepeatingCallback<void(bool)> callback) {
  NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
  id opened = [center
      addObserverForName:NSMenuDidBeginTrackingNotification
                  object:nil
                   queue:nil
              usingBlock:^(NSNotification* event) {
                if (event.object != NSApp.mainMenu)
                  callback.Run(true);
              }];
  id closed = [center addObserverForName:NSMenuDidEndTrackingNotification
                                  object:nil
                                   queue:nil
                              usingBlock:^(NSNotification* event) {
                                if (event.object != NSApp.mainMenu)
                                  callback.Run(false);
                              }];
  return base::ScopedClosureRunner(base::BindOnce(^{
    [center removeObserver:opened];
    [center removeObserver:closed];
  }));
}

void OrderNativeViews(const std::vector<content::WebContents*>& front) {
  NSMutableArray<NSView*>* raised = [NSMutableArray array];
  for (auto* contents : front) {
    NSView* view =
        contents ? contents->GetNativeView().GetNativeNSView() : nil;
    if (view.superview)
      [raised addObject:view];
  }
  NSView* parent = raised.firstObject.superview;
  NSMutableArray<NSView*>* order = [parent.subviews mutableCopy];
  [order removeObjectsInArray:raised];
  [order addObjectsFromArray:raised];
  // This runs on each layout. Moving a view that is already in place would
  // drop its hover state and first responder.
  if (!parent || [order isEqualToArray:parent.subviews])
    return;
  [parent
      sortSubviewsUsingFunction:[](__kindof NSView* a, __kindof NSView* b,
                                   void* context) {
        NSArray<NSView*>* wanted = (__bridge NSArray<NSView*>*)context;
        const NSUInteger first = [wanted indexOfObjectIdenticalTo:a];
        const NSUInteger second = [wanted indexOfObjectIdenticalTo:b];
        return first < second   ? NSOrderedAscending
               : first > second ? NSOrderedDescending
                                : NSOrderedSame;
      }
                        context:(__bridge void*)order];
}

bool HasMarkedText(views::Widget* widget) {
  // Pages and Views text fields both receive text through this protocol.
  NSResponder* responder =
      widget->GetNativeWindow().GetNativeNSWindow().firstResponder;
  return [responder conformsToProtocol:@protocol(NSTextInputClient)] &&
         [(id<NSTextInputClient>)responder hasMarkedText];
}

namespace {

struct MenuCommandAction {
  int command;
  std::string_view action;
};

constexpr std::array<MenuCommandAction, 24> kMenuCommandActions = {{
    {IDC_TOGGLE_VERTICAL_TABS_COLLAPSE, "toggle-sidebar"},
    {IDC_WINDOW_PIN_TAB, "toggle-pin-tab"},
    {IDC_DUPLICATE_TAB, "duplicate-tab"},
    {IDC_COPY_URL, "copy-url"},
    {IDC_BACK, "back"},
    {IDC_FORWARD, "forward"},
    {IDC_CYCLE_TO_NEXT_TAB, "next-tab"},
    {IDC_CYCLE_TO_PREV_TAB, "previous-tab"},
    {IDC_OPEN_FILE, "openFileKb"},
    {IDC_SAVE_PAGE, "key_savePage"},
    {IDC_RESTORE_TAB, "key_restoreLastClosedTabOrWindowOrSession"},
    {IDC_FOCUS_LOCATION, "focusURLBar"},
    {IDC_FIND, "key_find"},
    {IDC_CONTENT_CONTEXT_SELECTALL, "key_selectAll"},
    {IDC_RELOAD, "key_reload"},
    {IDC_OPTIONS, "key_preferences"},
    {IDC_BOOKMARK_THIS_TAB, "addBookmarkAsKb"},
    {IDC_MANAGE_EXTENSIONS, "key_openAddons"},
    {IDC_PRINT, "printKb"},
    {IDC_BOOKMARK_ALL_TABS, "bookmarkAllTabsKb"},
    {IDC_RELOAD_BYPASSING_CACHE, "key_reload_skip_cache"},
    {IDC_FIND_NEXT, "key_findAgain"},
    {IDC_FIND_PREVIOUS, "key_findPrevious"},
    {IDC_STOP, "key_stop"},
}};

base::flat_set<int>& OverriddenMenuCommands() {
  static base::NoDestructor<base::flat_set<int>> overridden;
  return *overridden;
}

void ApplyBindingToMenuItem(NSMenuItem* item, const Binding& binding) {
  const ui::Accelerator accel = binding.Key();
  unichar shifted = 0;
  unichar plain = 0;
  if (accel.key_code() != ui::VKEY_UNKNOWN &&
      ui::MacKeyCodeForWindowsKeyCode(accel.key_code(), 0, &shifted, &plain) !=
          -1) {
    KeyEquivalentAndModifierMask* equivalent =
        ui::GetKeyEquivalentAndModifierMaskFromAccelerator(accel);
    item.keyEquivalent = equivalent.keyEquivalent;
    item.keyEquivalentModifierMask = equivalent.modifierMask;
  } else {
    item.keyEquivalent = @"";
    item.keyEquivalentModifierMask = 0;
  }
}

void SyncMenuItems(NSMenu* menu, const std::vector<Binding>& bindings) {
  if (!menu)
    return;
  NSArray<NSMenuItem*>* items = menu.itemArray;
  const NSUInteger count = items.count;
  for (NSUInteger i = 0; i < count; ++i) {
    NSMenuItem* item = items[i];
    if (item.submenu)
      SyncMenuItems(item.submenu, bindings);
    if (item.isSeparatorItem || item.tag <= 0)
      continue;
    auto mapping = std::ranges::find(kMenuCommandActions, item.tag,
                                     &MenuCommandAction::command);
    if (mapping == kMenuCommandActions.end())
      continue;
    auto binding =
        std::ranges::find(bindings, mapping->action, &Binding::action);
    if (binding == bindings.end())
      continue;
    ApplyBindingToMenuItem(item, *binding);
    if (item.tag == IDC_RELOAD_BYPASSING_CACHE && i > 0) {
      NSMenuItem* prev = items[i - 1];
      if (prev.tag == IDC_RELOAD) {
        const BOOL matches_prev =
            item.keyEquivalent.length > 0 && prev.keyEquivalent.length > 0 &&
            [item.keyEquivalent caseInsensitiveCompare:prev.keyEquivalent] ==
                NSOrderedSame &&
            (![item.keyEquivalent isEqualToString:prev.keyEquivalent] ||
             item.keyEquivalentModifierMask != prev.keyEquivalentModifierMask);
        item.alternate = matches_prev;
      }
    }
  }
}

}  // namespace

void SyncMenuBarShortcuts(Profile* profile) {
  if (!profile)
    return;
  auto& overridden = OverriddenMenuCommands();
  overridden.clear();
  for (const auto& entry : kMenuCommandActions) {
    if (IsShortcutCustomized(profile, entry.action))
      overridden.insert(entry.command);
  }
  if (IsShortcutCustomized(profile, "next-tab"))
    overridden.insert(IDC_SELECT_NEXT_TAB);
  if (IsShortcutCustomized(profile, "previous-tab"))
    overridden.insert(IDC_SELECT_PREVIOUS_TAB);
  if (!NSApp || !NSApp.mainMenu)
    return;
  SyncMenuItems(NSApp.mainMenu, EffectiveShortcuts(profile));
}

bool IsMenuCommandShortcutOverridden(int command_id) {
  return OverriddenMenuCommands().contains(command_id);
}

}  // namespace open_desktop
