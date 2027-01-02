#include "open/protected_media.h"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/common/chrome_paths.h"
#include "components/component_updater/component_updater_service.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/tabs/public/tab_interface.h"
#include "components/update_client/crx_update_item.h"
#include "components/update_client/persisted_data.h"
#include "components/update_client/update_client_errors.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/cdm_registry.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "net/base/network_change_notifier.h"
#include "open/chrome_views.h"
#include "open/overlays.h"
#include "third_party/widevine/cdm/buildflags.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/progress_bar.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/style/typography.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"
#include "url/origin.h"

// Linux loads the module before its sandbox starts, so it needs a restart.
#define OPEN_PROTECTED_MEDIA              \
  (BUILDFLAG(ENABLE_WIDEVINE_CDM_COMPONENT) && \
   (BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)))

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

#if OPEN_PROTECTED_MEDIA
#include "chrome/browser/component_updater/widevine_cdm_component_installer.h"
#endif

namespace open_desktop::protected_media {
namespace {

constexpr char kWidevine[] = "com.widevine.alpha";

bool IsWidevine(std::string_view key_system) {
  return key_system == kWidevine ||
         key_system.starts_with("com.widevine.alpha.");
}

enum class Module {
  kOff,
  kLoading,      // Startup: looking for the installed module.
  kDownloading,  // Also covers the update check before the download.
  kReady,
  kFailed,
};

// The browser-wide module: one registration with the component updater.
class Service : public component_updater::ComponentUpdateService::Observer {
 public:
  static Service& Get() {
    static base::NoDestructor<Service> service;
    return *service;
  }

  bool started() const { return started_; }
  Module module() const { return module_; }
  int progress() const { return progress_; }
  const std::string& error() const { return error_; }
  bool enabled() const {
    return g_browser_process->local_state()->GetBoolean(kEnabledPref);
  }
  bool wanted() const { return enabled() || !private_users_.empty(); }
  // A private window's consent does not count for the other windows.
  bool ConsentFor(Profile* profile) const {
    return profile->IsOffTheRecord() ? wanted() : enabled();
  }

  base::CallbackListSubscription Observe(base::RepeatingClosure changed) {
    return changed_.Add(std::move(changed));
  }

  void Start() {
    started_ = true;
    Updater()->AddObserver(this);
    if (wanted()) {
      module_ = Module::kLoading;
      Reconcile();
    } else {
      // A crash or a private window can leave files behind.
      step_ = Step::kRemoving;
      DeleteFiles();
    }
  }

  void SetEnabled(bool enabled) {
    g_browser_process->local_state()->SetBoolean(kEnabledPref, enabled);
    Reconcile();
  }

  // A private window can use the module without turning it on for later.
  void AddPrivateUser(const void* user) {
    private_users_.insert(user);
    Reconcile();
  }
  void RemovePrivateUser(const void* user) {
    // At exit, the next start removes the files.
    if (private_users_.erase(user) && !g_browser_process->IsShuttingDown())
      Reconcile();
  }

  void Retry() {
    if (module_ == Module::kFailed && registered_ && step_ == Step::kIdle)
      Download();
  }

 private:
  // The updater registers and removes in the background. Only one step runs at
  // a time, and Reconcile() then applies the latest choice.
  enum class Step { kIdle, kRegistering, kRemoving };

  static component_updater::ComponentUpdateService* Updater() {
    return g_browser_process->component_updater();
  }

  void Set(Module module, std::string error = {}) {
    module_ = module;
    error_ = std::move(error);
    progress_ = -1;
    // Documents that wait for the module, or that may no longer use it.
    content::CdmRegistry::GetInstance()->RefreshKeySystemCapabilities();
    changed_.Notify();
  }

