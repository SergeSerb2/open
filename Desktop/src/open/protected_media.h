#ifndef OPEN_PROTECTED_MEDIA_H_
#define OPEN_PROTECTED_MEDIA_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/values.h"

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

// Google Widevine as an opt-in. Open does not ship the module. After consent,
// Chromium's component updater gets Google's own signed module from Google.
// See docs/desktop/spec/protected-media.md.
namespace open_desktop::protected_media {

// Local state: the person wants the module in all profiles. The module belongs
// to the whole browser, so this is not a profile preference.
inline constexpr char kEnabledPref[] = "open.protected_media.enabled";
// Profile: {site origin: allowed}. A Container has its own entries.
inline constexpr char kSitesPref[] = "open.protected_media.sites";
// Shown before consent, when Open may not ask Google for the real size.
// Google's update service gave 20,423,379 bytes for version 4.10.3112.0 on
// macOS arm64 (2026-12-21).
inline constexpr int kDownloadMegabytes = 20;

// Whether this build can load the module without a restart.
bool IsSupported();

// Call once, after the component updater starts. Registers the module if the
// person turned it on. Otherwise removes files that a crash left behind.
void Start();

// The gate in content/. Key systems other than Widevine are always allowed.
bool IsAllowed(content::RenderFrameHost& frame, std::string_view key_system);
std::vector<std::string> GetPending(content::RenderFrameHost& frame);
void OnRequested(content::RenderFrameHost& frame, std::string_view key_system);

// The switch in Settings. Turning it on is the consent to download.
void SetEnabled(bool enabled);
void Retry();
// {supported, enabled, state: off|loading|downloading|ready|failed, progress,
// error}
base::DictValue ReadModule();
base::CallbackListSubscription ObserveModule(base::RepeatingClosure changed);

// The row in Site Control. No value: the page did not ask for Widevine and the
// person made no choice for the site.
std::optional<bool> ReadSite(content::WebContents* contents);
// Allows or blocks the site. Shows the prompt if the module is not ready.
void SetSite(content::WebContents* contents, bool allow);

// The prompt of the page, for automation. `button` is "accept" or "cancel".
base::DictValue ReadPrompt(content::WebContents* contents);
bool RespondToPrompt(content::WebContents* contents, std::string_view button);

}  // namespace open_desktop::protected_media

#endif  // OPEN_PROTECTED_MEDIA_H_
