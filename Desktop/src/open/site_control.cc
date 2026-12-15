// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/urlbar/ZenSiteDataPanel.sys.mjs (commit a9b6d24f)

#include "open/site_control.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/security_state/content/content_utils.h"
#include "components/security_state/core/security_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest.h"
#include "open/boosts.h"
#include "open/container_permissions.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace open_desktop::site_control {
namespace {

struct PermissionMapping {
  std::string_view id;
  ContentSettingsType type;
};

const auto& PermissionMap() {
  static const std::array<PermissionMapping, 13> mappings = {{
      {"geo", content_settings::GeolocationContentSettingsType()},
      {"desktop-notification", ContentSettingsType::NOTIFICATIONS},
      {"camera", ContentSettingsType::MEDIASTREAM_CAMERA},
      {"microphone", ContentSettingsType::MEDIASTREAM_MIC},
      {"midi", ContentSettingsType::MIDI_SYSEX},
      {"popup", ContentSettingsType::POPUPS},
      {"autoplay", ContentSettingsType::AUTOPLAY},
      {"clipboard", ContentSettingsType::CLIPBOARD_READ_WRITE},
      {"sensors", ContentSettingsType::SENSORS},
      {"sound", ContentSettingsType::SOUND},
      {"usb", ContentSettingsType::USB_GUARD},
      {"serial", ContentSettingsType::SERIAL_GUARD},
      {"hid", ContentSettingsType::HID_GUARD},
  }};
  return mappings;
}

std::optional<ContentSetting> UserSetting(content::RenderFrameHost* frame,
                                          ContentSettingsType type) {
  const auto& origin = frame->GetLastCommittedOrigin();
  if (origin.opaque() || !origin.GetURL().SchemeIsHTTPOrHTTPS())
    return std::nullopt;
  auto* map = HostContentSettingsMapFactory::GetForProfile(
      Profile::FromBrowserContext(frame->GetBrowserContext()));
  content_settings::SettingInfo info;
  auto setting = container_permissions::Read(map, frame, origin.GetURL(),
                                             origin.GetURL(), type, &info);
  if (info.source != content_settings::SettingSource::kUser ||
      info.primary_pattern == ContentSettingsPattern::Wildcard())
    return std::nullopt;
  if (auto* geo = std::get_if<GeolocationSetting>(&setting))
    return content_settings::ToContentSetting(geo->approximate);
  const auto value = std::get<ContentSetting>(setting);
  // A device guard permits the chooser, never blanket device access.
  if (container_permissions::IsDeviceGuard(type) &&
      value == CONTENT_SETTING_ASK)
    return CONTENT_SETTING_ALLOW;
  return value;
}

std::optional<ContentSettingsType> LookupPermissionType(std::string_view id) {
  for (const auto& entry : PermissionMap()) {
    if (entry.id == id) {
      return entry.type;
    }
  }
  return std::nullopt;
}

}  // namespace

DEFINE_USER_DATA(SiteControlController);

class SiteControlController::BubbleView : public views::BubbleDialogDelegate {
 public:
  BubbleView(views::View* anchor, const base::DictValue& state)
      : BubbleDialogDelegate(anchor, views::BubbleBorder::TOP_LEFT) {
    SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
    SetShowTitle(false);
    set_fixed_width(220);
    set_margins(gfx::Insets(9));
    set_close_on_deactivate(false);
    auto container = std::make_unique<views::View>();
    container->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 6));
    SetContentsView(std::move(container));
    Populate(state);
  }

  void Populate(const base::DictValue& state) {
    auto* content = GetContentsView();
    content->RemoveAllChildViews();
    content->AddChildView(std::make_unique<views::Label>(
        base::UTF8ToUTF16(*state.FindString("security_identity"))));
    if (const auto* addons = state.FindList("addons");
        addons && !addons->empty()) {
      for (const auto& item : *addons) {
        if (const auto* name = item.GetDict().FindString("name")) {
          content->AddChildView(
              std::make_unique<views::Label>(base::UTF8ToUTF16(*name)));
        }
      }
    }
    if (const auto* perms = state.FindList("permissions");
        perms && !perms->empty()) {
      for (const auto& item : *perms) {
        const auto* id = item.GetDict().FindString("id");
        const auto* st = item.GetDict().FindString("state");
        if (id && st) {
          content->AddChildView(std::make_unique<views::Label>(
              base::UTF8ToUTF16(*id + ": " + *st)));
        }
      }
    }
    content->InvalidateLayout();
  }
};

