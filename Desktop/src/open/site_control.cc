// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/browser-toolbar/ZenBrowserToolbar.sys.mjs (commit a9b6d24f)
//   src/zen/boosts/ZenSelectorComponent.sys.mjs (commit a9b6d24f)
//   src/zen/urlbar/ZenSiteDataPanel.sys.mjs (commit a9b6d24f)

#include "open/site_control.h"

#include "open/adblock/service.h"
#include "open/adblock/tab_helper.h"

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
#include "base/scoped_observation.h"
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
#include "chrome/browser/ui/views/extensions/extensions_container_views.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/security_state/content/content_utils.h"
#include "components/security_state/core/security_state.h"
#include "components/tabs/public/tab_interface.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_capability_type.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_util.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "open/boosts.h"
#include "open/chrome_views.h"
#include "open/container_cookies.h"
#include "open/container_permissions.h"
#include "open/protected_media.h"
#include "open/floating_view.h"
#include "open/overlays.h"
#include "open/panels.h"
#include "open/tab_data.h"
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

bool OffersDeveloperMode(Profile* profile, content::WebContents* contents) {
  auto* tab = tabs::TabInterface::MaybeGetFromContents(contents);
  auto* win = tab ? tab->GetBrowserWindowInterface() : nullptr;
  auto* spaces = win ? WindowSpaces::MaybeFrom(win) : nullptr;
  if (spaces && spaces->little())
    return false;
  const auto& url = contents->GetLastCommittedURL();
  return url.SchemeIsHTTPOrHTTPS() &&
         DevToolsWindow::AllowDevToolsFor(profile, contents) &&
         (Local(url) ||
          profile->GetPrefs()->GetBoolean("open.developer_mode_unlocked"));
}

bool Protect(Profile* profile,
             content::StoragePartition* partition,
             const GURL& url) {
  auto cookies = CookieSettingsFactory::GetForProfile(profile);
  const auto& path = partition->GetPath();
  if (!container_cookies::IsContainer(path))
    return !cookies->IsThirdPartyAccessAllowed(url, nullptr);
  const auto* sites = container_cookies::Exceptions(profile->GetPrefs(), path);
  auto pattern = ContentSettingsPattern::FromURLToSchemefulSitePattern(url);
  return cookies->ShouldBlockThirdPartyCookies() &&
         (!sites || !sites->contains(pattern.ToString()));
}

