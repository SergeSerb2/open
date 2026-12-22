#include "open/space_color_picker.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "open/floating_view.h"
#include "open/overlays.h"
#include "open/panels.h"
#include "open/sidebar_ui.h"
#include "open/space_colors.h"
#include "open/surfaces.h"
#include "open/tab_actions.h"
#include "open/tab_data.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/webview/webview.h"
#include "url/gurl.h"

namespace open_desktop {

namespace {
constexpr base::TimeDelta kMinSaveInterval = base::Seconds(1);
constexpr char kPickerUrl[] =
    "chrome://open-sidebar/overlays/space-color/space-color.html";
}  // namespace

using PickerBase =
    FloatingPage<mojom::SpaceColorHandler, mojom::SpaceColorPage>;

class SpaceColorPickerHost::PickerView : public PickerBase {
  METADATA_HEADER(PickerView, FloatingView)

 public:
  PickerView(BrowserView* owner, SpaceColorPickerHost* host)
      : PickerBase(owner), host_(host) {
    GetViewAccessibility().SetName(u"Space color picker");
  }

  ~PickerView() override {
    if (auto* web = web_contents()) {
      OverlayPipe<mojom::SpaceColorHandler>::Detach(web);
    }
  }

  void PushUpdate() { Update(); }

 protected:
  void Update() override {
    if (!page_ || !host_)
      return;
    if (auto model = host_->BuildModel()) {
      page_->Update(std::move(model));
    }
  }

 private:
  void Preview(std::vector<mojom::SpaceColorStopPtr> colors,
               double opacity,
               double texture) override {
    if (host_) {
      host_->Preview(colors, opacity, texture);
    }
  }

  void Save(std::vector<mojom::SpaceColorStopPtr> colors,
            double opacity,
            double texture) override {
    if (host_) {
      host_->Save(colors, opacity, texture);
    }
  }

  void Done() override {
    if (host_) {
      host_->CommitAndClose();
    }
  }

  void Cancel() override {
    if (host_) {
      host_->Cancel();
    }
  }

