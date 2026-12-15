// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/urlbar/ZenSiteDataPanel.sys.mjs (commit a9b6d24f)

#include "open/site_control.h"

#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/base64.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/json/string_escape.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/escape.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/toolbar_action_view_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/security_state/content/content_utils.h"
#include "components/security_state/core/security_state.h"
#include "components/tabs/public/tab_interface.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_capability_type.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest.h"
#include "open/boosts.h"
#include "open/chrome_views.h"
#include "open/container_permissions.h"
#include "open/floating_view.h"
#include "open/overlays.h"
#include "open/panels.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/image/image.h"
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

gfx::Rect AnchorBounds(BrowserView* owner) {
  auto* bar = owner->GetLocationBarView();
  auto* button = bar->GetViewByID(kSiteButtonId);
  if (button && button->IsDrawn() && !button->size().IsEmpty())
    return views::View::ConvertRectToTarget(button, owner,
                                            button->GetLocalBounds());
  // Keyboard and app-menu opens need the trailing edge even before hover.
  const auto bounds =
      views::View::ConvertRectToTarget(bar, owner, bar->GetLocalBounds());
  return gfx::Rect(bounds.right() - 32, bounds.CenterPoint().y() - 13, 26, 26);
}

bool IsActive(Profile* profile,
              const std::string& domain,
              const std::string& id) {
  const auto state = boosts::GetState(profile, domain);
  const auto* active = state.FindString("active_id");
  return active && *active == id;
}

bool Local(const GURL& url) {
  return url.host() == "localhost" || url.host() == "127.0.0.1" ||
         url.host() == "[::1]";
}

bool DeveloperMode(Profile* profile, const GURL& url) {
  return profile->GetPrefs()
      ->GetDict("open.developer_mode")
      .FindBool(url.DeprecatedGetOriginAsURL().spec())
      .value_or(Local(url));
}

bool Protect(Profile* profile, const GURL& url) {
  return !CookieSettingsFactory::GetForProfile(profile)
              ->IsThirdPartyAccessAllowed(url, nullptr);
}

bool InUse(content::WebContents* page, std::string_view permission) {
  if (permission == "geo")
    return page->IsCapabilityActive(
        content::WebContentsCapabilityType::kGeolocation);
  auto media = MediaCaptureDevicesDispatcher::GetInstance()
                   ->GetMediaStreamCaptureIndicator();
  if (permission == "camera")
    return media->IsCapturingVideo(page);
  if (permission == "microphone")
    return media->IsCapturingAudio(page);
  return permission == "screen" &&
         (media->IsCapturingDisplay(page) || media->IsCapturingTab(page) ||
          media->IsCapturingWindow(page));
}
}  // namespace

DEFINE_USER_DATA(SiteControlController);

using SiteBase = FloatingPage<mojom::SiteHandler, mojom::SitePage>;