  void Reconcile() {
    if (!started_)
      return;
    if (!wanted() && module_ != Module::kOff)
      Set(Module::kOff);
    else if (wanted() && module_ == Module::kOff)
      Set(Module::kDownloading);
    else
      changed_.Notify();
#if OPEN_PROTECTED_MEDIA
    if (step_ != Step::kIdle || wanted() == registered_)
      return;
    if (wanted()) {
      step_ = Step::kRegistering;
      installed_ = false;
      component_updater::RegisterWidevineCdmComponent(
          Updater(),
          base::BindOnce(&Service::OnRegistered, base::Unretained(this)),
          base::BindRepeating(&Service::OnInstalled, base::Unretained(this)),
          base::BindRepeating(&Service::OnReady, base::Unretained(this)),
          base::BindOnce(&Service::OnReleased, base::Unretained(this)));
    } else {
      step_ = Step::kRemoving;
      component_updater::UnregisterWidevineCdmComponent(Updater());
    }
#endif
  }

  void OnRegistered() {
    registered_ = true;
    step_ = Step::kIdle;
    if (wanted() && !installed_)
      Download();
    Reconcile();
  }

  // Runs before OnRegistered() if the files are already there.
  void OnInstalled() { installed_ = true; }

  void OnReady(bool usable) {
    if (!wanted())
      return;
    if (usable)
      Set(Module::kReady);
    else
      Set(Module::kFailed, "Google’s module does not fit this version of Open.");
  }

  // The updater and its tasks no longer use the folder.
  void OnReleased() {
    if (step_ == Step::kRemoving)
      DeleteFiles();
  }

  void DeleteFiles() {
#if OPEN_PROTECTED_MEDIA
    base::FilePath folder;
    CHECK(base::PathService::Get(chrome::DIR_COMPONENT_UPDATED_WIDEVINE_CDM,
                                 &folder));
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE,
        {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
         base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
        base::BindOnce(
            [](base::FilePath dir) {
              return !base::PathExists(dir) ||
                     base::DeletePathRecursively(dir);
            },
            folder),
        base::BindOnce(&Service::OnFilesDeleted, base::Unretained(this)));
#else
    OnFilesDeleted(true);
#endif
  }

  void OnFilesDeleted(bool deleted) {
    LOG_IF(ERROR, !deleted) << "Cannot delete the Widevine folder";
#if OPEN_PROTECTED_MEDIA
    // The updater keeps the version and install date of a removed component.
    // Check read-only first so ScopedDictPrefUpdate does not dirty Local State
    // on startups where Widevine was never installed.
    PrefService* local_state = g_browser_process->local_state();
    const base::DictValue* persisted_apps =
        local_state->GetDict(update_client::kPersistedDataPreference)
            .FindDict("apps");
    if (persisted_apps &&
        persisted_apps->contains(component_updater::kWidevineComponentId)) {
      ScopedDictPrefUpdate update(local_state,
                                  update_client::kPersistedDataPreference);
      if (auto* apps = update->FindDict("apps"))
        apps->Remove(component_updater::kWidevineComponentId);
    }
#endif
    registered_ = false;
    step_ = Step::kIdle;
    Reconcile();
  }

  void Download() {
    installed_ = false;
    Set(Module::kDownloading);
#if OPEN_PROTECTED_MEDIA
    component_updater::DownloadWidevineCdmComponent(
        Updater(),
        base::BindOnce(&Service::OnDownloaded, base::Unretained(this)));
#endif
  }

  void OnDownloaded(update_client::Error result) {
    if (module_ != Module::kDownloading ||
        result == update_client::Error::NONE)
      return;  // OnEvent() reports the end of a check.
    if (result != update_client::Error::UPDATE_IN_PROGRESS) {
      Fail(static_cast<int>(result));
      return;
    }
    // A scheduled check of all components is busy. It can be done with this one
    // already, and then no other event comes.
    update_client::CrxUpdateItem item;
    if (Updater()->GetComponentDetails(component_updater::kWidevineComponentId,
                                       &item))
      OnEvent(item);
  }