void SetProtection(Profile* profile,
                   content::StoragePartition* partition,
                   const GURL& url,
                   bool enable) {
  const auto& path = partition->GetPath();
  if (!container_cookies::IsContainer(path)) {
    auto cookies = CookieSettingsFactory::GetForProfile(profile);
    if (enable)
      cookies->ResetThirdPartyCookieSetting(url);
    else
      cookies->SetCookieSettingForUserBypass(url);
    return;
  }
  auto pattern = ContentSettingsPattern::FromURLToSchemefulSitePattern(url);
  {
    ScopedDictPrefUpdate update(profile->GetPrefs(), container_cookies::kPref);
    auto* sites = update->EnsureDict(path.BaseName().AsUTF8Unsafe());
    if (enable)
      sites->Remove(pattern.ToString());
    else
      sites->Set(pattern.ToString(), true);
  }
  HostContentSettingsMapFactory::GetForProfile(profile)
      ->OnContentSettingChanged(
          ContentSettingsPattern::Wildcard(), pattern,
          ContentSettingsTypeSet(ContentSettingsType::COOKIES));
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

bool DeveloperMode(Profile* profile, content::WebContents* contents) {
  const auto& url = contents->GetLastCommittedURL();
  return OffersDeveloperMode(profile, contents) &&
         profile->GetPrefs()
             ->GetDict("open.developer_mode")
             .FindBool(url.DeprecatedGetOriginAsURL().spec())
             .value_or(Local(url));
}

DEFINE_USER_DATA(SiteControlController);

using SiteBase = FloatingPage<mojom::SiteHandler, mojom::SitePage>;

class SiteView : public SiteBase,
                 public webrtc::MediaCaptureIndicator::Observer {
  METADATA_HEADER(SiteView, FloatingView)
 public:
  explicit SiteView(BrowserView* owner) : SiteBase(owner) {
    if (Page()) {
      count_ = adblock::TabHelper::GetOrCreate(Page())->ObserveCount(
          base::BindRepeating(&SiteView::Update, weak_factory_.GetWeakPtr()));
    }
    // Settings or another window can turn a switch while this is open.
    adblock_.Init(window()->GetProfile()->GetPrefs());
    for (const auto* pref : {adblock::kEnabled, adblock::kExceptions}) {
      adblock_.Add(pref, base::BindRepeating(&SiteView::Update,
                                             weak_factory_.GetWeakPtr()));
    }
    media_.Observe(MediaCaptureDevicesDispatcher::GetInstance()
                       ->GetMediaStreamCaptureIndicator()
                       .get());
    auto* button = owner->GetLocationBarView()->GetViewByID(kSiteButtonId);
    if (button && button->IsDrawn())
      invoked_at_ = AnchorBounds(owner);
  }
  ~SiteView() override { ClearPreview(); }

  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    ClearPreview();
    SiteBase::PrimaryMainFrameRenderProcessGone(status);
  }

  void Observe(mojo::PendingRemote<mojom::SitePage> page) override {
    // A new document has no editor yet, and waits for its first state.
    editor_live_ = false;
    SiteBase::Observe(std::move(page));
  }

  void OnIsCapturingVideoChanged(content::WebContents* page, bool) override {
    CaptureChanged(page);
  }
  void OnIsCapturingAudioChanged(content::WebContents* page, bool) override {
    CaptureChanged(page);
  }
  void OnIsCapturingTabChanged(content::WebContents* page, bool) override {
    CaptureChanged(page);
  }
  void OnIsCapturingDisplayChanged(content::WebContents* page, bool) override {
    CaptureChanged(page);
  }
  void OnIsCapturingWindowChanged(content::WebContents* page, bool) override {
    CaptureChanged(page);
  }
  void CaptureChanged(content::WebContents* page) {
    if (Page() == page)
      Update();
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
  void OpenEditorFor(const std::string& id) {
    editing_ = true;
    editor_live_ = false;
    id_ = id;
    Update();
  }
  void ReadAnchor(base::OnceCallback<void(std::string)> reply) {
    if (!anchor_.empty() && !concealed())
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
    AnswerAnchor();
  }
  void OnRevealed() override { AnswerAnchor(); }
  // A reader can click next, and a concealed surface takes no clicks.
  void AnswerAnchor() {
    if (concealed() || anchor_.empty())
      return;
    for (auto& read : std::exchange(waiting_, {}))
      std::move(read).Run(anchor_);
  }
  void Update() override {
    if (!page_ || !Page() || editor_live_)
      return;

    editor_live_ = editing_;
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
    if (editing_)
      return std::move(callback).Run(false);
    editing_ = CanBoost() && (id.empty() || Activate(id, true));
    editor_live_ = editing_;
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

  void Reject(std::string_view reason) {
    LOG(ERROR) << "Site Control rejected action: " << reason;
    ShowToast(owner(), "site-error", "This action is unavailable", "");
  }

  void Action(const std::string& action, const std::string& id) override {
    if (!Page() || editing_ != (action == "copy-boost" || action == "delete" ||
                                action == "inspector"))
      return Reject(action);
    auto* browser = window();
    auto* profile = browser->GetProfile();
    const GURL url = Page()->GetLastCommittedURL();
    if (action == "copy-boost" && !id_.empty() && CanBoost()) {
      ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
      writer.WriteText(base::UTF8ToUTF16(id));
      ShowToast(owner(), "copy-boost", "Boost copied", "");
      return;
    }
    if (action == "adblock") {
      auto* service = adblock::Service::Get(profile);
      if (!service || !service->IsEnabled() || !url.SchemeIsHTTPOrHTTPS() ||
          id != Domain())
        return Reject(action);
      auto* contents = Page();
      const bool enable = service->IsExcludedOnUi(id);
      Dismiss();
      service->SetSiteEnabled(contents, enable);
      return;
    }
    if (action == "permission") {
      auto result = SiteControlController::From(browser)->TogglePermission(id);
      if (!result.first.empty())
        Reject(result.first);
      return;
    }
    if (action == "toggle") {
      if (!Activate(id, !IsActive(profile, Domain(), id)))
        return Reject(action);
      Update();
      return;
    }
    if (action == "delete" && CanBoost() &&
        boosts::Remove(profile, Domain(), id_)) {
      boosts::ApplyToProfileTabs(profile, Domain());
      return Dismiss();
    }
    if (action == "extension") {
      auto* container = ExtensionsContainer::From(*browser);
      auto* model = container ? container->GetActionForId(id) : nullptr;
      if (!model || !model->IsEnabled(Page()))
        return Reject(action);
      Dismiss();
      model->ExecuteUserAction(
          ToolbarActionViewModel::InvocationSource::kToolbarButton);
      return;
    }
    if (action == "extension-menu") {
      auto* provider = owner()->toolbar_button_provider();
      auto* container_views =
          provider ? provider->GetExtensionsContainerViews() : nullptr;
      auto* container = ExtensionsContainer::From(*browser);
      if (!container_views || !container || !container->GetActionForId(id))
        return Reject(action);
      const std::string ext_id = id;
      Dismiss();
      container_views->ShowContextMenuAsFallback(ext_id);
      return;
    }
    if (action == "share" && url.SchemeIsHTTPOrHTTPS()) {
#if BUILDFLAG(IS_MAC)
      auto* view = Page()->GetRenderWidgetHostView();
      if (!view)
        return Reject("missing share target");
      view->ShowSharePicker("", "", url, {}, base::DoNothing());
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
    if (action == "inspector") {
      if (!chrome::ExecuteCommand(browser, IDC_DEV_TOOLS_INSPECT))
        Reject(action);
      return;
    }
    if (action != "security" && action != "bookmark" &&
        action != "screenshot" && action != "manage" && action != "store" &&
        action != "cookies" &&
        !(action == "settings" && url.SchemeIsHTTPOrHTTPS()) &&
        !(action == "reader" && reader_ &&
          chrome::IsCommandEnabled(browser, IDC_SHOW_READING_MODE)))
      return Reject(action);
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
    else if (action == "manage" || action == "store" || action == "cookies" ||
             action == "settings") {
      const GURL dest(
          action == "manage"    ? "chrome://extensions/"
          : action == "cookies" ? "chrome://settings/cookies"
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
    callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback),
                                                           std::nullopt);
    auto* view = Page() ? Page()->GetRenderWidgetHostView() : nullptr;
    if (!view || !Page()->GetPrimaryMainFrame()->IsRenderFrameLive() ||
        !editing_ || !CanBoost() || window()->GetProfile()->IsOffTheRecord())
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
    callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback),
                                                           std::nullopt);
    if (!Page() || !Page()->GetPrimaryMainFrame()->IsRenderFrameLive() ||
        !editing_ || !CanBoost() || level > 7 || !std::isfinite(x) ||
        !std::isfinite(y))
      return std::move(callback).Run(std::nullopt);
    auto* view = owner()->GetActiveContentsWebView();
    const auto bounds =
        views::View::ConvertRectToTarget(view, owner(), view->GetLocalBounds());
    // Hit-test in the document's CSS coordinates, including page zoom. Only
    // geometry and a selector cross back to the privileged editor.
    std::string script =
        base::StringPrintf(R"JS((() => {
      if (!innerWidth) return null;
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
        if (selector.length > 4096) return null;
        if (document.querySelectorAll(selector).length===1) break;
      }
      if (level%%2 && node.parentElement===document.body) selector = 'body > '+selector;
      if (new TextEncoder().encode(selector).length > 4096) return null;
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
  void ClearPreview() {
    auto* frame = preview_.AsRenderFrameHostIfValid();
    preview_ = {};
    if (frame && frame->IsActive() && frame->IsRenderFrameLive())
      frame->ExecuteJavaScriptInIsolatedWorld(
          u"globalThis.clearZapPreview?.()", base::NullCallback(),
          ISOLATED_WORLD_ID_OPEN_BOOST_PICKER);
  }

  void Preview(const std::string& selector, bool visible) override {
    ClearPreview();
    if (!visible || !editing_ || !Page() || !CanBoost() ||
        !boosts::IsSafeSharedSelector(selector))
      return;
    auto* frame = Page()->GetPrimaryMainFrame();
    if (!frame->IsRenderFrameLive())
      return;
    preview_ = frame->GetWeakDocumentPtr();
    // pagehide also runs when the document enters the back/forward cache.
    frame->ExecuteJavaScriptInIsolatedWorld(
        base::UTF8ToUTF16("(() => {const nodes = document.querySelectorAll(" +
                          base::GetQuotedJSONString(selector) + R"JS();
          const clear = () => {
            nodes.forEach(e => e.removeAttribute('open-zap-unhide'));
            removeEventListener('pagehide', clear);
            delete globalThis.clearZapPreview;
          };
          globalThis.clearZapPreview = clear;
          addEventListener('pagehide', clear);
          nodes.forEach(e => e.setAttribute('open-zap-unhide', ''));
        })())JS"),
        base::NullCallback(), ISOLATED_WORLD_ID_OPEN_BOOST_PICKER);
  }

  base::CallbackListSubscription count_;
  PrefChangeRegistrar adblock_;
  content::WeakDocumentPtr preview_;
  base::ScopedObservation<webrtc::MediaCaptureIndicator,
                          webrtc::MediaCaptureIndicator::Observer>
      media_{this};
  bool editor_live_ = false;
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
  auto* panels = GetPanels(window_);
  if (!panels)
    return false;
  panels->Dismiss();
  PinPopover(owner, PopoverOwner::kSiteControl, true);
  auto panel = std::make_unique<SiteView>(owner);
  view_.SetView(panel.get());
  ShowSiteOverlay(owner, std::move(panel));
  surface()->Load(GURL("chrome://open-sidebar/overlays/site/site.html"));
  surface()->RequestFocus();
  surface()->CheckReader();
  return true;
}

