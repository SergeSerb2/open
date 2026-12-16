#ifndef OPEN_PANELS_H_
#define OPEN_PANELS_H_

#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/timer/timer.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "open/floating_view.h"
#include "open/welcome_import.h"
#include "chrome/browser/ui/webui/help/version_updater.h"

class PrefService;
class Profile;
namespace views {
class Widget;
}

namespace open_desktop {

class LittleDownloads;
using PanelItems = std::vector<mojom::PanelItemPtr>;
using PanelBase = FloatingPage<mojom::PanelHandler, mojom::PanelPage>;

class Panel : public PanelBase, public sessions::TabRestoreServiceObserver {
  METADATA_HEADER(Panel, FloatingView)
 public:
  Panel(Profile* profile, BrowserView* view, std::string kind);
  using RenderReply = mojom::PanelPage::ReadRenderedCallback;
  void Observe(mojo::PendingRemote<mojom::PanelPage> page) override;
  void ReadRendered(RenderReply reply);
  bool filtering() const { return !query_.empty(); }
  ~Panel() override;
  void Start();
  void Update() override;
  void SetSolidRects(std::vector<mojom::SolidRectPtr> rects) override;
  mojom::PanelModelPtr Model();
  const std::string& kind() const { return kind_; }
  const std::string& section() const { return section_; }
  bool customizing() const { return customizing_; }
  bool copied() const { return copied_.IsRunning(); }
  bool HasSection(const std::string& section) const;
  bool ChangeHidden(const std::string& section, bool hidden);
  bool SetLayout(const std::string& layout);
  void SetRecommended(bool enabled);
  void History(bool closed, base::OnceCallback<void(PanelItems)> callback);
  std::string Restore(const std::string& url);

  bool AcceleratorPressed(const ui::Accelerator& accelerator) override;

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

 private:
  PrefService* prefs() const;
  PanelItems Navigation() const;
  void QueryHistory();
  void CopyInfo();
  void RestartChanged();
  void CheckForUpdate();
  void UpdateStatus(VersionUpdater::Status status,
                    int progress,
                    bool,
                    bool,
                    const std::string&,
                    int64_t,
                    const std::u16string&);
  void FinishImport(std::optional<base::DictValue> data);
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
  bool block_ads_ = true;
  std::string accent_;
  void TabRestoreServiceChanged(sessions::TabRestoreService* service) override;
  void TabRestoreServiceDestroyed(
      sessions::TabRestoreService* service) override;
  void TabRestoreServiceLoaded(sessions::TabRestoreService* service) override;

  raw_ptr<Profile> profile_;
  std::vector<RenderReply> awaiting_page_;
  const std::string kind_;
  std::string section_;
  std::string query_;
  bool customizing_ = false;
  size_t step_ = 0;
  std::vector<uint32_t> essentials_;
  PanelItems history_;
  base::CancelableTaskTracker history_tracker_;
  raw_ptr<sessions::TabRestoreService> restore_ = nullptr;
  base::OneShotTimer copied_;
  PrefChangeRegistrar changes_;
  base::WeakPtrFactory<Panel> weak_{this};
};

// Browser-scoped overlays. Standalone dialogs belong to the profile.
class Panels {
 public:
  Panels(BrowserView* owner, views::View* host);
  ~Panels();
  Panel* Show(const std::string& kind);
  Panel* Find(const std::string& kind) const;
  Panel* overlay() const { return overlay_; }
  void Dismiss();
  bool ToggleLibrary(const std::string& section);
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