  void Fail(int code) {
    Set(Module::kFailed,
        net::NetworkChangeNotifier::IsOffline()
            ? "You are offline."
            : base::StrCat({"The download from Google stopped (error ",
                            base::NumberToString(code), ")."}));
  }

  // component_updater::ComponentUpdateService::Observer:
  void OnEvent(const update_client::CrxUpdateItem& item) override {
#if OPEN_PROTECTED_MEDIA
    if (item.id != component_updater::kWidevineComponentId ||
        module_ != Module::kDownloading)
      return;
    if (item.state == update_client::ComponentState::kUpdateError) {
      Fail(item.error_code);
    } else if (item.state == update_client::ComponentState::kUpToDate) {
      if (!installed_)
        Set(Module::kFailed, "Google offers no module for this computer.");
    } else if (item.state == update_client::ComponentState::kDownloading &&
               item.total_bytes > 0) {
      const int progress = std::clamp<int64_t>(
          item.downloaded_bytes * 100 / item.total_bytes, 0, 100);
      if (std::exchange(progress_, progress) != progress)
        changed_.Notify();
    }
#endif
  }

  bool started_ = false;
  bool registered_ = false;
  bool installed_ = false;
  Step step_ = Step::kIdle;
  Module module_ = Module::kOff;
  int progress_ = -1;
  std::string error_;
  std::set<raw_ptr<const void>> private_users_;
  base::RepeatingClosureList changed_;
};

// Choices that end with the private window, or with the browser.
class SessionChoices : public base::SupportsUserData::Data {
 public:
  ~SessionChoices() override { Service::Get().RemovePrivateUser(this); }

  static SessionChoices& From(Profile* profile) {
    static constexpr char kKey[] = "open.protected_media";
    auto* choices = static_cast<SessionChoices*>(profile->GetUserData(kKey));
    if (!choices) {
      auto created = std::make_unique<SessionChoices>();
      choices = created.get();
      profile->SetUserData(kKey, std::move(created));
    }
    return *choices;
  }

  // Private windows only. The profile's own choices do not apply there.
  std::map<std::string, bool> sites;
  std::set<std::string> not_now;
};

Profile* ProfileOf(content::RenderFrameHost& frame) {
  return Profile::FromBrowserContext(frame.GetBrowserContext());
}

// The choice belongs to the site in the address bar. An embedded player needs
// that site's permission policy already.
std::optional<std::string> SiteKey(content::RenderFrameHost& frame) {
  auto& main = *frame.GetOutermostMainFrame();
  const auto& origin = main.GetLastCommittedOrigin();
  if (origin.opaque() || !origin.GetURL().SchemeIsHTTPOrHTTPS())
    return std::nullopt;
  const auto& config = main.GetStoragePartition()->GetConfig();
  if (config.partition_domain() != "opencontainer")
    return origin.Serialize();
  return base::StrCat({config.partition_name(), "|", origin.Serialize()});
}

std::optional<bool> Choice(content::RenderFrameHost& frame) {
  const auto key = SiteKey(frame);
  if (!key)
    return std::nullopt;
  auto* profile = ProfileOf(frame);
  if (profile->IsOffTheRecord()) {
    const auto& sites = SessionChoices::From(profile).sites;
    const auto it = sites.find(*key);
    return it == sites.end() ? std::nullopt : std::optional(it->second);
  }
  return profile->GetPrefs()->GetDict(kSitesPref).FindBool(*key);
}

void SaveChoice(content::RenderFrameHost& frame, bool allow) {
  const auto key = SiteKey(frame);
  if (!key)
    return;
  auto* profile = ProfileOf(frame);
  if (profile->IsOffTheRecord()) {
    SessionChoices::From(profile).sites[*key] = allow;
  } else {
    ScopedDictPrefUpdate update(profile->GetPrefs(), kSitesPref);
    update->Set(*key, allow);
  }
  content::CdmRegistry::GetInstance()->RefreshKeySystemCapabilities();
}

bool Consents(content::RenderFrameHost& frame) {
  return Choice(frame) == true &&
         Service::Get().ConsentFor(ProfileOf(frame));
}

// The widget owns this view, and the view owns the parts that change.
class PromptBody : public views::View {
  METADATA_HEADER(PromptBody, views::View)