bool SiteControlController::OpenBoostEditor(const std::string& id) {
  if (!Open())
    return false;
  surface()->OpenEditorFor(id);
  return true;
}

void SiteControlController::OutsidePress(gfx::Point point) {
  if (IsOpen() && !editing() && !surface()->HitTestPoint(point) &&
      !surface()->button().Contains(point) &&
      !IsPaneSiteButton(surface()->owner(), point))
    Close();
}

bool SiteControlController::Close() {
  if (auto* panel = surface()) {
    PinPopover(panel->owner(), PopoverOwner::kSiteControl, false);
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
      if (profile->IsOffTheRecord() &&
          !extensions::util::IsIncognitoEnabled(extension->id(), profile)) {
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
            .Set("state",
                 Protect(profile,
                         contents->GetPrimaryMainFrame()->GetStoragePartition(),
                         url)
                     ? "allow"
                     : "block"));
    if (auto media = protected_media::ReadSite(contents))
      permissions.Append(base::DictValue()
                             .Set("id", "protected-media")
                             .Set("state", *media ? "allow" : "block"));
    if (OffersDeveloperMode(profile, contents))
      permissions.Append(base::DictValue()
                             .Set("id", "developer-mode")
                             .Set("state", DeveloperMode(profile, contents)
                                               ? "allow"
                                               : "block"));
  }

  auto* blocker = adblock::Service::Get(profile);
  auto* counts = adblock::TabHelper::FromWebContents(contents);
  const bool blocks = blocker && blocker->BlocksOn(url);
  auto* bookmarks = BookmarkModelFactory::GetForBrowserContext(profile);
  return base::DictValue()
      .Set("adblock_available", http_or_https && blocker && blocker->IsEnabled())
      .Set("adblock", blocks)
      .Set("adblock_reload",
           http_or_https && blocks != (counts && counts->started_blocking()))
      .Set("blocked_count", counts ? counts->total_count() : 0)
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
      .Set("blocks_third_party_cookies",
           CookieSettingsFactory::GetForProfile(profile)
               ->ShouldBlockThirdPartyCookies())
      .Set("permissions", std::move(permissions));
}

