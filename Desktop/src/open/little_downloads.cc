#include "open/little_downloads.h"

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/download_item_utils.h"
#include "open/panels.h"

namespace open_desktop {
LittleDownloads::LittleDownloads(Panel* panel) : panel_(panel) {
  manager_.Observe(panel->window()->GetProfile()->GetDownloadManager());
}

LittleDownloads::~LittleDownloads() = default;

void LittleDownloads::OnDownloadCreated(content::DownloadManager*, Item* item) {
  auto* contents = content::DownloadItemUtils::GetWebContents(item);
  auto* tab =
      contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
  if (tab && tab->GetBrowserWindowInterface() == panel_->window()) {
    items_.AddObservation(item);
    panel_->Update();
  }
}

void LittleDownloads::ManagerGoingDown(content::DownloadManager*) {
  items_.RemoveAllObservations();
  manager_.Reset();
}
void LittleDownloads::OnDownloadUpdated(Item*) {
  panel_->Update();
}
void LittleDownloads::OnDownloadDestroyed(Item* item) {
  items_.RemoveObservation(item);
  panel_->Update();
}
void LittleDownloads::OnDownloadRemoved(Item* item) {
  OnDownloadDestroyed(item);
}

void LittleDownloads::Activate(const std::string& action) {
  for (auto& source : items_.sources()) {
    auto* item = source.get();
    if (action == "reveal:" + item->GetGuid() &&
        item->GetState() == Item::COMPLETE) {
      item->ShowDownloadInShell();
      return;
    }
    if (action == "dismiss:" + item->GetGuid()) {
      items_.RemoveObservation(item);
      if (!item->IsDone())
        item->Cancel(true);
      panel_->Update();
      return;
    }
  }
}
}  // namespace open_desktop