 public:
  PromptBody() {
    SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 12));
    text_ = AddChildView(std::make_unique<views::Label>(
        std::u16string(), views::style::CONTEXT_DIALOG_BODY_TEXT,
        views::style::STYLE_SECONDARY));
    text_->SetMultiLine(true);
    text_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    bar_ = AddChildView(std::make_unique<views::ProgressBar>());
    bar_->GetViewAccessibility().SetName(u"Download progress");
  }

  views::Label& text() { return *text_; }
  views::ProgressBar& bar() { return *bar_; }

 private:
  raw_ptr<views::Label> text_;
  raw_ptr<views::ProgressBar> bar_;
};
BEGIN_METADATA(PromptBody)
END_METADATA

class Prompt : public views::BubbleDialogDelegate {
 public:
  enum class Step { kAsk, kProgress, kFailed, kDone };

  Prompt(views::View* anchor,
         std::u16string site,
         Profile* profile,
         base::RepeatingCallback<bool(bool accept)> respond)
      : BubbleDialogDelegate(anchor, views::BubbleBorder::TOP_RIGHT),
        site_(std::move(site)),
        profile_(profile) {
    set_close_on_deactivate(false);
    SetShowCloseButton(false);
    set_fixed_width(340);
    SetAcceptCallbackWithClose(base::BindRepeating(respond, true));
    SetCancelCallbackWithClose(base::BindRepeating(respond, false));
    SetContentsView(std::make_unique<PromptBody>());
  }

  Step step() const { return step_; }
  std::u16string text() { return std::u16string(body().text().GetText()); }

  void Update(Step step) {
    using enum ui::mojom::DialogButton;
    const auto& service = Service::Get();
    step_ = step;
    const int both = static_cast<int>(kOk) | static_cast<int>(kCancel);
    auto& text = body().text();
    auto& bar = body().bar();
    bar.SetVisible(step == Step::kProgress);
    switch (step) {
      case Step::kAsk:
        SetTitle(u"Play protected media on " + site_ + u"?");
        text.SetText(AskText());
        SetButtonLabel(kOk, u"Allow");
        SetButtonLabel(kCancel, u"Not now");
        SetButtons(both);
        break;
      case Step::kProgress:
        SetTitle(u"Downloading Google Widevine");
        text.SetText(service.progress() < 0
                         ? u"Contacting Google…"
                         : base::NumberToString16(service.progress()) +
                               u"% of the download is done.");
        bar.SetValue(service.progress() < 0 ? -1 : service.progress() / 100.);
        SetButtonLabel(kCancel, u"Hide");
        SetButtons(static_cast<int>(kCancel));
        break;
      case Step::kFailed:
        SetTitle(u"Google Widevine is not ready");
        text.SetText(base::UTF8ToUTF16(service.error()));
        SetButtonLabel(kOk, u"Retry");
        SetButtonLabel(kCancel, u"Close");
        SetButtons(both);
        break;
      case Step::kDone:
        SetTitle(u"Protected media is on");
        text.SetText(u"Reload the page so that " + site_ + u" can use it.");
        SetButtonLabel(kOk, u"Reload page");
        SetButtonLabel(kCancel, u"Later");
        SetButtons(both);
        break;
    }
    if (GetWidget())
      SizeToContents();
  }

 private:
  PromptBody& body() { return static_cast<PromptBody&>(*GetContentsView()); }

