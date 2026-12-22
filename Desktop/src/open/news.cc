#include "open/news.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/json/json_reader.h"
#include "base/version.h"
#include "chrome/browser/browser_process.h"
#include "chrome/grit/open_desktop_resources.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "open/chromium_revision.h"
#include "ui/base/resource/resource_bundle.h"

#if DCHECK_IS_ON()
#include "base/command_line.h"
#endif

namespace open_desktop {
namespace {

base::Version VersionOf(const base::Value& release) {
  return base::Version(*release.GetDict().FindString("version"));
}

class Unread : public content::WebContentsObserver,
               public base::SupportsUserData::Data {
 public:
  explicit Unread(content::WebContents* page)
      : content::WebContentsObserver(page) {}
  bool pending() const { return pending_; }
  inline static int key;

 private:
  void OnVisibilityChanged(content::Visibility visibility) override {
    pending_ &= visibility == content::Visibility::HIDDEN;
  }

  bool pending_ = true;
};

}  // namespace

base::ListValue ReleaseNotes() {
  std::string text = ui::ResourceBundle::GetSharedInstance()
                         .LoadDataResourceString(
                             IDR_OPEN_DESKTOP_PAGES_RELEASES_JSON);
#if DCHECK_IS_ON()
  // Only a test build has this. A test brings its own notes, so no test entry
  // can be in the file of a release.
  auto* command = base::CommandLine::ForCurrentProcess();
  if (command->HasSwitch("open-test-releases"))
    text = command->GetSwitchValueUTF8("open-test-releases");
#endif
  auto content = base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  auto releases = std::move(*content->FindList("releases"));
  const base::Version current(kOpenDesktopVersion);
  releases.EraseIf([&](const base::Value& release) {
    return VersionOf(release) > current;
  });
  return releases;
}

void SkipNews() {
  auto* state = g_browser_process->local_state();
  const base::Version seen(state->GetString(kNewsVersionPref));
  // An older version can come back for a while. Its notes are no news again.
  if (seen.IsValid() && seen >= base::Version(kOpenDesktopVersion))
    return;
  state->SetString(kNewsVersionPref, kOpenDesktopVersion);
  state->CommitPendingWrite();
}

bool HasNews() {
  const base::Version current(kOpenDesktopVersion);
  const base::Version seen(
      g_browser_process->local_state()->GetString(kNewsVersionPref));
  if (seen.IsValid() && seen >= current)
    return false;
  const auto releases = ReleaseNotes();
  return std::ranges::any_of(releases, [&](const base::Value& release) {
    const auto version = VersionOf(release);
    // A version before this page left no record. Then only the notes of the
    // current version are surely new.
    return *release.GetDict().FindString("kind") == "feature" &&
           (seen.IsValid() ? version > seen : version == current);
  });
}

void MarkUnread(content::WebContents* page) {
  page->SetUserData(&Unread::key, std::make_unique<Unread>(page));
}

bool IsUnread(content::WebContents* page) {
  const auto* mark = static_cast<Unread*>(page->GetUserData(&Unread::key));
  return mark && mark->pending();
}

}  // namespace open_desktop
