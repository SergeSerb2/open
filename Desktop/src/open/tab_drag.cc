#include "open/tab_drag.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/pickle.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/autocomplete_classifier_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/drop_data.h"
#include "net/base/filename_util.h"
#include "net/base/mime_util.h"
#include "open/basics.h"
#include "open/chrome_views.h"
#include "open/overlays.h"
#include "open/sidebar_drop.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/mime_util/mime_util.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/custom_data_helper.h"
#include "ui/base/clipboard/file_info.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/dragdrop/os_exchange_data_provider.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/display/screen.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/views/animation/bounds_animator.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/native_widget_private.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_PLUGINS)
#include "content/public/browser/plugin_service.h"
#endif

namespace open_desktop {
namespace {

using Window = BrowserWindowInterface;
using ui::mojom::DragOperation;

// Tells our pages that the drag has tabs. It holds nothing about them, and
// other applications get no data at all.
constexpr char16_t kTabDragType[] = u"application/x-open-tabs";
constexpr size_t kMaxPanes = 4;
constexpr int kPreviewInset = 8;
constexpr int kPreviewRadius = 10;
constexpr auto kPreviewMotion = base::Milliseconds(180);

enum class Side { kLeft, kRight, kTop, kBottom };
struct SplitPlace {
  tabs::TabHandle pane;
  Side side;
  bool operator==(const SplitPlace&) const = default;
};

Panes PanesOf(tabs::TabInterface* tab) {
  return tab->IsSplit() ? SplitPanes(tab) : Panes{tab};
}

// Marks the place that a drop takes.
class Preview : public views::View {
  METADATA_HEADER(Preview, views::View)

 public:
  // views::View:
  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    const SkColor color =
        ThemeColor(space_theme::kSky, IsDarkTheme(this));
    SetBackground(views::CreateRoundedRectBackground(SkColorSetA(color, 0x40),
                                                     kPreviewRadius));
    SetBorder(views::CreateRoundedRectBorder(2, kPreviewRadius, color));
  }
};

BEGIN_METADATA(Preview)
END_METADATA

std::unique_ptr<views::Widget> CreatePopup(gfx::NativeView parent,
                                           const gfx::Rect& bounds,
                                           bool accepts_events) {
  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.name = "TabDrag";
  params.parent = parent;
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  params.activatable = views::Widget::InitParams::Activatable::kNo;
  params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
  params.accept_events = accepts_events;
  params.bounds = bounds;
  widget->Init(std::move(params));
  return widget;
}

// The drop area over the web pages of one window.
class DropArea : public views::View {
  METADATA_HEADER(DropArea, views::View)

 public:
  using Accepts = base::RepeatingCallback<bool(tabs::TabInterface*)>;

  // `dropped` outlives this view, whose window can close during the drag.
  DropArea(BrowserView* view,
           Accepts accepts,
           std::optional<SplitPlace>* dropped)
      : browser_view_(view), accepts_(std::move(accepts)), dropped_(dropped) {
    // The window server sends no events to a window that is fully clear.
    SetBackground(views::CreateSolidBackground(SkColorSetA(SK_ColorBLACK, 8)));
    preview_ = AddChildView(std::make_unique<Preview>());
    preview_->SetVisible(false);
    animator_.set_tween_type(gfx::Tween::FAST_OUT_SLOW_IN_2);
    animator_.SetAnimationDuration(
        gfx::Animation::PrefersReducedMotion() ? base::TimeDelta()
                                               : kPreviewMotion);
  }

  // views::View:
  bool GetDropFormats(int* formats,
                      std::set<ui::ClipboardFormatType>* types) override {
    types->insert(ui::ClipboardFormatType::DataTransferCustomType());
    return true;
  }

  // This view exists only during a drag of tabs.
  bool CanDrop(const ui::OSExchangeData&) override { return true; }

  int OnDragUpdated(const ui::DropTargetEvent& event) override {
    Aim(event.location());
    return place_ ? ui::DragDropTypes::DRAG_MOVE : ui::DragDropTypes::DRAG_NONE;
  }

  void OnDragExited() override { Show(std::nullopt, {}); }