SiteControlController::SiteControlController(BrowserWindowInterface* window)
    : window_(window),
      registration_(window->GetUnownedUserDataHost(), *this) {}

SiteControlController::~SiteControlController() {
  Close();
}

SiteControlController* SiteControlController::From(
    BrowserWindowInterface* window) {
  return window ? Get(window->GetUnownedUserDataHost()) : nullptr;
}

bool SiteControlController::IsOpen() const {
  return bubble_widget_ && !bubble_widget_->IsClosed() &&
         bubble_widget_->IsVisible();
}

bool SiteControlController::Open() {
  if (IsOpen()) {
    RefreshBubble();
    return true;
  }
  Close();
  auto* view = BrowserView::GetBrowserViewForBrowser(window_);
  if (!view) {
    return false;
  }
  views::View* anchor = view->GetLocationBarView();
  if (!anchor || !window_->GetTabStripModel()->GetActiveWebContents())
    return false;
  bubble_view_ = std::make_unique<BubbleView>(anchor, GetState());
  bubble_widget_ = views::BubbleDialogDelegate::CreateBubble(
      bubble_view_.get(),
      base::BindRepeating(
          [](SiteControlController* self, views::Widget::ClosedReason) {
            self->OnBubbleClosed();
          },
          base::Unretained(this)));
  bubble_widget_->Show();
  return IsOpen();
}

void SiteControlController::OnBubbleClosed() {
  // CreateBubble invokes this synchronously. The widget must die before
  // its delegate, and a native close must never request a second close.
  auto delegate = std::move(bubble_view_);
  bubble_widget_.reset();
}

bool SiteControlController::Close() {
  auto delegate = std::move(bubble_view_);
  auto widget = std::move(bubble_widget_);
  if (widget)
    widget->CloseNow();
  return false;
}

void SiteControlController::RefreshBubble() {
  if (IsOpen() && bubble_view_) {
    bubble_view_->Populate(GetState());
  }
}

base::DictValue SiteControlController::GetState() const {
  auto* profile = window_->GetProfile();
  auto* active_tab = window_->GetTabStripModel()->GetActiveTab();
  auto* contents = active_tab ? active_tab->GetContents() : nullptr;
  CHECK(contents);
  const GURL& url = contents->GetLastCommittedURL();
  const bool http_or_https = url.SchemeIsHTTPOrHTTPS();

  // Site Control B10 classifies all remaining committed pages as insecure.
  std::string security_identity;
  if (url.SchemeIs("chrome-extension")) {
    security_identity = "extension";
  } else if (url.SchemeIs("https") && !url.host().empty() &&
             security_state::GetSecurityLevel(
                 *security_state::GetCommittedSecurityState(contents)) ==
                 security_state::SECURE) {
    security_identity = "secure";
  } else {
    security_identity = "not-secure";
  }

  const bool share_enabled = http_or_https;
  const bool boost_enabled = boosts::IsEnabled(profile) && http_or_https;
  const bool boosting =
      http_or_https && boosts::HasActiveBoostForDomain(profile, url.host());

  base::ListValue addons;
  if (auto* registry = extensions::ExtensionRegistry::Get(profile)) {
    for (const auto& extension : registry->enabled_extensions()) {
      const bool unpacked =
          extensions::Manifest::IsUnpackedLocation(extension->location());
      if (!extension->is_extension() ||
          (!unpacked && !extension->from_webstore())) {
        continue;
      }
      addons.Append(base::DictValue()
                        .Set("id", extension->id())
                        .Set("name", extension->name()));
    }
  }

  base::ListValue permissions;
  if (http_or_https) {
    for (const auto& entry : PermissionMap()) {
      auto setting = UserSetting(contents->GetPrimaryMainFrame(), entry.type);
      if (setting == CONTENT_SETTING_ALLOW ||
          setting == CONTENT_SETTING_BLOCK) {
        permissions.Append(
            base::DictValue()
                .Set("id", entry.id)
                .Set("state",
                     setting == CONTENT_SETTING_ALLOW ? "allow" : "block"));
      }
    }
  }

  return base::DictValue()
      .Set("open", IsOpen())
      .Set("security_identity", security_identity)
      .Set("share_enabled", share_enabled)
      .Set("boost_enabled", boost_enabled)
      .Set("boosting", boosting)
      .Set("addons", std::move(addons))
      .Set("permissions", std::move(permissions));
}

