#include "open/peek.h"

#include <algorithm>
#include <string_view>
#include <utility>

#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "open/tab_data.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "url/gurl.h"

namespace open_desktop {

DEFINE_USER_DATA(PeekUndoHost);

namespace {

constexpr char kOriginKey[] = "open.peek_origin";

// Hosts that exist only to sign people in. General account pages of a product
// are not in this list.
constexpr std::string_view kSignInHosts[] = {
    "accounts.google.com",
    "appleid.apple.com",
    "idmsa.apple.com",
    "login.chinacloudapi.cn",
    "login.live.com",
    "login.microsoft.com",
    "login.microsoftonline.com",
    "login.microsoftonline.us",
    "login.partner.microsoftonline.cn",
    "login.windows.net",
    "sts.windows.net",
};
// Identity providers give each customer a subdomain. The provider's own site
// is an ordinary site.
constexpr std::string_view kSignInTenants[] = {
    "auth0.com",       "awsapps.com",  "b2clogin.com",     "duosecurity.com",
    "jumpcloud.com",   "okta-emea.com", "okta.com",         "oktapreview.com",
    "onelogin.com",    "pingidentity.com", "pingone.com",
};
constexpr std::string_view kSignInPathEnds[] = {
    "/bridge/fido",          "/common/reprocess",
    "/connect/authorize",    "/oauth/authorize",
    "/oauth2/authorize",     "/oauth2/v1/authorize",
    "/oauth2/v2.0/authorize", "/oauth2/v2/auth",
    "/protocol/openid-connect/auth", "/saml/sso",
    "/sso/saml",
};
constexpr std::string_view kSignInPathStarts[] = {"/adfs/ls", "/o/oauth2/",
                                                  "/saml2/"};

// Hosts of payment providers that take the payment on their own pages.
constexpr std::string_view kPaymentHosts[] = {
    "billing.stripe.com",
    "buy.paddle.com",
    "buy.stripe.com",
    "checkout.paddle.com",
    "checkout.razorpay.com",
    "checkout.shopify.com",
    "checkout.stripe.com",
    "commerce.coinbase.com",
    "invoice.stripe.com",
    "pay.gocardless.com",
    "pay.google.com",
    "pay.klarna.com",
    "payments.amazon.com",
    "paypal.com",
    "secure.worldpay.com",
    "shop.app",
    "www.paypal.com",
};
// The first part of a path.
constexpr std::string_view kPaymentPaths[] = {"checkout", "checkouts", "pay",
                                              "payment", "payments"};

bool IsPayment(const GURL& url) {
  const std::string path = base::ToLowerASCII(url.path().substr(0, 64));
  const std::string_view first =
      std::string_view(path).substr(std::min<size_t>(path.size(), 1));
  return std::ranges::contains(kPaymentHosts, url.host()) ||
         std::ranges::contains(kPaymentPaths, first.substr(0, first.find('/')));
}

bool IsSignInHost(const GURL& url) {
  const std::string_view host = url.host();
  return std::ranges::contains(kSignInHosts, host) ||
         std::ranges::any_of(kSignInTenants, [&](std::string_view tenant) {
           return host.size() > tenant.size() + 1 && host.ends_with(tenant) &&
                  host[host.size() - tenant.size() - 1] == '.' &&
                  host != base::StrCat({"www.", tenant});
         });
}

// The request to a provider, or its answer.
bool HasSignInExchange(const GURL& url) {
  std::string path = base::ToLowerASCII(url.path().substr(0, 512));
  if (std::ranges::any_of(kSignInPathStarts, [&](std::string_view start) {
        return path.starts_with(start);
      })) {
    return true;
  }
  if (path.size() > 1 && path.ends_with('/'))
    path.pop_back();
  if (std::ranges::any_of(kSignInPathEnds, [&](std::string_view end) {
        return path.ends_with(end);
      })) {
    return true;
  }
  // OAuth and SAML have fixed parameter names on any path.
  bool client = false;
  bool answer = false;
  bool code = false;
  bool state = false;
  std::string_view query = url.query();
  for (int count = 0; !query.empty() && count < 128; ++count) {
    const size_t end = query.find('&');
    const std::string_view pair = query.substr(0, end);
    const std::string name =
        base::ToLowerASCII(pair.substr(0, std::min(pair.find('='), size_t{64})));
    if (name == "samlrequest" || name == "samlresponse")
      return true;
    client |= name == "client_id";
    answer |= name == "redirect_uri" || name == "response_type";
    code |= name == "code";
    state |= name == "state";
    if ((client && answer) || (code && state))
      return true;
    query = end == std::string_view::npos ? std::string_view()
                                          : query.substr(end + 1);
  }
  return false;
}

}  // namespace

PeekUndoHost* PeekUndoHost::Get(BrowserWindowInterface* window) {
  return ui::ScopedUnownedUserData<PeekUndoHost>::Get(
      window->GetUnownedUserDataHost());
}

PeekOrigin::PeekOrigin(std::string source, gfx::Rect link)
    : source(std::move(source)), link(link) {}
PeekOrigin::~PeekOrigin() = default;

PeekOrigin* PeekOrigin::Of(content::WebContents* page) {
  return static_cast<PeekOrigin*>(page->GetUserData(kOriginKey));
}

void PeekOrigin::Set(content::WebContents* page,
                     std::string source,
                     gfx::Rect link) {
  page->SetUserData(kOriginKey,
                    std::make_unique<PeekOrigin>(std::move(source), link));
}

bool NeedsTab(const GURL& url) {
  return url.SchemeIsHTTPOrHTTPS() &&
         (IsSignInHost(url) || HasSignInExchange(url) || IsPayment(url));
}

bool PeeksOtherSite(Profile* profile,
                    const OpenTabData& source,
                    const GURL& from,
                    const GURL& to) {
  return (source.kind() != TabKind::kNormal || source.parent()) &&
         profile->GetPrefs()->GetBoolean(kPeekOtherSites) &&
         from.SchemeIsHTTPOrHTTPS() && to.SchemeIsHTTPOrHTTPS() &&
         !net::registry_controlled_domains::SameDomainOrHost(
             from, to,
             net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
}

bool PeeksWithModifiers(Profile* profile, int modifiers) {
  using Input = blink::WebInputEvent;
  modifiers &= Input::kAltKey | Input::kControlKey | Input::kMetaKey |
               Input::kShiftKey;
  const auto* prefs = profile->GetPrefs();
  if (modifiers == Input::kShiftKey)
    return prefs->GetBoolean(kPeekShiftClick);
  const auto& extra = prefs->GetString(kGlanceModifier);
  return (modifiers == Input::kAltKey && extra == "alt") ||
         (modifiers == Input::kControlKey && extra == "ctrl") ||
         (modifiers == Input::kMetaKey && extra == "meta");
}

}  // namespace open_desktop