  std::u16string AskText() const {
    const bool is_private = profile_->IsOffTheRecord();
    if (Service::Get().ConsentFor(profile_)) {
      return is_private ? u"The site wants to use Google Widevine, a copy "
                        u"protection module. Open forgets your choice when "
                        u"you close your private windows."
                      : u"The site wants to use Google Widevine, a copy "
                        u"protection module.";
    }
    std::u16string text =
        u"The site needs Google Widevine, a copy protection module that Open "
        u"does not include. Open downloads it from Google (about " +
        base::NumberToString16(kDownloadMegabytes) + u" MB). ";
    return text + (is_private ? u"Open removes it when you close your private "
                              u"windows."
                            : u"Open keeps it up to date. You can turn it off "
                              u"in Settings.");
  }

  const std::u16string site_;
  const raw_ptr<Profile> profile_;
  Step step_ = Step::kAsk;
};

// One page's request and its prompt.
class PageMedia : public content::WebContentsObserver,
                  public content::WebContentsUserData<PageMedia> {
 public:
  ~PageMedia() override { Close(); }

  bool asked() const { return asked_; }
  Prompt* prompt() const { return prompt_.get(); }

  void OnRequested() {
    asked_ = true;
    auto& frame = *web_contents()->GetPrimaryMainFrame();
    const auto choice = Choice(frame);
    const auto module = Service::Get().module();
    if (Consents(frame)) {
      // Waiting documents get their answer without a prompt.
      if (module != Module::kReady && module != Module::kLoading)
        Show();
      return;
    }
    if (choice == false ||
        SessionChoices::From(ProfileOf(frame)).not_now.contains(*SiteKey(frame)))
      return;
    Show();
  }

  void Show() {
    if (prompt_)
      return;
    wants_prompt_ = true;
    if (web_contents()->GetVisibility() == content::Visibility::HIDDEN)
      return;  // OnVisibilityChanged() shows it.
    auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents());
    auto* window = tab ? tab->GetBrowserWindowInterface() : nullptr;
    auto* view = window ? BrowserView::GetBrowserViewForBrowser(window) : nullptr;
    if (!view)
      return;
    wants_prompt_ = false;
    // A small window that floats over other apps cannot hold the prompt. The
    // page got its refusal already.
    if (DesktopBrowserWindowCapabilities::IsDocumentPictureInPicture(window))
      return;
    // Compact Mode: keep the sidebar and its address bar on screen.
    pinned_.SetView(view);
    PinPopover(view, PopoverOwner::kProtectedMedia, true);
    // A popup or a web app window can be without an address bar.
    views::View* anchor = view->GetLocationBarView();
    if (anchor && !anchor->IsDrawn())
      anchor = nullptr;
    if (auto* button = anchor ? anchor->GetViewByID(kSiteButtonId) : nullptr;
        button && button->IsDrawn() && !button->size().IsEmpty())
      anchor = button;
    auto& frame = *web_contents()->GetPrimaryMainFrame();
    prompt_ = std::make_unique<Prompt>(
        anchor,
        url_formatter::FormatOriginForSecurityDisplay(
            frame.GetLastCommittedOrigin(),
            url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC),
        ProfileOf(frame),
        base::BindRepeating(&PageMedia::Respond, base::Unretained(this)));
    if (!anchor) {
      // The prompt goes to the top of the page.
      const auto page = web_contents()->GetContainerBounds();
      prompt_->set_parent_window(view->GetWidget()->GetNativeView());
      prompt_->SetArrow(views::BubbleBorder::TOP_CENTER);
      prompt_->SetAnchorRect(gfx::Rect(page.CenterPoint().x(), page.y(), 1, 1));
    }
    prompt_->Update(CurrentStep());
    widget_ = views::BubbleDialogDelegate::CreateBubble(
        prompt_.get(),
        base::BindOnce([](PageMedia* page,
                          views::Widget::ClosedReason) { page->Close(); },
                       base::Unretained(this)));
    // The page keeps the focus, as with Chromium's permission prompts.
    widget_->ShowInactive();
  }

  // Returns true to close the prompt.
  bool Respond(bool accept) {
    auto& frame = *web_contents()->GetPrimaryMainFrame();
    auto& service = Service::Get();
    switch (prompt_->step()) {
      case Prompt::Step::kAsk:
        if (!accept) {
          SessionChoices::From(ProfileOf(frame)).not_now.insert(*SiteKey(frame));
          return true;
        }
        SaveChoice(frame, true);
        if (auto* profile = ProfileOf(frame); !profile->IsOffTheRecord())
          service.SetEnabled(true);
        else if (!service.enabled())
          service.AddPrivateUser(&SessionChoices::From(profile));
        Refresh();
        return false;
      case Prompt::Step::kProgress:
        return true;
      case Prompt::Step::kFailed:
        if (accept)
          service.Retry();
        return !accept;
      case Prompt::Step::kDone:
        if (accept)
          web_contents()->GetController().Reload(content::ReloadType::NORMAL,
                                                 /*check_for_repost=*/true);
        return true;
    }
  }

  void Close() {
    // The widget uses the delegate, so it goes first.
    widget_.reset();
    prompt_.reset();
    if (auto* view = static_cast<BrowserView*>(pinned_.view()))
      PinPopover(view, PopoverOwner::kProtectedMedia, false);
    pinned_.SetView(nullptr);
  }

 private:
  friend class content::WebContentsUserData<PageMedia>;
  explicit PageMedia(content::WebContents* contents)
      : content::WebContentsObserver(contents),
        content::WebContentsUserData<PageMedia>(*contents),
        module_changed_(Service::Get().Observe(
            base::BindRepeating(&PageMedia::Refresh,
                                base::Unretained(this)))) {}

  Prompt::Step CurrentStep() const {
    auto& frame = *web_contents()->GetPrimaryMainFrame();
    if (!Consents(frame))
      return Prompt::Step::kAsk;
    switch (Service::Get().module()) {
      case Module::kOff:
        return Prompt::Step::kAsk;
      case Module::kLoading:
      case Module::kDownloading:
        return Prompt::Step::kProgress;
      case Module::kFailed:
        return Prompt::Step::kFailed;
      case Module::kReady:
        return Prompt::Step::kDone;
    }
  }

  // Posted, because an update can remove the button that is being clicked.
  void Refresh() {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](base::WeakPtr<PageMedia> page) {
                         if (page && page->prompt_)
                           page->prompt_->Update(page->CurrentStep());
                       },
                       weak_factory_.GetWeakPtr()));
  }

  // content::WebContentsObserver:
  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!handle->IsInPrimaryMainFrame() || !handle->HasCommitted() ||
        handle->IsSameDocument())
      return;
    asked_ = false;
    wants_prompt_ = false;
    Close();
  }

  void OnVisibilityChanged(content::Visibility visibility) override {
    if (visibility == content::Visibility::HIDDEN) {
      if (prompt_) {
        Close();
        wants_prompt_ = true;
      }
    } else if (wants_prompt_) {
      Show();
    }
  }

  bool asked_ = false;
  bool wants_prompt_ = false;
  std::unique_ptr<Prompt> prompt_;
  std::unique_ptr<views::Widget> widget_;
  views::ViewTracker pinned_;
  base::CallbackListSubscription module_changed_;
  base::WeakPtrFactory<PageMedia> weak_factory_{this};
  WEB_CONTENTS_USER_DATA_KEY_DECL();
};
WEB_CONTENTS_USER_DATA_KEY_IMPL(PageMedia);

}  // namespace