  DropCallback GetDropCallback(const ui::DropTargetEvent& event) override {
    Aim(event.location());
    // The tabs move after the drag, when no drag code is on the stack.
    *dropped_ = place_;
    return base::BindOnce(
        [](bool takes, const ui::DropTargetEvent&, DragOperation& operation,
           std::unique_ptr<ui::LayerTreeOwner>) {
          operation = takes ? DragOperation::kMove : DragOperation::kNone;
        },
        place_.has_value());
  }

 private:
  void Aim(const gfx::Point& point) {
    auto* view = static_cast<BrowserView*>(browser_view_.view());
    if (!view)
      return Show(std::nullopt, {});
    for (ContentsContainerView* pane :
         view->multi_contents_view()->contents_container_views()) {
      if (!pane->GetVisible())
        continue;
      gfx::Rect bounds = pane->GetBoundsInScreen();
      bounds -= GetBoundsInScreen().OffsetFromOrigin();
      auto* contents = pane->contents_view()->web_contents();
      if (!contents || !bounds.Contains(point))
        continue;
      auto* tab = tabs::TabInterface::MaybeGetFromContents(contents);
      if (!tab || !accepts_.Run(tab))
        break;
      const double x =
          static_cast<double>(point.x() - bounds.x()) / bounds.width();
      const double y =
          static_cast<double>(point.y() - bounds.y()) / bounds.height();
      const auto [distance, side] =
          std::min({std::pair(x, Side::kLeft), std::pair(1 - x, Side::kRight),
                    std::pair(y, Side::kTop), std::pair(1 - y, Side::kBottom)});
      const bool across = side == Side::kLeft || side == Side::kRight;
      gfx::Rect half(bounds.x(), bounds.y(),
                     across ? bounds.width() / 2 : bounds.width(),
                     across ? bounds.height() : bounds.height() / 2);
      if (side == Side::kRight)
        half.set_x(bounds.right() - half.width());
      if (side == Side::kBottom)
        half.set_y(bounds.bottom() - half.height());
      half.Inset(kPreviewInset);
      return Show(SplitPlace{tab->GetHandle(), side}, half);
    }
    Show(std::nullopt, {});
  }

  void Show(std::optional<SplitPlace> place, const gfx::Rect& bounds) {
    if (place == place_)
      return;
    // The preview grows from the middle of its place, then moves between
    // places.
    if (place && !place_) {
      gfx::Rect start = bounds;
      start.Inset(gfx::Insets::VH(bounds.height() / 12, bounds.width() / 12));
      animator_.StopAnimatingView(preview_);
      preview_->SetBoundsRect(start);
    }
    place_ = place;
    preview_->SetVisible(place.has_value());
    if (place)
      animator_.AnimateViewTo(preview_, bounds);
  }

