#ifndef OPEN_DEVICE_SYNC_H_
#define OPEN_DEVICE_SYNC_H_
#include "base/values.h"
class BrowserWindowInterface;
namespace open_desktop {
// Optional id -> digest snapshot of acknowledged uploads. Compare with the
// live strip in the same pass so apply never races a delayed session save.
// A tombstone for an archived tab has `archived`, its ArchiveReason.
base::DictValue ProjectSidebar(BrowserWindowInterface* window,
                               const base::DictValue* uploaded);
// Return an updated snapshot when supplied, acknowledging only handled IDs.
// Retry failed records with that snapshot. A Space confirmation holds the
// whole batch. Even a locked or last Space remembers pending moves, so
// retry them with the deletion. A valid Space upsert supersedes the hold.
base::DictValue ApplySidebar(BrowserWindowInterface* window,
                             const base::ListValue& records,
                             const base::DictValue* uploaded);
}  // namespace open_desktop
#endif
