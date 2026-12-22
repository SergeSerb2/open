#ifndef OPEN_TRANSLATE_MODEL_STORE_H_
#define OPEN_TRANSLATE_MODEL_STORE_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "open/translate/backends.h"
#include "open/translate/manifest.h"

class Profile;

namespace network {
class SimpleURLLoader;
}  // namespace network

namespace open_desktop::translate {

// Registers TranslateModelStore as the profile ModelBackend factory.
// Call once during browser startup.
void RegisterModelBackend();

// Profile-scoped signed model manifest verifier, cookie-less downloader,
// disk store (<ProfilePath>/Translations/models/<pair>/<version>/), LRU quota
// manager, and model remover.
// - Manifests refresh when older than 7 days or on HTTP 404 of a model file,
//   only as part of a user-initiated action (bar opened, download, "always").
//   While a refresh runs or fails, the prior valid list remains in use.
//   Any list with `serial` smaller than the cached `serial` is rejected.
// - In Private windows, already-installed models are read read-only from the
//   original profile, and any downloads live under the regular profile's
//   Translations/private-<uuid>/ folder (deleted on close, and any crashed
//   private-* leftovers are deleted when the regular store is created).
class TranslateModelStore : public ModelBackend, public ProfileObserver {
 public:
  static std::unique_ptr<ModelBackend> Create(Profile* profile);

  explicit TranslateModelStore(Profile* profile);
  ~TranslateModelStore() override;

  TranslateModelStore(const TranslateModelStore&) = delete;
  TranslateModelStore& operator=(const TranslateModelStore&) = delete;

  // ModelBackend:
  void PlanPair(std::string_view source_lang,
                std::string_view target_lang,
                base::OnceCallback<void(PairPlan,
                                        mojom::TranslateErrorCode,
                                        std::string)> callback,
                bool user_initiated = true) override;

  uint64_t DownloadLegs(
      std::vector<std::string> legs,
      base::RepeatingCallback<void(uint64_t downloaded_bytes,
                                   uint64_t total_bytes)> on_progress,
      base::OnceCallback<void(mojom::TranslateErrorCode, std::string)> on_done)
      override;

  void CancelDownload(uint64_t download_id) override;

  void ReadInstalledModel(
      std::string_view pair,
      base::OnceCallback<void(mojom::TranslateModelBuffersPtr)> callback)
      override;

  void RemovePair(std::string_view pair,
                  base::OnceCallback<void(bool)> callback) override;

  void ListInstalled(
      base::OnceCallback<void(std::vector<InstalledModelInfo>)> callback)
      override;

  uint64_t CachedManifestSerialForTesting() const override;
  std::string LastManifestErrorForTesting() const override;

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

 private:
  struct CachedManifestData {
    CachedManifestData();
    CachedManifestData(CachedManifestData&&);
    CachedManifestData& operator=(CachedManifestData&&);
    ~CachedManifestData();

    Manifest manifest;
    base::Time fetched_at;
  };

  struct FileDownloadJob {
    FileDownloadJob();
    FileDownloadJob(const FileDownloadJob&);
    FileDownloadJob& operator=(const FileDownloadJob&);
    FileDownloadJob(FileDownloadJob&&);
    FileDownloadJob& operator=(FileDownloadJob&&);
    ~FileDownloadJob();

    std::string pair;
    std::string version;
    std::string gemm_precision;
    std::string kind;  // "model", "lex", or "vocab"
    ManifestFile spec;
    GURL url;
  };

  struct ActiveDownload {
    ActiveDownload();
    ~ActiveDownload();

    uint64_t id = 0;
    std::vector<std::string> legs;
    std::vector<FileDownloadJob> jobs;
    size_t current_job_index = 0;
    uint64_t total_compressed_bytes = 0;
    uint64_t completed_compressed_bytes = 0;
    bool refreshed_after_404 = false;
    // Temp compressed files downloaded for the current leg (3 files per leg).
    std::map<std::string, base::FilePath> leg_temp_files;
    std::unique_ptr<network::SimpleURLLoader> loader;
    base::RepeatingCallback<void(uint64_t, uint64_t)> on_progress;
    base::OnceCallback<void(mojom::TranslateErrorCode, std::string)> on_done;
  };

