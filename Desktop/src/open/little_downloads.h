#ifndef OPEN_LITTLE_DOWNLOADS_H_
#define OPEN_LITTLE_DOWNLOADS_H_

#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "components/download/public/common/download_item.h"
#include "content/public/browser/download_manager.h"

namespace open_desktop {
class Panel;
class LittleDownloads : public content::DownloadManager::Observer,
                        public download::DownloadItem::Observer {
 public:
  explicit LittleDownloads(Panel* panel);
  ~LittleDownloads() override;
  const auto& items() const { return items_.sources(); }
  void Activate(const std::string& action);

 private:
  using Item = download::DownloadItem;
  void OnDownloadCreated(content::DownloadManager*, Item* item) override;
  void ManagerGoingDown(content::DownloadManager*) override;
  void OnDownloadUpdated(Item*) override;
  void OnDownloadDestroyed(Item*) override;
  void OnDownloadRemoved(Item*) override;

  raw_ptr<Panel> panel_;
  base::ScopedObservation<content::DownloadManager,
                          content::DownloadManager::Observer>
      manager_{this};
  base::ScopedMultiSourceObservation<Item, Item::Observer> items_{this};
};
}  // namespace open_desktop
#endif
