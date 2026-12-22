#include "open/pages_ui.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_split.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/grit/open_desktop_resources.h"
#include "chrome/grit/open_desktop_resources_map.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "open/basics.h"
#include "open/low_power.h"
#include "open/news.h"
#include "open/peek.h"
#include "open/shortcuts.h"
#include "open/sidebar_ui.h"
#include "open/space_colors.h"
#include "open/tab_data.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "ui/webui/webui_util.h"
#include "url/gurl.h"

namespace open_desktop {
namespace {

constexpr char kHost[] = "open-pages";

// In the order of mojom::Move.
constexpr auto kMoves = std::to_array<const char*>(
    {kMoveBar, kMoveSpace, kMovePeek, kMoveSplit, kMoveCompact});

std::vector<std::string> MoveKeys(BrowserWindowInterface* window,
                                  std::string_view move) {
  auto* profile = window->GetProfile();
  if (move == kMovePeek) {
    const auto* prefs = profile->GetPrefs();
    if (prefs->GetBoolean(kPeekShiftClick))
      return {"Shift", "Click"};
    const auto& extra = prefs->GetString(kGlanceModifier);
    if (extra == "alt")
      return {"Alt", "Click"};
    if (extra == "ctrl")
      return {"Ctrl", "Click"};
    if (extra == "meta")
      return {"Meta", "Click"};
    return {};
  }
  const auto binding =
      FindEffectiveShortcut(profile, MoveShortcut(window, move));
  return binding ? base::SplitString(binding->Chord(/*display=*/true), "+",
                                     base::TRIM_WHITESPACE,
                                     base::SPLIT_WANT_NONEMPTY)
                 : std::vector<std::string>();
}

}  // namespace

class PagesUI::Handler : public mojom::BasicsHandler,
                         public mojom::NewsHandler {
 public:
  explicit Handler(tabs::TabInterface* tab)
      : tab_(tab),
        low_power_(base::BindRepeating(&Handler::Update,
                                       base::Unretained(this))) {
    // The features of a deleted tab are gone before its page is.
    leaving_ = tab->RegisterWillDetach(base::BindRepeating(
        [](Handler* handler, tabs::TabInterface*,
           tabs::TabInterface::DetachReason) {
          handler->tab_ = nullptr;
          handler->spaces_ = {};
        },
        base::Unretained(this)));
    arriving_ = tab->RegisterDidInsert(base::BindRepeating(
        [](Handler* handler, tabs::TabInterface* inserted) {
          handler->tab_ = inserted;
          handler->Watch();
          handler->Update();
        },
        base::Unretained(this)));
    prefs_.Init(tab->GetBrowserWindowInterface()->GetProfile()->GetPrefs());
    for (const auto* pref :
         {kBasicsDonePref, kShortcutOverridesPref, kPeekShiftClick,
          kGlanceModifier, "open.urlbar.replace_newtab"}) {
      prefs_.Add(pref, base::BindRepeating(&Handler::Update,
                                           base::Unretained(this)));
    }
    Watch();
  }

  // `gone` runs when the page has left, also if its frame stays.
  void Bind(mojo::PendingReceiver<mojom::BasicsHandler> receiver,
            base::OnceClosure gone) {
    basics_.Bind(std::move(receiver));
    basics_.set_disconnect_handler(std::move(gone));
  }
  void Bind(mojo::PendingReceiver<mojom::NewsHandler> receiver,
            base::OnceClosure gone) {
    news_.Bind(std::move(receiver));
    news_.set_disconnect_handler(std::move(gone));
  }

 private:
  void Watch() {
    spaces_ = WindowSpaces::From(tab_->GetBrowserWindowInterface())
                  .Observe(base::BindRepeating(&Handler::Update,
                                               base::Unretained(this)));
  }

  // mojom::BasicsHandler:
  void SetPage(mojo::PendingRemote<mojom::BasicsPage> page) override {
    basics_page_.reset();
    basics_page_.Bind(std::move(page));
    sent_.reset();
    Update();
  }

  void Attempt(mojom::Move move) override {
    if (!tab_)
      return;
    auto* window = tab_->GetBrowserWindowInterface();
    if (auto* delegate =
            SidebarOverlayDelegate::Get(window->GetUnownedUserDataHost())) {
      delegate->AttemptMove(kMoves[static_cast<size_t>(move)],
                            tab_->GetContents());
    }
  }

  // mojom::NewsHandler:
  void SetPage(mojo::PendingRemote<mojom::NewsPage> page,
               SetPageCallback callback) override {
    news_page_.reset();
    news_page_.Bind(std::move(page));
    Update();
    std::move(callback).Run(base::WriteJson(ReleaseNotes()).value());
  }

  mojom::SpaceThemePtr Theme() const {
    auto& spaces = WindowSpaces::From(tab_->GetBrowserWindowInterface());
    const auto* space = spaces.Find(OpenTabData::From(tab_).space());
    const auto colors = space ? SpaceColors(*space) : std::nullopt;
    return colors ? mojom::SpaceTheme::New(
                        std::vector<uint32_t>(colors->light.begin(),
                                              colors->light.end()),
                        std::vector<uint32_t>(colors->dark.begin(),
                                              colors->dark.end()),
                        colors->accent_light, colors->accent_dark,
                        colors->texture)
                  : nullptr;
  }

  void Update() {
    if (!tab_)
      return;
    if (news_page_)
      news_page_->Update(Theme(), low_power_.on());
    if (!basics_page_)
      return;
    auto* window = tab_->GetBrowserWindowInterface();
    const auto& done =
        window->GetProfile()->GetPrefs()->GetList(kBasicsDonePref);
    auto basics = mojom::Basics::New();
    basics->theme = Theme();
    for (const std::string_view move : kMoves) {
      basics->moves.push_back(mojom::MoveState::New(MoveKeys(window, move),
                                                    done.contains(move)));
    }
    basics->spaces =
        static_cast<int32_t>(WindowSpaces::From(window).all().size());
    basics->low_power = low_power_.on();
    // The Spaces tell about every change of a tab.
    if (basics == sent_)
      return;
    sent_ = basics.Clone();
    basics_page_->Update(std::move(basics));
  }

  // Null while the tab moves to another window, and after its end.
  raw_ptr<tabs::TabInterface> tab_;
  base::CallbackListSubscription leaving_;
  base::CallbackListSubscription arriving_;
  base::CallbackListSubscription spaces_;
  PrefChangeRegistrar prefs_;
  mojo::Receiver<mojom::BasicsHandler> basics_{this};
  mojo::Receiver<mojom::NewsHandler> news_{this};
  mojo::Remote<mojom::BasicsPage> basics_page_;
  mojo::Remote<mojom::NewsPage> news_page_;
  mojom::BasicsPtr sent_;
  LowPower low_power_;
};

WEB_UI_CONTROLLER_TYPE_IMPL(PagesUI)

PagesUI::PagesUI(content::WebUI* web_ui) : MojoWebUIController(web_ui) {
  auto* source = content::WebUIDataSource::CreateAndAdd(
      web_ui->GetWebContents()->GetBrowserContext(), kHost);
  webui::SetupWebUIDataSource(source, kOpenDesktopResources,
                              IDR_OPEN_DESKTOP_PAGES_BASICS_HTML);
  // The pages need nothing from the network, and may not ask for it.
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::DefaultSrc, "default-src 'self';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ImgSrc,
      "img-src 'self' blob: data:;");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::StyleSrc,
      "style-src 'self' 'unsafe-inline';");
  source->AddResourcePath("news", IDR_OPEN_DESKTOP_PAGES_NEWS_HTML);
  source->AddResourcePath("peek", IDR_OPEN_DESKTOP_PAGES_PEEK_HTML);
}