  // The window can close during the drag.
  views::ViewTracker browser_view_;
  const Accepts accepts_;
  raw_ptr<views::View> preview_ = nullptr;
  std::optional<SplitPlace> place_;
  const raw_ptr<std::optional<SplitPlace>> dropped_;
  views::BoundsAnimator animator_{this};
};

BEGIN_METADATA(DropArea)
END_METADATA

struct Drag {
  // The first pane stands for a split.
  std::vector<std::string> ids;
  bool folder = false;
  // The drag has nothing to move without its window.
  base::WeakPtr<Window> source;
};
Drag* current = nullptr;

// The tabs of the drag that can still move, or nothing.
Panes TabsOf(const Drag& drag) {
  if (!drag.source)
    return {};
  Panes tabs;
  for (const auto& id : drag.ids) {
    auto* tab = OpenTabData::Find(drag.source->GetProfile(), id);
    if (!tab || OpenTabData::From(tab).Locked(
                    WindowSpaces::From(tab->GetBrowserWindowInterface())))
      return {};
    tabs.push_back(tab);
  }
  return tabs;
}

MoveTarget Beside(tabs::TabInterface* pane) {
  const auto& data = OpenTabData::From(pane);
  return {.section = data.kind(),
          .space = data.space(),
          .folder = data.folder().value_or(""),
          .neighbor = OpenTabData::Id(PanesOf(pane).front())};
}

bool CanSplit(const Drag& drag, tabs::TabInterface* pane) {
  auto* window = pane->GetBrowserWindowInterface();
  const auto& spaces = WindowSpaces::From(window);
  const auto& data = OpenTabData::From(pane);
  if (data.parent() || data.lock_tab() || data.kind() == TabKind::kEssential ||
      spaces.little() || window->GetType() != Window::TYPE_NORMAL ||
      !CheckTarget(window, Beside(pane)).empty())
    return false;
  const auto panes = PanesOf(pane);
  size_t count = panes.size();
  const auto tabs = TabsOf(drag);
  for (auto* tab : tabs) {
    if (std::ranges::contains(panes, tab) ||
        OpenTabData::From(tab).kind() == TabKind::kEssential)
      return false;
    count += PanesOf(tab).size();
  }
  return !tabs.empty() && count <= kMaxPanes;
}

bool Split(const Drag& drag, const SplitPlace& place) {
  auto* pane = place.pane.Get();
  if (!pane || !CanSplit(drag, pane))
    return false;
  auto* window = pane->GetBrowserWindowInterface();
  const bool across = place.side == Side::kLeft || place.side == Side::kRight;
  const std::string axis = across ? "vsep" : "hsep";
  const std::string layout =
      !pane->IsSplit() || SplitLayout(pane) == axis ? axis : "grid";
  if (!MoveItems(window, drag.ids, Beside(pane)).empty())
    return false;
  Panes added;
  for (auto* tab : TabsOf(drag)) {
    // Synced windows share the sidebar, but each has its own tabs.
    if (tab->GetBrowserWindowInterface() != window)
      ActivateInWindow(window, tab, /*exchange_active=*/false);
    std::ranges::copy(PanesOf(tab), std::back_inserter(added));
  }
  auto panes = PanesOf(pane);
  auto at = std::ranges::find(panes, pane);
  if (place.side == Side::kRight || place.side == Side::kBottom)
    ++at;
  panes.insert(at, added.begin(), added.end());
  if (CreateSplit(panes, layout).empty()) {
    RecordMove(window->GetProfile(), kMoveSplit);
    ActivateTab(added.front());
  }
  // The tabs did move, also when the pages did not join.
  return true;
}

// Opens a window with its own Spaces, with the pointer near its first tab.
bool MoveToNewWindow(const Drag& drag, const gfx::Point& point) {
  const auto tabs = TabsOf(drag);
  if (tabs.empty() || !drag.source)
    return false;
  // A window of its own that loses all its tabs would only close and reopen.
  const auto rows = SidebarTabs(drag.source.get());
  if (!WindowSpaces::From(drag.source.get()).synced() &&
      std::ranges::all_of(rows, [&](auto* row) {
        return std::ranges::any_of(tabs, [&](auto* tab) {
          return std::ranges::contains(PanesOf(tab), row);
        });
      }))
    return false;
  gfx::Rect bounds = BrowserView::GetBrowserViewForBrowser(drag.source.get())
                         ->GetWidget()
                         ->GetRestoredBounds();
  auto* created = OpenUnsyncedWindow(drag.source->GetProfile());
  if (!created)
    return false;
  bounds.set_origin(point - gfx::Vector2d(100, 60));
  bounds.AdjustToFit(
      display::Screen::Get()->GetDisplayNearestPoint(point).work_area());
  BrowserView::GetBrowserViewForBrowser(created)->GetWidget()->SetBounds(
      bounds);
  auto& spaces = WindowSpaces::From(created);
  auto* strip = created->GetTabStripModel();
  const auto blank = strip->GetActiveTab()->GetHandle();
  for (auto* tab : tabs) {
    const auto& data = OpenTabData::From(tab);
    if (data.kind() != TabKind::kEssential) {
      TakeTab(created, tab, *spaces.Find(spaces.active()));
      continue;
    }
    // Every synced window shows the Essentials, so they do not leave.
    Panes opened;
    const std::string layout = tab->IsSplit() ? SplitLayout(tab) : "";
    for (auto* pane : PanesOf(tab)) {
      NavigateParams params(created, pane->GetContents()->GetVisibleURL(),
                            ui::PAGE_TRANSITION_LINK);
      params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
      params.open_container = OpenTabData::From(pane).container();
      params.open_skip_space_routing = true;
      Navigate(&params);
      if (params.navigated_or_inserted_contents) {
        opened.push_back(tabs::TabInterface::GetFromContents(
            params.navigated_or_inserted_contents.get()));
      }
    }
    if (opened.size() >= 2 && !layout.empty())
      CreateSplit(std::move(opened), layout);
  }
  if (auto* tab = blank.Get();
      tab && tab->GetBrowserWindowInterface() == created && strip->count() > 1)
    strip->CloseTab(blank, CLOSE_NONE);
  return true;
}

gfx::Size PictureSize(int width, int height) {
  return gfx::Size(std::clamp(width, 32, 400), std::clamp(height, 32, 400));
}

float PictureScale(BrowserView* view) {
  return display::Screen::Get()
      ->GetDisplayNearestWindow(view->GetWidget()->GetNativeWindow())
      .device_scale_factor();
}

// The dragged row for the system drag. The page draws its own one.
gfx::ImageSkia Picture(BrowserView* view,
                       const Drag& drag,
                       const gfx::Size& size) {
  const bool dark = IsDarkTheme(view);
  const float scale = PictureScale(view);
  gfx::Canvas canvas(size, scale, /*is_opaque=*/false);
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setColor(ThemeColor(space_theme::kSail, dark));
  canvas.DrawRoundRect(gfx::Rect(size), kPreviewRadius, flags);

  gfx::Rect text(size);
  text.Inset(gfx::Insets::VH(0, 10));
  std::u16string title;
  if (drag.folder) {
    title = base::UTF8ToUTF16(WindowSpaces::From(view->browser())
                                  .FindFolder(drag.ids.front())
                                  ->name);
  } else if (drag.ids.size() > 1) {
    title = base::NumberToString16(drag.ids.size()) + u" tabs";
  } else {
    auto* tab = OpenTabData::Find(view->GetProfile(), drag.ids.front());
    auto* contents = tab->GetContents();
    const auto& renamed = OpenTabData::From(tab).custom_title();
    title = renamed.empty() ? contents->GetTitle() : base::UTF8ToUTF16(renamed);
    auto* entry = contents->GetController().GetLastCommittedEntry();
    if (entry && entry->GetFavicon().valid) {
      const auto icon = entry->GetFavicon().image.AsImageSkia();
      const bool tile = size.width() < 100;
      const gfx::Rect place(tile ? (size.width() - 16) / 2 : text.x(),
                            (size.height() - 16) / 2, 16, 16);
      canvas.DrawImageInt(icon, 0, 0, icon.width(), icon.height(), place.x(),
                          place.y(), place.width(), place.height(),
                          /*filter=*/true);
      if (tile)
        title.clear();
      text.set_x(place.right() + 8);
      text.set_width(std::max(0, size.width() - 10 - text.x()));
    }
  }
  canvas.DrawStringRect(title, gfx::FontList(),
                        ThemeColor(space_theme::kInk, dark), text);
  return gfx::ImageSkia::CreateFromBitmap(canvas.GetBitmap(), scale);
}

std::unique_ptr<ui::OSExchangeData> DragData(
    const gfx::ImageSkia& image,
    const gfx::Vector2d& pointer) {
  auto data = std::make_unique<ui::OSExchangeData>();
  base::Pickle pickle;
  ui::WriteCustomDataToPickle(
      std::unordered_map<std::u16string, std::u16string>{{kTabDragType, u""}},
      &pickle);
  data->SetPickledData(ui::ClipboardFormatType::DataTransferCustomType(),
                       pickle);
  data->provider().SetDragImage(image, pointer);
  return data;
}

// The pages of a window, without the part under a floating sidebar.
gfx::Rect PageArea(BrowserView* view) {
  gfx::Rect area = view->multi_contents_view()->GetBoundsInScreen();
  if (auto* sidebar = VisibleSidebar(view)) {
    const gfx::Rect card = sidebar->GetBoundsInScreen();
    if (card.Intersects(area)) {
      const int left = std::max(area.x(), card.right());
      if (card.CenterPoint().x() < area.CenterPoint().x())
        area.SetByBounds(left, area.y(), area.right(), area.bottom());
      else
        area.set_width(std::max(0, card.x() - area.x()));
    }
  }
  return area;
}

std::vector<std::unique_ptr<views::Widget>> CoverPages(
    const Drag& drag,
    std::optional<SplitPlace>* dropped) {
  std::vector<std::unique_ptr<views::Widget>> areas;
  for (Window* window : GetAllBrowserWindowInterfaces()) {
    auto* view = BrowserView::GetBrowserViewForBrowser(window);
    if (window->GetProfile() != drag.source->GetProfile() || !view ||
        window->GetType() != Window::TYPE_NORMAL ||
        WindowSpaces::From(window).little() ||
        !view->GetWidget()->IsVisible() || view->GetWidget()->IsMinimized())
      continue;
    const gfx::Rect bounds = PageArea(view);
    if (bounds.IsEmpty())
      continue;
    auto widget = CreatePopup(view->GetWidget()->GetNativeView(), bounds,
                              /*accepts_events=*/true);
    widget->SetContentsView(std::make_unique<DropArea>(
        view, base::BindRepeating(&CanSplit, drag), dropped));
    widget->ShowInactive();
    areas.push_back(std::move(widget));
  }
  return areas;
}

// The page has the mouse, and the system drag takes the release. Without it
// the page thinks that the button stays down.
void ReleaseMouse(content::WebContents* page, const gfx::PointF& point) {
  blink::WebMouseEvent up(blink::WebInputEvent::Type::kMouseUp,
                          blink::WebInputEvent::kNoModifiers,
                          base::TimeTicks::Now());
  up.button = blink::WebPointerProperties::Button::kLeft;
  up.click_count = 1;
  up.SetPositionInWidget(point);
  page->GetPrimaryMainFrame()->GetRenderWidgetHost()->ForwardMouseEvent(up);
}

// True when the button is still down: Escape ended the drag, not a drop.
bool Escaped(views::Widget* widget) {
#if BUILDFLAG(IS_LINUX)
  // X11 does not report the release after a drag.
  return false;
#else
  return widget->native_widget_private()->IsMouseButtonDown();
#endif
}

// Takes the drops that the sidebar pages of this profile got, and says where
// the last one was: on the page of `view` or on another one.
std::optional<mojom::DragEnd> TakePageDrop(BrowserView* view) {
  std::optional<mojom::DragEnd> end;
  for (Window* window : GetAllBrowserWindowInterfaces()) {
    auto* other = BrowserView::GetBrowserViewForBrowser(window);
    auto* sidebar = other && window->GetProfile() == view->GetProfile()
                        ? VisibleSidebar(other)
                        : nullptr;
    if (sidebar && SidebarDrop::Take(sidebar->GetWebContents()))
      end = other == view ? mojom::DragEnd::kDropped : mojom::DragEnd::kMoved;
  }
  return end;
}

mojom::DragEnd RunDrag(BrowserView* view,
                       const Drag& drag,
                       const mojom::DragPicture& picture) {
  views::ViewTracker tracker(view);
  TakePageDrop(view);
  auto* widget = view->GetWidget();
  ReleaseMouse(VisibleSidebar(view)->GetWebContents(),
               gfx::PointF(picture.x, picture.y));
  std::optional<SplitPlace> place;
  {
    const auto areas = CoverPages(drag, &place);
    const auto size = PictureSize(picture.width, picture.height);
    const gfx::Vector2d pointer(std::clamp(picture.grab_x, 0, size.width()),
                                std::clamp(picture.grab_y, 0, size.height()));
    widget->RunDragDropLoop(
        nullptr, DragData(Picture(view, drag, size), pointer),
        display::Screen::Get()->GetCursorScreenPoint() -
            widget->GetWindowBoundsInScreen().OffsetFromOrigin(),
        ui::DragDropTypes::DRAG_MOVE, ui::mojom::DragEventSource::kMouse);
  }
  if (!tracker.view())
    return mojom::DragEnd::kMoved;
  if (auto end = TakePageDrop(view))
    return *end;
  const gfx::Point point = display::Screen::Get()->GetCursorScreenPoint();
  const bool moved =
      place ? Split(drag, *place)
            : !Escaped(widget) &&
                  !display::Screen::Get()->GetWindowAtScreenPoint(point) &&
                  MoveToNewWindow(drag, point);
  return moved ? mojom::DragEnd::kMoved : mojom::DragEnd::kBack;
}

void StartDrag(base::WeakPtr<Window> source,
               std::vector<std::string> ids,
               mojom::DragPicturePtr picture,
               base::OnceCallback<void(mojom::DragEnd)> done) {
  auto* view =
      source ? BrowserView::GetBrowserViewForBrowser(source.get()) : nullptr;
  if (current || !view || !VisibleSidebar(view))
    return std::move(done).Run(mojom::DragEnd::kBack);
  const auto& spaces = WindowSpaces::From(source.get());
  const auto* folder =
      ids.size() == 1 ? spaces.FindFolder(ids.front()) : nullptr;
  Drag drag{.ids = std::move(ids), .folder = !!folder, .source = source};
  if (folder ? spaces.Locked(folder->space) : TabsOf(drag).empty())
    return std::move(done).Run(mojom::DragEnd::kBack);
  current = &drag;
  const auto end = RunDrag(view, drag, *picture);
  current = nullptr;
  std::move(done).Run(end);
}

// The files that Chromium's tab strip takes too (FilterURLsForDropability in
// browser_root_view.cc). `types` has the MIME type of each file, or an empty
// string.
std::vector<GURL> FilterFiles(Profile* profile,
                              std::vector<GURL> files,
                              const std::vector<std::string>& types) {
  std::vector<GURL> urls;
  for (size_t i = 0; i < files.size(); ++i) {
    bool opens = types[i].empty() || blink::IsSupportedMimeType(types[i]);
#if BUILDFLAG(ENABLE_PLUGINS)
    opens = opens || content::PluginService::GetInstance()->HasPlugin(
                         profile, files[i], types[i]);
#endif
    if (opens)
      urls.push_back(std::move(files[i]));
  }
  return urls;
}

std::vector<std::string> FileTypes(const std::vector<base::FilePath>& paths) {
  std::vector<std::string> types(paths.size());
  for (size_t i = 0; i < paths.size(); ++i) {
    if (!net::GetMimeTypeFromFile(paths[i], &types[i]))
      types[i].clear();
  }
  return types;
}

// The links of the drop, or its text as the URL field reads it.
std::vector<GURL> LinksOf(Profile* profile, const content::DropData& drop) {
  std::vector<GURL> urls;
  for (const auto& link : drop.url_infos)
    urls.push_back(link.url);
  if (urls.empty() && drop.text) {
    AutocompleteMatch match;
    AutocompleteClassifierFactory::GetForProfile(profile)->Classify(
        AutocompleteMatch::SanitizeString(*drop.text), false, false,
        metrics::OmniboxEventProto::INVALID_SPEC, &match, nullptr);
    urls.push_back(match.destination_url);
  }
  // A page or another application gets no more than a link in a page: a scheme
  // that every page can open, and no inline document in a tab of its own.
  std::erase_if(urls, [](const GURL& url) {
    return !url.is_valid() || url.SchemeIs(url::kDataScheme) ||
           !content::ChildProcessSecurityPolicy::GetInstance()->IsWebSafeScheme(
               std::string(url.scheme()));
  });
  return urls;
}

// Opens `urls` as new tabs at a target. `initiator` is empty for files of the
// person.
std::string OpenAt(Window* window,
                   const MoveTarget& target,
                   const std::vector<GURL>& urls,
                   const std::optional<url::Origin>& initiator) {
  if (auto error = CheckTarget(window, target); !error.empty())
    return error;
  if (urls.empty())
    return "nothing-to-open";
  auto& spaces = WindowSpaces::From(window);
  const bool essential = target.section == TabKind::kEssential;
  const auto& space =
      *spaces.Find(essential ? spaces.active() : target.space);
  // Before a page loads, not after it.
  if (essential &&
      urls.size() + std::ranges::count_if(SidebarTabs(window), [&](auto* tab) {
        if (tab->IsSplit() && SplitPanes(tab).front() != tab)
          return false;
        const auto& data = OpenTabData::From(tab);
        return data.kind() == TabKind::kEssential &&
               (!spaces.separate_essentials() ||
                data.container() == space.container);
      }) > kEssentialsLimit)
    return "essentials-limit";

  std::vector<std::string> ids;
  for (const auto& url : urls) {
    NavigateParams params(window, url, ui::PAGE_TRANSITION_LINK);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
    params.initiator_origin = initiator;
    params.open_container = space.container;
    params.open_skip_space_routing = true;
    auto insertion = spaces.SetInsertionSpace(space.id);
    Navigate(&params);
    if (params.navigated_or_inserted_contents) {
      ids.push_back(
          OpenTabData::Id(params.navigated_or_inserted_contents.get()));
    }
  }
  auto error = MoveItems(window, ids, target);
  if (!error.empty()) {
    // One of them can be closed already.
    for (const auto& id : ids) {
      if (auto* tab = OpenTabData::Find(window->GetProfile(), id)) {
        tab->GetBrowserWindowInterface()->GetTabStripModel()->CloseTab(
            tab->GetHandle(), CLOSE_NONE);
      }
    }
  }
  return error;
}

}  // namespace