class SiteView : public SiteBase {
  METADATA_HEADER(SiteView, FloatingView)
 public:
  explicit SiteView(BrowserView* owner) : SiteBase(owner) {
    auto* button = owner->GetLocationBarView()->GetViewByID(kSiteButtonId);
    if (button && button->IsDrawn())
      invoked_at_ = AnchorBounds(owner);
  }
  gfx::Rect button() const {
    return invoked_at_ ? *invoked_at_ : AnchorBounds(owner());
  }
  void CheckReader() {
    read_anything::ReadAnythingEntryPointController::
        CheckIfShouldSuggestReadingMode(
            window(), base::BindOnce(&SiteView::ReaderAvailable,
                                     weak_factory_.GetWeakPtr()));
  }
  void ReaderAvailable(bool available) {
    if (available) {
      reader_ = true;
      if (!editing_)
        Update();
    }
  }
  bool editing() const { return editing_; }
  void ReadAnchor(base::OnceCallback<void(std::string)> reply) {
    if (!anchor_.empty())
      return std::move(reply).Run(anchor_);
    auto read = base::BindRepeating(
        [](base::OnceCallback<void(std::string)>& done, std::string anchor) {
          if (done)
            std::move(done).Run(std::move(anchor));
        },
        base::OwnedRef(std::move(reply)));
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, base::BindOnce(read, std::string()), base::Seconds(5));
    waiting_.push_back(std::move(read));
  }
  void SetSolidRects(std::vector<mojom::SolidRectPtr> rects) override {
    UpdateRects(rects);
    if (rects.empty() || editing_)
      return;
    auto& box = *rects.front();
    anchor_ = box.x + box.width / 2 < width() / 2 ? "bottomleft topleft"
                                                  : "bottomright topright";
    for (auto& read : std::exchange(waiting_, {}))
      std::move(read).Run(anchor_);
  }
  void Update() override {
    if (!page_)
      return;

    auto state = SiteControlController::From(window())->GetState();
    state.Set("reader", reader_ && chrome::IsCommandEnabled(
                                       window(), IDC_SHOW_READING_MODE));
    state.Set("editing", editing_);
    state.Set("editor_id", id_);
    page_->Update(mojom::SiteModel::New(
        button().x(), button().bottom(), GetFrameMode(owner()).right,
        BUILDFLAG(IS_MAC), Domain(), base::WriteJson(state).value(),
        base::WriteJson(boosts::EditorDefaults()).value()));
  }
  void Dismiss() override { SiteControlController::From(window())->Close(); }

 private:
  content::WebContents* Page() const {
    return window()->GetTabStripModel()->GetActiveWebContents();
  }
  std::string Domain() const {
    return std::string(Page()->GetLastCommittedURL().host());
  }
  bool CanBoost() const {
    return Page()->GetLastCommittedURL().SchemeIsHTTPOrHTTPS() &&
           boosts::IsEnabled(window()->GetProfile());
  }
  bool Activate(const std::string& id, bool active) {
    if (!CanBoost() || id.empty())
      return false;
    boosts::UpdateParams params;
    params.id = id;
    params.domain = Domain();
    params.active = active;
    if (!boosts::Update(window()->GetProfile(), params))
      return false;
    boosts::ApplyToProfileTabs(window()->GetProfile(), Domain());
    return true;
  }
  void Edit(const std::string& id, EditCallback callback) override {
    editing_ = CanBoost() && (id.empty() || Activate(id, true));
    if (editing_)
      id_ = id;
    std::move(callback).Run(editing_);
  }
  void Save(const std::string& style,
            bool shared,
            SaveCallback callback) override {
    auto dict = base::JSONReader::ReadDict(style, base::JSON_PARSE_RFC);
    boosts::StyleChanges changes;
    if (!editing_ || !CanBoost() || !dict ||
        !boosts::ReadStyleChanges(*dict, changes))
      return std::move(callback).Run(std::nullopt);
    const auto* name = dict->FindString("name");
    if (!name || name->empty() || name->size() > 256)
      return std::move(callback).Run(std::nullopt);
    if (shared) {
      const auto* domain = dict->FindString("domain");
      if (!domain || *domain != Domain() || !changes.custom_css ||
          !changes.zap_selectors)
        return std::move(callback).Run(std::nullopt);
      auto imported = boosts::ImportShared(*domain, *changes.custom_css,
                                           *changes.zap_selectors);
      if (!imported)
        return std::move(callback).Run(std::nullopt);
      changes.custom_css = std::move(imported->sanitized_css);
      changes.zap_selectors = std::move(imported->zap_selectors);
    }
    auto* profile = window()->GetProfile();
    if (id_.empty() || shared) {
      boosts::CreateParams params;
      static_cast<boosts::StyleChanges&>(params) = std::move(changes);
      params.domain = Domain();
      params.name = *name;
      id_ = boosts::Create(profile, params).id;
    } else {
      boosts::UpdateParams params;
      static_cast<boosts::StyleChanges&>(params) = std::move(changes);
      params.id = id_;
      params.domain = Domain();
      params.name = *name;
      params.active = true;
      if (!boosts::Update(profile, params))
        return std::move(callback).Run(std::nullopt);
    }
    boosts::ApplyToProfileTabs(profile, Domain());
    auto state = boosts::GetState(profile, Domain());
    for (const auto& value : *state.FindList("boosts")) {
      if (*value.GetDict().FindString("id") == id_)
        return std::move(callback).Run(base::WriteJson(value));
    }
    std::move(callback).Run(std::nullopt);
  }

  void Action(const std::string& action, const std::string& id) override {
    auto* browser = window();
    auto* profile = browser->GetProfile();
    const GURL url = Page()->GetLastCommittedURL();
    if (action == "copy-boost" && editing_ && CanBoost()) {
      ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
      writer.WriteText(base::UTF8ToUTF16(id));
      ShowToast(owner(), "copy-boost", "Boost copied", "");
      return;
    }
    if (action == "permission") {
      SiteControlController::From(browser)->TogglePermission(id);
      return;
    }
    if (action == "toggle") {
      if (Activate(id, !IsActive(profile, Domain(), id)))
        Update();
      return;
    }
    if (action == "delete" && editing_ && CanBoost() &&
        boosts::Remove(profile, Domain(), id_)) {
      boosts::ApplyToProfileTabs(profile, Domain());
      return Dismiss();
    }
    if (action == "extension") {
      auto* container = ExtensionsContainer::From(*browser);
      auto* model = container ? container->GetActionForId(id) : nullptr;
      if (model && model->IsEnabled(Page())) {
        Dismiss();
        model->ExecuteUserAction(
            ToolbarActionViewModel::InvocationSource::kToolbarButton);
      }
      return;
    }
    if (action == "share" && url.SchemeIsHTTPOrHTTPS()) {
#if BUILDFLAG(IS_MAC)
      Page()->GetRenderWidgetHostView()->ShowSharePicker("", "", url, {},
                                                         base::DoNothing());
#else
      ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
      writer.WriteText(base::UTF8ToUTF16(url.spec()));
      ShowToast(owner(), "copy-url", "Current URL Copied!", "");
      Dismiss();
#endif
      return;
    }
    if (action == "clear" && url.SchemeIsHTTPOrHTTPS()) {
      Page()->GetPrimaryMainFrame()->GetStoragePartition()->ClearDataForOrigin(
          content::StoragePartition::REMOVE_DATA_MASK_ALL,
          url.DeprecatedGetOriginAsURL(), base::DoNothing());
      return Dismiss();
    }
    if (action == "inspector" && editing_) {
      chrome::ExecuteCommand(browser, IDC_DEV_TOOLS_INSPECT);
      return;
    }
    auto* location = owner()->GetLocationBarView();
    Dismiss();
    if (action == "security")
      location->ShowPageInfoDialog();
    else if (action == "bookmark")
      chrome::BookmarkCurrentTab(browser);
    else if (action == "screenshot")
      chrome::ScreenshotCapture(browser);
    else if (action == "reader")
      chrome::ExecuteCommand(browser, IDC_SHOW_READING_MODE);
    else if (action == "manage" || action == "store" || action == "settings") {
      const GURL dest(
          action == "manage" ? "chrome://extensions/"
          : action == "store"
              ? "https://chromewebstore.google.com/"
              : "chrome://settings/content/siteDetails?site=" +
                    base::EscapeQueryParamValue(
                        url.DeprecatedGetOriginAsURL().spec(), true));
      NavigateParams params(browser, dest, ui::PAGE_TRANSITION_LINK);
      params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
      Navigate(&params);
    }
  }

  void Capture(CaptureCallback callback) override {
    auto* view = Page()->GetRenderWidgetHostView();
    if (!editing_ || !CanBoost() || window()->GetProfile()->IsOffTheRecord() ||
        !view)
      return std::move(callback).Run(std::nullopt);
    view->CopyFromSurface({}, {}, base::Seconds(2),
                          base::BindOnce(
                              [](CaptureCallback done,
                                 const content::CopyFromSurfaceResult& result) {
                                if (!result.has_value())
                                  return std::move(done).Run(std::nullopt);
                                auto bytes =
                                    gfx::JPEGCodec::Encode(result->bitmap, 85);
                                if (!bytes)
                                  return std::move(done).Run(std::nullopt);
                                std::move(done).Run("data:image/jpeg;base64," +
                                                    base::Base64Encode(*bytes));
                              },
                              std::move(callback)));
  }

  void Pick(float x, float y, uint32_t level, PickCallback callback) override {
    if (!editing_ || !CanBoost() || level > 7 || !std::isfinite(x) ||
        !std::isfinite(y))
      return std::move(callback).Run(std::nullopt);
    auto* view = owner()->GetActiveContentsWebView();
    const auto bounds =
        views::View::ConvertRectToTarget(view, owner(), view->GetLocalBounds());
    // Hit-test in the document's CSS coordinates, including page zoom. Only
    // geometry and a selector cross back to the privileged editor.
    std::string script =
        base::StringPrintf(R"JS((() => {
      const scale = %d / innerWidth;
      let node = document.elementFromPoint((%f - %d)/scale,(%f - %d)/scale);
      if (!node || !document.body?.contains(node) || node === document.body) return null;
      const level = %u;
      for (let n=0; n<Math.floor(level/2) && node.parentElement!==document.body; ++n)
        node = node.parentElement;
      let selector = '';
      for (let el=node; el && el!==document.body; el=el.parentElement) {
        let part = el.localName;
        if (el===node && level%%2) {
          const cls = Array.from(el.classList).find(c=>CSS.escape(c)===c);
          if (cls) part += '.' + cls;
        } else if (el.id && CSS.escape(el.id) === el.id) {
          part = '#' + el.id;
        } else {
          part += ':nth-child('+(Array.prototype.indexOf.call(el.parentElement.children,el)+1)+')';
        }
        selector = part + (selector ? ' > '+selector : '');
        if (document.querySelectorAll(selector).length===1) break;
      }
      if (level%%2 && node.parentElement===document.body) selector = 'body > '+selector;
      const rects = Array.from(document.querySelectorAll(selector)).slice(0,100).map(el=>{
        const r=el.getBoundingClientRect();
        return [r.left*scale+%d,r.top*scale+%d,r.width*scale,r.height*scale];
      });
      return JSON.stringify({selector,rects});
    })())JS",
                           bounds.width(), x, bounds.x(), y, bounds.y(), level,
                           bounds.x(), bounds.y());
    Page()->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
        base::UTF8ToUTF16(script),
        base::BindOnce(
            [](PickCallback done, base::Value result) {
              if (result.is_string())
                return std::move(done).Run(result.GetString());
              std::move(done).Run(std::nullopt);
            },
            std::move(callback)),
        ISOLATED_WORLD_ID_OPEN_BOOST_PICKER);
  }
  void Preview(const std::string& selector, bool visible) override {
    if (!editing_ || !CanBoost() || !boosts::IsSafeSharedSelector(selector))
      return;
    Page()->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
        base::UTF8ToUTF16("document.querySelectorAll(" +
                          base::GetQuotedJSONString(selector) +
                          ").forEach(e=>e.toggleAttribute('open-zap-unhide'," +
                          (visible ? "true" : "false") + "))"),
        base::NullCallback(), ISOLATED_WORLD_ID_OPEN_BOOST_PICKER);
  }

  std::vector<base::OnceCallback<void(std::string)>> waiting_;
  // Snapshot the actual button at invocation. Hover controls can collapse
  // while the renderer loads, before the initial model is requested.
  std::optional<gfx::Rect> invoked_at_;
  bool reader_ = false;
  std::string anchor_;
  bool editing_ = false;
  std::string id_;
  base::WeakPtrFactory<SiteView> weak_factory_{this};
};