PagesUI::~PagesUI() = default;

PagesUI::Handler* PagesUI::Renew() {
  handler_.reset();
  if (auto* tab = tabs::TabInterface::MaybeGetFromContents(
          web_ui()->GetWebContents())) {
    handler_ = std::make_unique<Handler>(tab);
  }
  return handler_.get();
}

void PagesUI::Drop() {
  handler_.reset();
}

void PagesUI::BindInterface(
    mojo::PendingReceiver<mojom::BasicsHandler> receiver) {
  if (web_ui()->GetWebContents()->GetLastCommittedURL() != GURL(kBasicsUrl))
    return;
  if (auto* handler = Renew()) {
    handler->Bind(std::move(receiver),
                  base::BindOnce(&PagesUI::Drop, base::Unretained(this)));
  }
}

void PagesUI::BindInterface(
    mojo::PendingReceiver<mojom::NewsHandler> receiver) {
  if (web_ui()->GetWebContents()->GetLastCommittedURL() != GURL(kNewsUrl))
    return;
  if (auto* handler = Renew()) {
    handler->Bind(std::move(receiver),
                  base::BindOnce(&PagesUI::Drop, base::Unretained(this)));
  }
}

PagesUIConfig::PagesUIConfig()
    : DefaultWebUIConfig(content::kChromeUIScheme, kHost) {}

bool PagesUIConfig::IsWebUIEnabled(content::BrowserContext* context) {
  return !context->IsOffTheRecord();
}

}  // namespace open_desktop