SkBitmap TabDragPictureForTesting(BrowserView* view,
                                  const std::string& id,
                                  int width,
                                  int height) {
  Drag drag{.ids = {id}, .source = view->browser()->GetWeakPtr()};
  if (TabsOf(drag).empty())
    return {};
  return Picture(view, drag, PictureSize(width, height))
      .GetRepresentation(PictureScale(view))
      .GetBitmap();
}

std::unique_ptr<views::Widget> ShowPlace(views::View* pane) {
  gfx::Rect bounds = pane->GetBoundsInScreen();
  bounds.Inset(kPreviewInset);
  auto widget = CreatePopup(pane->GetWidget()->GetNativeView(), bounds,
                            /*accepts_events=*/false);
  widget->SetContentsView(std::make_unique<Preview>());
  widget->ShowInactive();
  return widget;
}

void DragOut(BrowserView* view,
             std::vector<std::string> ids,
             mojom::DragPicturePtr picture,
             base::OnceCallback<void(mojom::DragEnd)> done) {
  // The loop runs until the end of the drag, so not inside the page's message.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&StartDrag, view->browser()->GetWeakPtr(), std::move(ids),
                     std::move(picture), std::move(done)));
}

mojom::DragOfferPtr CurrentDrag(BrowserView* view) {
  auto* window = view->browser();
  if (!current || !current->source ||
      current->source->GetProfile() != window->GetProfile())
    return nullptr;
  if (current->folder) {
    const auto* folder =
        WindowSpaces::From(window).FindFolder(current->ids.front());
    if (!folder || WindowSpaces::From(window).Locked(folder->space))
      return nullptr;
    return mojom::DragOffer::New(current->ids, true, false);
  }
  const auto tabs = TabsOf(*current);
  if (tabs.empty())
    return nullptr;
  return mojom::DragOffer::New(current->ids, false,
                               tabs.size() == 1 && tabs.front()->IsSplit());
}