BEGIN_METADATA(SiteView)
END_METADATA

SiteControlController::SiteControlController(BrowserWindowInterface* window)
    : window_(window), registration_(window->GetUnownedUserDataHost(), *this) {}

SiteControlController::~SiteControlController() {
  Close();
}

SiteControlController* SiteControlController::From(
    BrowserWindowInterface* window) {
  return window ? Get(window->GetUnownedUserDataHost()) : nullptr;
}

SiteView* SiteControlController::surface() const {
  return static_cast<SiteView*>(view_.view());
}

views::WebView* SiteControlController::overlay() const {
  return surface();
}

bool SiteControlController::IsOpen() const {
  return surface() != nullptr;
}

bool SiteControlController::editing() const {
  return surface() && surface()->editing();
}

void SiteControlController::ReadAnchor(
    base::OnceCallback<void(std::string)> reply) {
  surface()->ReadAnchor(std::move(reply));
}

bool SiteControlController::Open() {
  if (IsOpen() && !editing()) {
    surface()->Update();
    return true;
  }
  Close();
  auto* owner = BrowserView::GetBrowserViewForBrowser(window_);
  if (!owner || !window_->GetTabStripModel()->GetActiveWebContents())
    return false;
  GetPanels(window_)->Dismiss();
  PinPopover(owner, true);
  auto panel = std::make_unique<SiteView>(owner);
  view_.SetView(panel.get());
  ShowSiteOverlay(owner, std::move(panel));
  surface()->Load(GURL("chrome://open-sidebar/overlays/site/site.html"));
  surface()->RequestFocus();
  surface()->CheckReader();
  return true;
}