  using ManifestCallback =
      base::OnceCallback<void(mojom::TranslateErrorCode, std::string)>;

  struct ManifestWaiter {
    ManifestWaiter();
    ManifestWaiter(bool user_initiated, ManifestCallback callback);
    ManifestWaiter(ManifestWaiter&&);
    ManifestWaiter& operator=(ManifestWaiter&&);
    ~ManifestWaiter();

    bool user_initiated = false;
    ManifestCallback callback;
  };

  bool IsOffTheRecord() const;
  base::FilePath WritableRoot();
  base::FilePath ReadOnlyOriginalRoot() const;
  bool IsManifestStale() const;

  void EnsureManifest(bool user_initiated, ManifestCallback callback);
  void OnDiskManifestChecked(std::optional<CachedManifestData> cached);
  void CleanupOtrStorage();
  void FetchRemoteManifest(bool is_background_refresh,
                           ManifestCallback refresh_done);
  void OnManifestBodyFetched(uint64_t loader_id,
                             bool is_background_refresh,
                             ManifestCallback refresh_done,
                             std::optional<std::string> body);
  void OnManifestSigFetched(uint64_t loader_id,
                            bool is_background_refresh,
                            ManifestCallback refresh_done,
                            std::string manifest_body,
                            std::optional<std::string> sig_body);
  void FinishManifestWaiters(mojom::TranslateErrorCode error,
                             const std::string& detail);
  void MaybeStartBackgroundRefresh();
  void OnBackgroundRefreshDone(mojom::TranslateErrorCode error,
                               std::string detail);

  void ContinuePlanPair(
      std::string source_lang,
      std::string target_lang,
      base::OnceCallback<void(PairPlan,
                              mojom::TranslateErrorCode,
                              std::string)> callback,
      mojom::TranslateErrorCode manifest_error,
      std::string manifest_detail);
  void OnInstalledCheckForPlan(
      PairPlan plan,
      std::vector<ManifestModel> leg_models,
      base::OnceCallback<void(PairPlan,
                              mojom::TranslateErrorCode,
                              std::string)> callback,
      std::vector<bool> leg_installed);

  void StartDownloadAfterInstallCheck(uint64_t download_id,
                                      std::vector<ManifestModel> leg_models,
                                      std::vector<bool> leg_installed);
  void StartNextDownloadJob(uint64_t download_id);
  void OnFileDownloadProgress(uint64_t download_id, uint64_t current_bytes);
  void OnFileDownloaded(uint64_t download_id, base::FilePath temp_path);
  void OnManifestRefreshedAfter404(uint64_t download_id,
                                   mojom::TranslateErrorCode error,
                                   std::string detail);
  void OnLegVerifiedAndInstalled(uint64_t download_id,
                                 std::string pair,
                                 mojom::TranslateErrorCode error,
                                 std::string detail);
  void FinishDownload(uint64_t download_id,
                      mojom::TranslateErrorCode error,
                      std::string detail);

  raw_ptr<Profile> profile_;
  bool profile_shutting_down_ = false;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  base::FilePath regular_root_;
  base::FilePath otr_root_;
  std::string otr_dir_name_;

  std::optional<Manifest> manifest_;
  base::Time manifest_fetched_at_;
  bool checked_disk_manifest_ = false;
  bool loading_initial_manifest_ = false;
  bool refreshing_manifest_ = false;
  std::string last_manifest_error_;
  std::vector<ManifestWaiter> manifest_waiters_;

  uint64_t next_manifest_loader_id_ = 1;
  std::map<uint64_t, std::unique_ptr<network::SimpleURLLoader>>
      manifest_loaders_;

  uint64_t next_download_id_ = 1;
  std::map<uint64_t, std::unique_ptr<ActiveDownload>> active_downloads_;

  base::WeakPtrFactory<TranslateModelStore> weak_factory_{this};
};

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_MODEL_STORE_H_