void OpenDropped(BrowserView* view,
                 const MoveTarget& target,
                 base::OnceCallback<void(std::string)> done) {
  auto* window = view->browser();
  auto* sidebar = VisibleSidebar(view);
  auto drop =
      sidebar ? SidebarDrop::Take(sidebar->GetWebContents()) : std::nullopt;
  if (!drop)
    return std::move(done).Run("no-drop");
  if (drop->filenames.empty()) {
    return std::move(done).Run(OpenAt(window, target,
                                      LinksOf(window->GetProfile(), *drop),
                                      url::Origin()));
  }
  std::vector<base::FilePath> paths;
  std::vector<GURL> files;
  for (const auto& file : drop->filenames) {
    paths.push_back(file.path);
    files.push_back(net::FilePathToFileURL(file.path));
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
      base::BindOnce(&FileTypes, std::move(paths)),
      base::BindOnce(
          [](base::WeakPtr<Window> weak_window, const MoveTarget& place,
             std::vector<GURL> urls, base::OnceCallback<void(std::string)> reply,
             const std::vector<std::string>& types) {
            std::move(reply).Run(
                weak_window
                    ? OpenAt(weak_window.get(), place,
                             FilterFiles(weak_window->GetProfile(),
                                         std::move(urls), types),
                             /*initiator=*/std::nullopt)
                    : "no-window");
          },
          window->GetWeakPtr(), target, std::move(files), std::move(done)));
}

}  // namespace open_desktop