void SiteControlController::OutsidePress(gfx::Point point) {
  if (IsOpen() && !editing() && !surface()->HitTestPoint(point) &&
      !surface()->button().Contains(point))
    Close();
}

bool SiteControlController::Close() {
  if (auto* panel = surface()) {
    PinPopover(panel->owner(), false);
    auto removed = panel->parent()->RemoveChildViewT(panel);
  }
  return false;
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
      auto* container = ExtensionsContainer::From(*window_);
      auto* action =
          container ? container->GetActionForId(extension->id()) : nullptr;
      std::string icon;
      if (action) {
        auto image = action->GetIcon(contents, gfx::Size(16, 16));
        if (!image.IsEmpty()) {
          auto bytes = image.GetImage().As1xPNGBytes();
          icon =
              "data:image/png;base64," + base::Base64Encode(base::span(*bytes));
        }
      }
      addons.Append(base::DictValue()
                        .Set("id", extension->id())
                        .Set("icon", icon)
                        .Set("enabled", action && action->IsEnabled(contents))
                        .Set("name", extension->name()));
    }
  }

  base::ListValue sharing;
  base::ListValue permissions;
  if (http_or_https) {
    for (const auto& entry : PermissionMap()) {
      auto setting = UserSetting(contents->GetPrimaryMainFrame(), entry.type);
      if (InUse(contents, entry.id)) {
        sharing.Append(entry.id);
        if (!setting)
          setting = CONTENT_SETTING_ALLOW;
      }
      if (setting == CONTENT_SETTING_ALLOW ||
          setting == CONTENT_SETTING_BLOCK) {
        permissions.Append(base::DictValue()
                               .Set("id", entry.id)
                               .Set("state", setting == CONTENT_SETTING_ALLOW
                                                 ? "allow"
                                                 : "block"));
      }
    }
    if (InUse(contents, "screen")) {
      sharing.Append("screen");
      permissions.Append(
          base::DictValue().Set("id", "screen").Set("state", "allow"));
    }
    permissions.Append(
        base::DictValue()
            .Set("id", "site-protection")
            .Set("state", Protect(profile, url) ? "allow" : "block"));
    if (Local(url))
      permissions.Append(
          base::DictValue()
              .Set("id", "developer-mode")
              .Set("state", DeveloperMode(profile, url) ? "allow" : "block"));
  }

  auto* bookmarks = BookmarkModelFactory::GetForBrowserContext(profile);
  return base::DictValue()
      .Set("open", IsOpen())
      .Set("sharing", std::move(sharing))
      .Set("bookmarked", bookmarks && bookmarks->IsBookmarked(url))
      .Set("internal", url.SchemeIs("chrome"))
      .Set("styles", boosts::GetState(profile, url.host()))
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
  if (!IsOpen()) {
    return {"no_such_element", ""};
  }
  auto* active_tab = window_->GetTabStripModel()->GetActiveTab();
  auto* contents = active_tab ? active_tab->GetContents() : nullptr;
  const GURL url = contents ? contents->GetLastCommittedURL() : GURL();
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return {"no_such_element", ""};
  }
  auto* profile = window_->GetProfile();
  if (permission == "site-protection") {
    bool enable = !Protect(profile, url);
    CookieSettingsFactory::GetForProfile(profile)->SetThirdPartyCookieSetting(
        url, enable ? CONTENT_SETTING_BLOCK : CONTENT_SETTING_ALLOW);
    surface()->Update();
    return {"", enable ? "allow" : "block"};
  }
  if (permission == "developer-mode" && Local(url)) {
    bool enable = !DeveloperMode(profile, url);
    {
      ScopedDictPrefUpdate update(profile->GetPrefs(), "open.developer_mode");
      update->Set(url.DeprecatedGetOriginAsURL().spec(), enable);
    }
    surface()->Update();
    const bool inspecting =
        DevToolsWindow::GetInstanceForInspectedWebContents(contents) != nullptr;
    if (enable != inspecting)
      chrome::ExecuteCommand(window_, IDC_DEV_TOOLS);
    return {"", enable ? "allow" : "block"};
  }
  if (permission == "screen" && InUse(contents, permission)) {
    MediaCaptureDevicesDispatcher::GetInstance()
        ->GetMediaStreamCaptureIndicator()
        ->StopMediaCapturing(contents,
                             MediaStreamCaptureIndicator::kDisplayMedia);
    surface()->Update();
    return {"", "block"};
  }
  auto type = LookupPermissionType(permission);
  if (!type)
    return {"invalid_args", ""};
  auto current = UserSetting(contents->GetPrimaryMainFrame(), *type);
  if (!current && InUse(contents, permission))
    current = CONTENT_SETTING_ALLOW;
  if (current != CONTENT_SETTING_ALLOW && current != CONTENT_SETTING_BLOCK)
    return {"no_such_element", ""};
  const std::string next = current == CONTENT_SETTING_ALLOW ? "block" : "allow";
  if (auto error = SetPermission(active_tab, permission, next); !error.empty())
    return {error, ""};
  if (next == "block" &&
      (permission == "camera" || permission == "microphone") &&
      InUse(contents, permission)) {
    MediaCaptureDevicesDispatcher::GetInstance()
        ->GetMediaStreamCaptureIndicator()
        ->StopMediaCapturing(contents, MediaStreamCaptureIndicator::kUserMedia);
  }
  surface()->Update();
  return {"", next};
}

}  // namespace open_desktop::site_control
