#include "open/surfaces.h"

#include "base/functional/bind.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "open/sidebar_ui.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_targeter.h"
#include "ui/views/view_targeter_delegate.h"

namespace open_desktop {

#if BUILDFLAG(IS_MAC)
void SetNativeHitRegion(content::WebContents* contents,
                        const gfx::Rect& region);
#endif

namespace {

class Surface : public views::WebView {
  METADATA_HEADER(Surface, views::WebView)

 public:
  explicit Surface(Profile* profile) : views::WebView(profile) {
    SetAcceleratorHandling(views::WebContentsAcceleratorHandling::kEnabled);
  }

 private:
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    // Leave the observer notification before starting the replacement load.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<content::WebContents> contents) {
                         if (contents) {
                           contents->GetController().Reload(
                               content::ReloadType::NORMAL, false);
                         }
                       },
                       web_contents()->GetWeakPtr()));
  }
};

BEGIN_METADATA(Surface)
END_METADATA

// The P1 solid rectangle, relative to the page host. Keep in sync with
// overlay.css.
constexpr gfx::Rect kSolidRegion(300, 350, 200, 200);

class Overlay : public Surface,
                public views::ViewObserver,
                public views::ViewTargeterDelegate {
  METADATA_HEADER(Overlay, Surface)

 public:
  Overlay(Profile* profile, views::View* contents) : Surface(profile) {
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetEventTargeter(std::make_unique<views::ViewTargeter>(this));
    observation_.Observe(contents);
    SetBoundsRect(contents->bounds());
    const GURL url("chrome://open-overlay/");
    GetWebContents(url)->SetPageBaseBackgroundColor(SK_ColorTRANSPARENT);
#if BUILDFLAG(IS_MAC)
    SetNativeHitRegion(web_contents(), kSolidRegion);
#endif
    LoadInitialURL(url);
  }

 private:
  // WebView resets its stored focus behavior when attaching WebContents.
  FocusBehavior GetFocusBehavior() const override {
    return FocusBehavior::NEVER;
  }

  bool DoesIntersectRect(const views::View* target,
                         const gfx::Rect& rect) const override {
    return kSolidRegion.Intersects(rect) &&
           target->GetLocalBounds().Intersects(rect);
  }

  void OnViewBoundsChanged(views::View* contents) override {
    SetBoundsRect(contents->bounds());
  }

  void OnViewIsDeleting(views::View* contents) override {
    observation_.Reset();
  }

  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

BEGIN_METADATA(Overlay)
END_METADATA

}  // namespace

std::unique_ptr<views::View> CreateSidebar(BrowserWindowInterface* window) {
  auto sidebar = std::make_unique<Surface>(window->GetProfile());
  sidebar->SetID(kSidebarViewId);
  // Give FlexLayout a nonzero preferred height of one tab row.
  sidebar->SetPreferredSize(
      gfx::Size(tabs::kVerticalTabStripDefaultUncollapsedWidth, 40));
  const GURL url("chrome://open-sidebar/");
  SidebarUI::Attach(sidebar->GetWebContents(url), window);
  sidebar->LoadInitialURL(url);
  return sidebar;
}

void SetSidebarHovered(views::View* region, bool hovered) {
  auto* sidebar = static_cast<Surface*>(region->GetViewByID(kSidebarViewId));
  if (auto* ui = sidebar->web_contents()->GetWebUI()) {
    ui->GetController()->GetAs<SidebarUI>()->SetImplicitHover(hovered);
  }
}

std::unique_ptr<views::View> CreateOverlay(BrowserWindowInterface* window,
                                           views::View* contents) {
  return std::make_unique<Overlay>(window->GetProfile(), contents);
}

}  // namespace open_desktop
