#ifndef OPEN_DEVICE_SYNC_H_
#define OPEN_DEVICE_SYNC_H_
#include "base/values.h"
class BrowserWindowInterface;
namespace open_desktop {
base::ListValue ProjectSidebar(BrowserWindowInterface* window);
base::ListValue ApplySidebar(BrowserWindowInterface* window,
                             const base::ListValue& records);
}  // namespace open_desktop
#endif