std::string SiteControlController::SetPermission(tabs::TabInterface* tab,
                                                 std::string_view permission,
                                                 std::string_view state) {
  if (permission == "protected-media") {
    if (state != "allow" && state != "block")
      return "invalid_args";
    if (!tab->GetContents() || !protected_media::IsSupported())
      return "rejected";
    protected_media::SetSite(tab->GetContents(), state == "allow");
    return {};
  }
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
  if (!IsOpen() || editing()) {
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
    auto* partition = contents->GetPrimaryMainFrame()->GetStoragePartition();
    bool enable = !Protect(profile, partition, url);
    SetProtection(profile, partition, url, enable);
    if (Protect(profile, partition, url) != enable)
      return {"rejected", ""};
    surface()->Update();
    return {"", enable ? "allow" : "block"};
  }
  if (permission == "protected-media") {
    const auto media = protected_media::ReadSite(contents);
    if (!media)
      return {"no_such_element", ""};
    if (*media) {
      protected_media::SetSite(contents, false);
      surface()->Update();
      return {"", "block"};
    }
    // The prompt needs the same place on screen.
    Close();
    protected_media::SetSite(contents, true);
    return {"", protected_media::ReadSite(contents) == true ? "allow" : "ask"};
  }
  if (permission == "developer-mode" &&
      OffersDeveloperMode(profile, contents)) {
    bool enable = !DeveloperMode(profile, contents);
    {
      ScopedDictPrefUpdate update(profile->GetPrefs(), "open.developer_mode");
      update->Set(url.DeprecatedGetOriginAsURL().spec(), enable);
    }
    surface()->Update();
    return {"", enable ? "allow" : "block"};
  }
  if (permission == "screen" && InUse(contents, permission)) {
    MediaCaptureDevicesDispatcher::GetInstance()
        ->GetMediaStreamCaptureIndicator()
        ->StopMediaCapturing(contents,
                             MediaStreamCaptureIndicator::kDisplayMedia);
    return {"", InUse(contents, "screen") ? "allow" : "block"};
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
  // Changing the device grant notifies its permission subscribers.
  // Stopping kUserMedia here would also stop the other device.
  surface()->Update();
  return {"", next};
}

}  // namespace open_desktop::site_control
