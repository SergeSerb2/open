#ifndef OPEN_PANELS_H_
#define OPEN_PANELS_H_

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/download/public/common/download_item.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "content/public/browser/download_manager.h"
#include "chrome/browser/ui/webui/help/version_updater.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "open/floating_view.h"
#include "open/library_media.h"
#include "open/shortcuts.h"
#include "open/welcome_import.h"
#include "open/zen_import.h"

class PrefService;
class Profile;
namespace ui {
class LayerTreeOwner;
}
namespace viz {
class CopyOutputResult;
}
namespace views {
class Widget;
}

namespace open_desktop {

class LittleDownloads;
using PanelItems = std::vector<mojom::PanelItemPtr>;
using PanelBase = FloatingPage<mojom::PanelHandler, mojom::PanelPage>;

struct HistoryRow {
  std::string id;
  std::string url;
  std::string title;
  std::string host;
  std::string site_domain;
  int64_t timestamp_ms = 0;
  int visit_count = 1;
  bool is_closed = false;
  uint32_t closed_id = 0;
};

class Panel : public PanelBase,
              public sessions::TabRestoreServiceObserver,
              public content::DownloadManager::Observer,
              public download::DownloadItem::Observer,
              public BrowserCollectionObserver,
              public TabStripModelObserver,
              public ui::SelectFileDialog::Listener {
  METADATA_HEADER(Panel, FloatingView)
 public:
  Panel(Profile* profile, BrowserView* view, std::string kind);
  using RenderReply = mojom::PanelPage::ReadRenderedCallback;
  void OnRevealed() override;
  void OnConcealed() override;
  void ReadRendered(RenderReply reply);
  bool filtering() const { return !query_.empty(); }
  bool keep_open() const { return keep_open_; }
  int library_width() const { return library_width_; }
#if BUILDFLAG(IS_MAC)
  bool little_back() const { return little_back_; }
  int little_actions() const { return little_actions_; }
#endif
  ~Panel() override;
  void Start();
  // Turns the welcome surface into the import step alone.
  void ImportOnly();
  void Update() override;
  void SetSolidRects(std::vector<mojom::SolidRectPtr> rects) override;
  mojom::PanelModelPtr Model();
  const std::string& kind() const { return kind_; }
  const std::string& section() const { return section_; }
  bool settled() const { return settled_; }
  bool customizing() const { return customizing_; }
  bool copied() const { return copied_.IsRunning(); }
  bool HasSection(const std::string& section) const;
  void PrepareInitialSection(const std::string& section, bool allow_hidden);
  void ShowSectionTemporarily(const std::string& section);
  void SyncDownloadsViewer();
  bool ChangeHidden(const std::string& section, bool hidden);
  bool SetLayout(const std::string& layout);
  void SetRecommended(bool enabled);
  void History(bool closed, base::OnceCallback<void(PanelItems)> callback);
  std::string Restore(const std::string& url,
                      std::optional<int> closed_id = std::nullopt,
                      bool background = false);

  bool AcceleratorPressed(const ui::Accelerator& accelerator) override;
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;

  // mojom::PanelHandler
  void Dismiss() override;
  void SelectSection(const std::string& section) override;
  void Customize(bool enabled) override;
  void SetHidden(const std::string& section, bool hidden) override;
  void Filter(const std::string& query) override;
  void Activate(const std::string& id) override;
  void SelectLayout(const std::string& layout) override;
  void Advance(const std::vector<uint32_t>& essentials) override;
  void Back() override;
  void Land(LandCallback callback) override;
  void Command(const std::string& action,
               const std::string& payload,
               CommandCallback callback) override;
  void ReadMediaData(const std::string& path,
                     uint32_t max_dim,
                     ReadMediaDataCallback callback) override;

 private:
#if BUILDFLAG(IS_MAC)
  void FinishDialogReveal(bool timed_out);
#endif
  PrefService* prefs() const;
  PanelItems Navigation() const;
  std::string BuildLibraryPayload() const;
  tabs::TabInterface* FindLibraryTab(const std::string* id) const;
  std::string BuildSettingsPayload() const;
  void QueryHistory();
  void ArchiveChanged();
  void ScanMedia();
  void AttachDownloads();
  void CheckDefaultBrowser();
  void CopyInfo();
  void HandleLibraryCommand(const std::string& action,
                            const base::DictValue& data,
                            CommandCallback callback);
  void HandleArchiveCommand(const std::string& action,
                            const base::DictValue& data,
                            CommandCallback callback);
  void HandleSettingsCommand(const std::string& action,
                             const base::DictValue& data,
                             CommandCallback callback);
  void SelectDownloadFolder();
  bool IsSpellcheckLanguageSupported(
      const std::string& code,
      const base::flat_set<std::string>& hunspell_supported) const;
#if !BUILDFLAG(IS_MAC)
  std::vector<std::string> CollectSpellcheckLanguageCodes(
      const std::vector<std::string>& supported_preferred,
      const base::flat_set<std::string>& hunspell_supported) const;
  void SyncSingleSpellcheckDictionary(
      const std::vector<std::string>& spellcheck_codes,
      bool enabled);
#endif
#if BUILDFLAG(IS_WIN)
  void OnSpellcheckDictionariesInitialized();
#endif
  void RestartChanged();
  void CheckForUpdate();
  void Settle();
  void Portray();
  void PortrayWindow(const SkBitmap& page);
  void Portrayed(const SkBitmap& page,
                 const gfx::RectF& place,
                 float radius,
                 std::unique_ptr<viz::CopyOutputResult> result);
  void UpdateStatus(VersionUpdater::Status status,
                    int progress,
                    bool,
                    bool,
                    const std::string&,
                    int64_t,
                    const std::u16string&);
  void FinishImport(std::optional<base::DictValue> data);
  bool ZenSource() const;
  bool ZenSidebarAdded() const;
  void ReviewZen(std::optional<ZenProfile> profile);
  void ZenProgress(int done, int total);
  void FinishZen(ZenImportResult result);
  std::string ImportPayload() const;
  // Closes the welcome surface and shows the imported Space. Deletes this.
  void Leave();

  // sessions::TabRestoreServiceObserver
  void TabRestoreServiceChanged(sessions::TabRestoreService* service) override;
  void TabRestoreServiceDestroyed(
      sessions::TabRestoreService* service) override;
  void TabRestoreServiceLoaded(sessions::TabRestoreService* service) override;

  // content::DownloadManager::Observer
  void OnDownloadCreated(content::DownloadManager* manager,
                         download::DownloadItem* item) override;
  void ManagerGoingDown(content::DownloadManager* manager) override;

  // download::DownloadItem::Observer
  void OnDownloadUpdated(download::DownloadItem* download) override;
  void OnDownloadRemoved(download::DownloadItem* download) override;
  void OnDownloadDestroyed(download::DownloadItem* download) override;

  // BrowserCollectionObserver
  void OnBrowserCreated(BrowserWindowInterface* browser) override;
  void OnBrowserClosed(BrowserWindowInterface* browser) override;

  // TabStripModelObserver
  void OnTabStripModelDestroyed(TabStripModel* strip) override;
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void OnTabChangedAt(tabs::TabInterface* tab,
                      TabChangeType change_type) override;

  // ui::SelectFileDialog::Listener
  void FileSelected(const ui::SelectedFileInfo& file, int index) override;
  void FileSelectionCanceled() override;

  scoped_refptr<ui::SelectFileDialog> select_folder_dialog_;
#if BUILDFLAG(IS_WIN)
  bool win_dictionaries_initialized_ = false;
#endif

  std::unique_ptr<LittleDownloads> downloads_;
  std::unique_ptr<VersionUpdater> updater_;
  base::OneShotTimer update_hold_;
  base::TimeTicks checking_since_;
  std::string update_label_;
  std::string update_action_;
  std::vector<ImportSource> sources_;
  std::optional<size_t> source_;
  bool detecting_ = true;
  bool importing_ = false;
  bool imported_ = false;
  std::string import_error_;
  bool import_only_ = false;
  // Set while the person reviews what was found.
  std::optional<ZenProfile> zen_;
  ZenParts zen_parts_;
  std::unique_ptr<ZenImporter> zen_importer_;
  int zen_percent_ = 0;
  std::optional<ZenImportResult> zen_result_;
  bool block_ads_ = true;
  // The choices of the setup are in the window below it.
  bool settled_ = false;
  LandCallback landing_;
  std::unique_ptr<ui::LayerTreeOwner> portrait_;
  std::string accent_;

  raw_ptr<Profile> profile_;
  std::vector<RenderReply> awaiting_reveal_;
  const std::string kind_;
  std::string section_;
  std::string query_;
  bool customizing_ = false;
  bool keep_open_ = false;
  int library_width_ = 0;
#if BUILDFLAG(IS_MAC)
  bool little_back_ = false;
  int little_actions_ = 0;
#endif
  struct ContainerDeletion {
    std::string id;
    std::string token;
    std::vector<std::string> tab_ids;
  };
  std::optional<ContainerDeletion> pending_deletion_;
  struct ShortcutConfirmation {
    std::string token;
    ShortcutEdit edit;
  };
  std::optional<ShortcutConfirmation> pending_shortcut_;
  size_t step_ = 0;
  std::vector<uint32_t> essentials_;
  std::string history_sort_ = "date";
  int history_when_days_ = 0;  // 0 = default 120 days
  size_t history_limit_ = 100;
  bool history_has_more_ = false;
  // Tells the page when to ask for its rows again.
  int archive_revision_ = 0;
  base::CallbackListSubscription archive_changes_;
  std::vector<HistoryRow> history_rows_;
  base::CancelableTaskTracker history_query_tracker_;
  base::CancelableTaskTracker history_tracker_;
  raw_ptr<sessions::TabRestoreService> restore_ = nullptr;
  raw_ptr<content::DownloadManager> download_manager_ = nullptr;
  base::ScopedMultiSourceObservation<download::DownloadItem,
                                     download::DownloadItem::Observer>
      download_items_{this};
  std::set<raw_ptr<TabStripModel>> observed_strips_;
  base::ScopedObservation<ProfileBrowserCollection, BrowserCollectionObserver>
      browsers_{this};
  bool media_scanning_ = false;
  uint64_t media_scan_generation_ = 0;
  MediaScanResult media_scan_;
  std::set<std::string> scanned_media_paths_;
  bool started_ = false;
  bool is_default_browser_ = false;
  base::CallbackListSubscription spaces_sub_;
  base::CallbackListSubscription update_changes_;
  base::CallbackListSubscription protected_media_sub_;
  base::OneShotTimer copied_;
  PrefChangeRegistrar changes_;
  PrefChangeRegistrar local_changes_;
  base::WeakPtrFactory<Panel> weak_{this};
};

// Browser-scoped overlays. Standalone dialogs belong to the profile.
class Panels {
 public:
  Panels(BrowserView* owner, views::View* host);
  ~Panels();
  Panel* Show(const std::string& kind,
              const std::string& initial_section = "",
              bool allow_hidden = false);
  void ShowImport();
  Panel* Find(const std::string& kind) const;
  Panel* overlay() const { return overlay_; }
  int LibraryWidth() const;
  void Dismiss();
  bool ToggleLibrary(const std::string& section,
                     bool allow_hidden = false,
                     bool keep_open = false);
  void MaybeWelcome();
  bool Escape();
  void LayoutChanged();
  void TabChanged(content::WebContents* contents);

 private:
  raw_ptr<BrowserView> owner_;
  raw_ptr<views::View> host_;
  raw_ptr<Panel> overlay_ = nullptr;
  raw_ptr<Panel> little_ = nullptr;
  PrefChangeRegistrar changes_;
  base::WeakPtrFactory<Panels> weak_{this};
};

bool IsLibrarySection(Profile* profile, const std::string& section);
Panel* FindDialog(Profile* profile, const std::string& kind);
std::string AppVersion();
std::string EngineVersion();

}  // namespace open_desktop
#endif
