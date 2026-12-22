#include "open/translate/config.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/base64.h"
#include "base/byte_size.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/system/sys_info.h"
#include "net/base/url_util.h"
#include "open/automation/server.h"

#if __has_include("open/translate/build_config.h")
#include "open/translate/build_config.h"
#else
inline constexpr char kTranslateModelBaseUrl[] = "";
inline constexpr char kTranslateManifestPublicKey[] = "";
inline constexpr unsigned long long kTranslateManifestMinSerial = 1ULL;
#endif

namespace open_desktop::translate {
namespace {

constexpr base::ByteSize kDualModelMinPhysicalMemory = base::GiB(16);

bool IsAllowedServerUrl(const GURL& url, bool allow_loopback_http) {
  if (!url.is_valid()) {
    return false;
  }
  if (url.SchemeIs(url::kHttpsScheme)) {
    return true;
  }
  if (allow_loopback_http && url.SchemeIs(url::kHttpScheme) &&
      net::IsLocalhost(url)) {
    return true;
  }
  return false;
}

}  // namespace

TranslateConfig::TranslateConfig() = default;
TranslateConfig::TranslateConfig(const TranslateConfig&) = default;
TranslateConfig& TranslateConfig::operator=(const TranslateConfig&) = default;
TranslateConfig::TranslateConfig(TranslateConfig&&) = default;
TranslateConfig& TranslateConfig::operator=(TranslateConfig&&) = default;
TranslateConfig::~TranslateConfig() = default;

TranslateConfig GetConfig() {
  TranslateConfig config;
  std::string raw_url(kTranslateModelBaseUrl);
  std::string raw_key(kTranslateManifestPublicKey);
  uint64_t min_serial =
      kTranslateManifestMinSerial >= 1ULL
          ? static_cast<uint64_t>(kTranslateManifestMinSerial)
          : 1ULL;
  const bool automation_active = open_desktop::automation::IsEnabled();

  if (automation_active) {
    const auto* cmd = base::CommandLine::ForCurrentProcess();
    if (cmd->HasSwitch(kModelUrlSwitch)) {
      raw_url = cmd->GetSwitchValueASCII(kModelUrlSwitch);
    }
    if (cmd->HasSwitch(kPublicKeySwitch)) {
      raw_key = cmd->GetSwitchValueASCII(kPublicKeySwitch);
    }
    if (cmd->HasSwitch(kMinSerialSwitch)) {
      uint64_t parsed_serial = 0;
      if (base::StringToUint64(cmd->GetSwitchValueASCII(kMinSerialSwitch),
                               &parsed_serial) &&
          parsed_serial >= 1) {
        min_serial = parsed_serial;
      }
    }
  }

  raw_url = std::string(base::TrimWhitespaceASCII(raw_url, base::TRIM_ALL));
  raw_key = std::string(base::TrimWhitespaceASCII(raw_key, base::TRIM_ALL));
  if (raw_url.empty() || raw_key.empty()) {
    return config;
  }

  GURL parsed_url(raw_url);
  if (!IsAllowedServerUrl(parsed_url, automation_active)) {
    return config;
  }

  std::optional<std::vector<uint8_t>> decoded = base::Base64Decode(raw_key);
  if (!decoded || decoded->size() != config.manifest_public_key.size()) {
    return config;
  }

  config.model_base_url = std::move(parsed_url);
  base::span(config.manifest_public_key).copy_from(*decoded);
  config.min_manifest_serial = min_serial;
  config.valid = true;
  return config;
}

bool IsFeatureAvailable() {
  return GetConfig().valid;
}

bool AllowDualModelsInWorker() {
  return base::SysInfo::AmountOfTotalPhysicalMemory() >=
         kDualModelMinPhysicalMemory;
}

}  // namespace open_desktop::translate
