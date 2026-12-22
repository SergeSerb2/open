#ifndef OPEN_SHARE_H_
#define OPEN_SHARE_H_
#include "base/values.h"
#include "url/gurl.h"
class BrowserWindowInterface;
class PrefService;
namespace open_desktop {
base::Value ParseShareURL(const PrefService& prefs, const GURL& url);
bool ValidateShare(const base::DictValue& document);
base::DictValue SerializeSpace(BrowserWindowInterface* window,
                               const std::string& id);
bool ImportShare(BrowserWindowInterface* window,
                 const base::DictValue& document,
                 std::string* created_space = nullptr);
}  // namespace open_desktop
#endif