std::string SiteControlController::SetPermission(tabs::TabInterface* tab,
                                                 std::string_view permission,
                                                 std::string_view state) {
  auto type = LookupPermissionType(permission);
  if (!type.has_value()) {
    return "invalid_args";
  }
  ContentSetting setting = CONTENT_SETTING_DEFAULT;
  if (state == "allow") {
    setting = CONTENT_SETTING_ALLOW;
  } else if (state == "block") {
    setting = CONTENT_SETTING_BLOCK;
  } else if (state == "default") {
    setting = CONTENT_SETTING_DEFAULT;
  } else {
    return "invalid_args";
  }
  auto* contents = tab->GetContents();
  if (!contents || !contents->GetPrimaryMainFrame()->IsRenderFrameLive()) {
    return "not_loaded";
  }
  auto* frame = contents->GetPrimaryMainFrame();
  const auto& origin = frame->GetLastCommittedOrigin();
  if (origin.opaque() || !origin.GetURL().SchemeIsHTTPOrHTTPS())
    return "rejected";
  auto* profile = Profile::FromBrowserContext(contents->GetBrowserContext());
  auto* map = HostContentSettingsMapFactory::GetForProfile(profile);
  std::optional<PermissionSetting> value;
  if (setting != CONTENT_SETTING_DEFAULT) {
    if (std::holds_alternative<GeolocationSetting>(
            map->GetDefaultPermissionSetting(*type))) {
      auto option = content_settings::ToPermissionOption(setting);
      value = GeolocationSetting{option, option};
    } else {
      value = container_permissions::IsDeviceGuard(*type) &&
                      setting == CONTENT_SETTING_ALLOW
                  ? CONTENT_SETTING_ASK
                  : setting;
    }
  }
  if (!container_permissions::Write(map, frame, origin.GetURL(),
                                    origin.GetURL(), *type, value))
    map->SetPermissionSettingDefaultScope(origin.GetURL(), origin.GetURL(),
                                          *type, value);
  return {};
}

std::pair<std::string, std::string> SiteControlController::TogglePermission(
    std::string_view permission) {
  auto type = LookupPermissionType(permission);
  if (!type.has_value()) {
    return {"invalid_args", ""};
  }
  if (!IsOpen()) {
    return {"no_such_element", ""};
  }
  auto* active_tab = window_->GetTabStripModel()->GetActiveTab();
  auto* contents = active_tab ? active_tab->GetContents() : nullptr;
  const GURL url = contents ? contents->GetLastCommittedURL() : GURL();
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return {"no_such_element", ""};
  }
  auto current = UserSetting(contents->GetPrimaryMainFrame(), *type);
  if (current != CONTENT_SETTING_ALLOW && current != CONTENT_SETTING_BLOCK)
    return {"no_such_element", ""};
  const std::string next = current == CONTENT_SETTING_ALLOW ? "block" : "allow";
  if (auto error = SetPermission(active_tab, permission, next); !error.empty())
    return {error, ""};
  RefreshBubble();
  return {"", next};
}

}  // namespace open_desktop::site_control