bool IsSupported() {
  return OPEN_PROTECTED_MEDIA && Service::Get().started();
}

void Start() {
#if BUILDFLAG(IS_MAC)
  // Older versions ignore the library constraint of the CDM helper, which would
  // then accept a module from anybody.
  if (base::mac::MacOSMajorVersion() < 14)
    return;
#endif
  if (OPEN_PROTECTED_MEDIA)
    Service::Get().Start();
}

bool IsAllowed(content::RenderFrameHost& frame, std::string_view key_system) {
  return !IsWidevine(key_system) ||
         (Service::Get().module() == Module::kReady && Consents(frame));
}

std::vector<std::string> GetPending(content::RenderFrameHost& frame) {
  if (Service::Get().module() == Module::kLoading && Consents(frame))
    return {kWidevine};
  return {};
}

void OnRequested(content::RenderFrameHost& frame, std::string_view key_system) {
  if (!IsWidevine(key_system) || !IsSupported() || !SiteKey(frame) ||
      !frame.IsActive() || !frame.GetOutermostMainFrame()->GetPage().IsPrimary())
    return;
  PageMedia::GetOrCreateForWebContents(
      content::WebContents::FromRenderFrameHost(&frame))
      ->OnRequested();
}

void SetEnabled(bool enabled) {
  Service::Get().SetEnabled(enabled);
}

