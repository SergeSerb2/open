#ifndef OPEN_CONTAINER_PERMISSIONS_H_
#define OPEN_CONTAINER_PERMISSIONS_H_

#include <map>
#include <optional>
#include <string>

#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "components/content_settings/core/browser/content_settings_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/browser/permission_settings_registry.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/user_prefs/user_prefs.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/page_user_data.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/storage_partition_config.h"
#include "open/permission_scope.h"
#include "url/gurl.h"

namespace open_desktop::container_permissions {

inline constexpr char kPref[] = "open.container_permissions";

// Keep policy, extension rules and profile defaults in Chromium. Only the
// user exception is partitioned. Normalize full page URLs at this boundary.
inline std::optional<std::string> Key(content::RenderProcessHost* process,
                                      const GURL& origin,
                                      const GURL& embedding_origin,
                                      ContentSettingsType type) {
  if (!process)
    return std::nullopt;  // Profile-only query without a document or worker.
  const auto& config = process->GetStoragePartition()->GetConfig();
  if (config.partition_domain() != "opencontainer")
    return std::nullopt;
  return config.partition_name() + ":" +
         base::NumberToString(static_cast<int>(type)) + ":" +
         origin.DeprecatedGetOriginAsURL().spec() + "|" +
         embedding_origin.DeprecatedGetOriginAsURL().spec();
}

inline bool IsDeviceGuard(ContentSettingsType type) {
  return type == ContentSettingsType::USB_GUARD ||
         type == ContentSettingsType::SERIAL_GUARD ||
         type == ContentSettingsType::HID_GUARD;
}

// A one-time choice belongs to the requesting page and must never be
// persisted in the profile or exposed to a different storage partition.
class PageGrants : public content::PageUserData<PageGrants> {
 public:
  explicit PageGrants(content::Page& page);
  ~PageGrants() override;
  PAGE_USER_DATA_KEY_DECL();
  struct Grant {
    PermissionSetting setting;
    base::TimeTicks expires;
  };
  std::map<std::string, Grant> grants;
};

inline PermissionSetting Read(
    const HostContentSettingsMap* map,
    content::RenderFrameHost* frame,
    const GURL& origin,
    const GURL& embedding_origin,
    ContentSettingsType type,
    content_settings::SettingInfo* details = nullptr) {
  content_settings::SettingInfo local;
  auto& info = details ? *details : local;
  auto setting =
      map->GetPermissionSetting(origin, embedding_origin, type, &info);
  auto* process = frame ? frame->GetProcess() : current_worker;
  auto key = Key(process, origin, embedding_origin, type);
  if (!key || info.source != content_settings::SettingSource::kUser)
    return setting;
  info.primary_pattern = ContentSettingsPattern::FromURLNoWildcard(origin);
  info.secondary_pattern =
      ContentSettingsPattern::FromURLNoWildcard(embedding_origin);
  if (auto* page = frame ? PageGrants::GetForPage(frame->GetPage()) : nullptr) {
    auto it = page->grants.find(*key);
    if (it != page->grants.end() &&
        base::TimeTicks::Now() < it->second.expires) {
      return it->second.setting;
    }
  }
  auto* prefs = user_prefs::UserPrefs::Get(process->GetBrowserContext());
  if (const auto* value = prefs->GetDict(kPref).Find(*key)) {
    return content_settings::ValueToPermissionSetting(
        content_settings::PermissionSettingsRegistry::GetInstance()->Get(type),
        *value);
  }
  info.primary_pattern = ContentSettingsPattern::Wildcard();
  info.secondary_pattern = ContentSettingsPattern::Wildcard();
  return map->GetDefaultPermissionSetting(type);
}

inline ContentSetting ReadContent(
    const HostContentSettingsMap* map,
    content::RenderFrameHost* frame,
    const GURL& url,
    ContentSettingsType type,
    content_settings::SettingInfo* info = nullptr) {
  return std::get<ContentSetting>(Read(map, frame, url, url, type, info));
}

inline bool Write(HostContentSettingsMap* map,
                  content::RenderFrameHost* frame,
                  const GURL& origin,
                  const GURL& embedding_origin,
                  ContentSettingsType type,
                  const std::optional<PermissionSetting>& setting,
                  std::optional<base::TimeDelta> lifetime = std::nullopt) {
  auto* process = frame ? frame->GetProcess() : current_worker;
  auto key = Key(process, origin, embedding_origin, type);
  if (!key)
    return false;
  if (lifetime) {
    auto* page = PageGrants::GetOrCreateForPage(frame->GetPage());
    page->grants.insert_or_assign(
        *key,
        PageGrants::Grant{setting.value(), base::TimeTicks::Now() + *lifetime});
  } else {
    if (auto* page = frame ? PageGrants::GetForPage(frame->GetPage()) : nullptr)
      page->grants.erase(*key);
    ScopedDictPrefUpdate update(
        user_prefs::UserPrefs::Get(process->GetBrowserContext()), kPref);
    if (setting) {
      update->Set(
          *key,
          content_settings::PermissionSettingToValue(
              content_settings::PermissionSettingsRegistry::GetInstance()->Get(
                  type),
              *setting));
    } else {
      update->Remove(*key);
    }
  }
  // Listeners re-read through their own partition and compare the result.
  map->OnContentSettingChanged(
      ContentSettingsPattern::FromURLNoWildcard(origin),
      ContentSettingsPattern::FromURLNoWildcard(embedding_origin),
      ContentSettingsTypeSet(type));
  return true;
}

}  // namespace open_desktop::container_permissions

#endif  // OPEN_CONTAINER_PERMISSIONS_H_