  raw_ptr<SpaceColorPickerHost> host_;
};

BEGIN_METADATA(SpaceColorPickerHost, PickerView)
END_METADATA

SpaceColorPickerHost::SpaceColorPickerHost(BrowserView* owner)
    : owner_(owner) {}

SpaceColorPickerHost::~SpaceColorPickerHost() {
  save_timer_.Stop();
  spaces_sub_ = {};
}

SpaceColorPickerHost::PickerView* SpaceColorPickerHost::surface() {
  return static_cast<PickerView*>(view_.view());
}

bool SpaceColorPickerHost::IsOpen() const {
  return view_.view() != nullptr;
}

views::WebView* SpaceColorPickerHost::overlay() {
  return surface();
}

bool SpaceColorPickerHost::Open(const std::string& space_id,
                                std::optional<gfx::Point> anchor_in_browser) {
  if (!owner_)
    return false;
  auto* window = owner_->browser();
  if (!window || window->GetProfile()->IsOffTheRecord())
    return false;
  if (!SidebarRefusal(window).empty())
    return false;
  auto& spaces = WindowSpaces::From(window);
  if (spaces.little())
    return false;
  const std::string target_id = space_id.empty() ? spaces.active() : space_id;
  if (spaces.Locked(target_id))
    return false;
  const Space* space = spaces.Find(target_id);
  if (!space)
    return false;

  if (IsOpen()) {
    if (space_id_ == target_id) {
      explicit_anchor_ = anchor_in_browser;
      surface()->PushUpdate();
      surface()->RequestFocus();
      return true;
    }
    CommitAndClose();
  }

  if (auto* panels = GetPanels(window))
    panels->Dismiss();

  space_id_ = target_id;
  original_theme_json_ = space->theme_json;
  current_theme_json_ = space->theme_json;
  last_persisted_theme_json_ = space->theme_json;
  explicit_anchor_ = anchor_in_browser;
  dirty_ = false;
  saved_any_ = false;
  last_save_ = base::TimeTicks();
  save_timer_.Stop();

  PinPopover(owner_, PopoverOwner::kSpaceColor, true);
  auto panel = std::make_unique<PickerView>(owner_, this);
  view_.SetView(panel.get());
  ShowSiteOverlay(owner_, std::move(panel));
  surface()->Load(GURL(kPickerUrl));
  surface()->RequestFocus();
  spaces_sub_ = spaces.Observe(base::BindRepeating(
      &SpaceColorPickerHost::OnSpacesChanged, base::Unretained(this)));
  return true;
}

gfx::Point SpaceColorPickerHost::ComputeAnchor() const {
  if (explicit_anchor_)
    return *explicit_anchor_;
  const bool right = GetFrameMode(owner_).right;
  if (auto* sidebar = VisibleSidebar(owner_); sidebar && sidebar->IsDrawn()) {
    gfx::Rect bounds = views::View::ConvertRectToTarget(
        sidebar, owner_, sidebar->GetLocalBounds());
    return gfx::Point(right ? bounds.x() : bounds.right(), bounds.y() + 12);
  }
  return gfx::Point(right ? std::max(16, owner_->width() - 332) : 16, 72);
}

mojom::SpaceColorModelPtr SpaceColorPickerHost::BuildModel() const {
  if (!owner_)
    return nullptr;
  auto* window = owner_->browser();
  auto& spaces = WindowSpaces::From(window);
  const Space* space = spaces.Find(space_id_);
  if (!space)
    return nullptr;

  auto model = mojom::SpaceColorModel::New();
  model->space_id = space->id;
  model->space_name = space->name;
  const gfx::Point anchor = ComputeAnchor();
  model->anchor_x = anchor.x();
  model->anchor_y = anchor.y();
  model->right = GetFrameMode(owner_).right;
  model->min_opacity = kMinSpaceOpacity;

  if (const auto spec = ParseSpaceTheme(current_theme_json_)) {
    model->has_theme = true;
    model->opacity = std::clamp(spec->opacity, kMinSpaceOpacity, 0.8);
    model->texture = spec->texture;
    for (size_t i = 0; i < spec->count; ++i) {
      model->colors.push_back(mojom::SpaceColorStop::New(
          static_cast<uint8_t>(std::lround(spec->colors[i][0])),
          static_cast<uint8_t>(std::lround(spec->colors[i][1])),
          static_cast<uint8_t>(std::lround(spec->colors[i][2]))));
    }
  } else {
    model->has_theme = false;
    model->opacity = 0.5;
    model->texture = space_theme::kDefaultTexture;
  }
  return model;
}

std::string SpaceColorPickerHost::BuildThemeJson(
    const std::vector<mojom::SpaceColorStopPtr>& colors,
    double opacity,
    double texture) const {
  if (colors.empty())
    return {};
  SpaceThemeSpec spec;
  spec.count = std::min<size_t>(colors.size(), 3);
  for (size_t i = 0; i < spec.count; ++i) {
    spec.colors[i] = {static_cast<double>(colors[i]->r),
                      static_cast<double>(colors[i]->g),
                      static_cast<double>(colors[i]->b)};
  }
  spec.opacity = std::clamp(opacity, kMinSpaceOpacity, 0.8);
  spec.texture = std::clamp(texture, 0., 1.);
  spec.has_texture = true;
  return SerializeSpaceTheme(spec);
}

void SpaceColorPickerHost::Preview(
    const std::vector<mojom::SpaceColorStopPtr>& colors,
    double opacity,
    double texture) {
  if (!owner_ || !IsOpen())
    return;
  auto* window = owner_->browser();
  if (!SidebarRefusal(window).empty())
    return;
  auto& spaces = WindowSpaces::From(window);
  if (spaces.Locked(space_id_) || !spaces.Find(space_id_))
    return;

  current_theme_json_ = BuildThemeJson(colors, opacity, texture);
  dirty_ = current_theme_json_ != last_persisted_theme_json_;
  spaces.PreviewSpaceTheme(window, space_id_, current_theme_json_);
}

void SpaceColorPickerHost::Save(
    const std::vector<mojom::SpaceColorStopPtr>& colors,
    double opacity,
    double texture) {
  Preview(colors, opacity, texture);
  if (!dirty_)
    return;
  const auto now = base::TimeTicks::Now();
  if (last_save_.is_null() || now - last_save_ >= kMinSaveInterval) {
    FlushSave();
  } else if (!save_timer_.IsRunning()) {
    save_timer_.Start(FROM_HERE, kMinSaveInterval - (now - last_save_), this,
                      &SpaceColorPickerHost::FlushSave);
  }
}

void SpaceColorPickerHost::FlushSave() {
  save_timer_.Stop();
  if (!dirty_ || !owner_)
    return;
  auto* window = owner_->browser();
  if (!window || !SidebarRefusal(window).empty())
    return;
  auto& spaces = WindowSpaces::From(window);
  if (spaces.Locked(space_id_))
    return;
  Space* space = spaces.Find(space_id_);
  if (!space)
    return;
  // UpdateSpace calls OnSpacesChanged before it returns.
  last_persisted_theme_json_ = current_theme_json_;
  dirty_ = false;
  saved_any_ = true;
  last_save_ = base::TimeTicks::Now();
  space->theme_json = current_theme_json_;
  spaces.UpdateSpace(window, *space);
}

void SpaceColorPickerHost::OutsidePress(gfx::Point point) {
  if (IsOpen() && !surface()->HitTestPoint(point)) {
    CommitAndClose();
  }
}

void SpaceColorPickerHost::CommitAndClose() {
  if (!IsOpen())
    return;
  spaces_sub_ = {};
  FlushSave();
  CloseView();
}

void SpaceColorPickerHost::Cancel() {
  if (!IsOpen())
    return;
  spaces_sub_ = {};
  save_timer_.Stop();
  if (owner_) {
    auto* window = owner_->browser();
    auto& spaces = WindowSpaces::From(window);
    if (Space* space = spaces.Find(space_id_);
        space && !spaces.Locked(space_id_) &&
        (current_theme_json_ != original_theme_json_ || saved_any_)) {
      current_theme_json_ = original_theme_json_;
      if (saved_any_ && SidebarRefusal(window).empty()) {
        space->theme_json = original_theme_json_;
        spaces.UpdateSpace(window, *space);
      } else {
        spaces.PreviewSpaceTheme(window, space_id_, original_theme_json_);
      }
    }
  }
  dirty_ = false;
  CloseView();
}

void SpaceColorPickerHost::Relayout() {
  if (auto* panel = surface()) {
    panel->SetBoundsRect(owner_->GetLocalBounds());
    panel->PushUpdate();
  }
}

void SpaceColorPickerHost::OnSpacesChanged() {
  if (!IsOpen() || !owner_)
    return;
  auto* window = owner_->browser();
  auto& spaces = WindowSpaces::From(window);
  if (!spaces.Find(space_id_) || spaces.Locked(space_id_)) {
    CloseView();
    return;
  }
  if (spaces.active() != space_id_) {
    CommitAndClose();
  }
}

void SpaceColorPickerHost::CloseView() {
  save_timer_.Stop();
  spaces_sub_ = {};
  if (auto* panel = surface()) {
    PinPopover(owner_, PopoverOwner::kSpaceColor, false);
    if (panel->parent()) {
      auto removed = panel->parent()->RemoveChildViewT(panel);
    }
  }
  space_id_.clear();
  explicit_anchor_.reset();
}

}  // namespace open_desktop