void Retry() {
  Service::Get().Retry();
}

base::DictValue ReadModule() {
  const auto& service = Service::Get();
  const char* state = "off";
  switch (service.module()) {
    case Module::kOff:
      break;
    case Module::kLoading:
      state = "loading";
      break;
    case Module::kDownloading:
      state = "downloading";
      break;
    case Module::kReady:
      state = "ready";
      break;
    case Module::kFailed:
      state = "failed";
      break;
  }
  return base::DictValue()
      .Set("supported", IsSupported())
      .Set("enabled", service.enabled())
      .Set("state", state)
      .Set("progress", service.progress())
      .Set("error", service.error());
}

base::CallbackListSubscription ObserveModule(base::RepeatingClosure changed) {
  return Service::Get().Observe(std::move(changed));
}

std::optional<bool> ReadSite(content::WebContents* contents) {
  if (!IsSupported())
    return std::nullopt;
  auto& frame = *contents->GetPrimaryMainFrame();
  const auto choice = Choice(frame);
  if (choice)
    return Consents(frame);
  const auto* page = PageMedia::FromWebContents(contents);
  return page && page->asked() ? std::optional(false) : std::nullopt;
}

void SetSite(content::WebContents* contents, bool allow) {
  auto& frame = *contents->GetPrimaryMainFrame();
  if (!IsSupported() || !SiteKey(frame))
    return;
  auto* page = PageMedia::GetOrCreateForWebContents(contents);
  page->Close();
  if (!allow)
    return SaveChoice(frame, false);
  // The module needs its own consent, which only the prompt or Settings asks.
  if (Service::Get().ConsentFor(ProfileOf(frame)))
    SaveChoice(frame, true);
  page->Show();
}

base::DictValue ReadPrompt(content::WebContents* contents) {
  auto* page = PageMedia::FromWebContents(contents);
  auto* prompt = page ? page->prompt() : nullptr;
  if (!prompt)
    return base::DictValue().Set("visible", false);
  using enum ui::mojom::DialogButton;
  base::ListValue buttons;
  for (auto button : {kOk, kCancel}) {
    if (prompt->buttons() & static_cast<int>(button))
      buttons.Append(prompt->GetDialogButtonLabel(button));
  }
  const auto bounds = prompt->GetWidget()->GetWindowBoundsInScreen();
  return base::DictValue()
      .Set("visible", prompt->GetWidget()->IsVisible())
      .Set("title", prompt->GetWindowTitle())
      .Set("text", prompt->text())
      .Set("buttons", std::move(buttons))
      .Set("bounds", base::ListValue()
                         .Append(bounds.x())
                         .Append(bounds.y())
                         .Append(bounds.width())
                         .Append(bounds.height()));
}

bool RespondToPrompt(content::WebContents* contents, std::string_view button) {
  auto* page = PageMedia::FromWebContents(contents);
  auto* prompt = page ? page->prompt() : nullptr;
  if (!prompt)
    return false;
  if (button == "accept" &&
      (prompt->buttons() & static_cast<int>(ui::mojom::DialogButton::kOk)))
    prompt->AcceptDialog();
  else if (button == "cancel")
    prompt->CancelDialog();
  else
    return false;
  return true;
}

}  // namespace open_desktop::protected_media
