#ifndef OPEN_UPDATES_H_
#define OPEN_UPDATES_H_

#include <string>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "build/build_config.h"

// What the windows need to know about updates. macOS updates itself; the
// other systems report `supported` as false.
namespace open_desktop::updates {

struct Status {
  bool supported = false;
  bool automatic = false;
  bool ready = false;      // Installs at the next exit.
  bool overdue = false;    // A security update has waited for 7 days.
  std::string notes_url;   // Of the found update, or empty.
  std::string problem;     // One line for Settings, or empty.
};

#if BUILDFLAG(IS_MAC)
// Starts the updater. Does nothing with --test-type. Later calls do nothing.
void Start();
// Starts it a little later, so that the first window comes first. Does nothing
// with --disable-background-networking.
void StartInBackground();
Status GetStatus();
base::CallbackListSubscription Observe(base::RepeatingClosure changed);
void SetAutomatic(bool automatic);
// Downloads an update that was found while automatic updates are off.
void Download();
// Copies the app to Applications, then quits and opens the copy. `failed` runs
// if there is no copy.
void MoveToApplications(base::OnceClosure failed);
#else
inline void StartInBackground() {}
inline Status GetStatus() {
  return {};
}
inline base::CallbackListSubscription Observe(base::RepeatingClosure) {
  return {};
}
inline void SetAutomatic(bool) {}
inline void Download() {}
inline void MoveToApplications(base::OnceClosure) {}
#endif

}  // namespace open_desktop::updates

#endif  // OPEN_UPDATES_H_
