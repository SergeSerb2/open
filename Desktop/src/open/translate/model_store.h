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
// In Private windows, already-installed models are read read-only from the
// original profile, and any download lives only in a scoped temp folder that
// is deleted when the Private window closes.
class TranslateModelStore : public ModelBackend {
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
                                        std::string)> callback) override;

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

 private:
  struct FileDownloadJob {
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
    // Temp compressed files downloaded for the current leg (3 files per leg).
    std::map<std::string, base::FilePath> leg_temp_files;
    std::unique_ptr<network::SimpleURLLoader> loader;
    base::RepeatingCallback<void(uint64_t, uint64_t)> on_progress;
    base::OnceCallback<void(mojom::TranslateErrorCode, std::string)> on_done;
  };

  using ManifestCallback =
      base::OnceCallback<void(mojom::TranslateErrorCode, std::string)>;

  bool IsOffTheRecord() const;
  base::FilePath WritableRoot();
  base::FilePath ReadOnlyOriginalRoot() const;

  void EnsureManifest(ManifestCallback callback);
  void OnDiskManifestChecked(std::optional<Manifest> cached);
  void FetchRemoteManifest();
  void OnManifestBodyFetched(std::unique_ptr<network::SimpleURLLoader> loader,
                             std::optional<std::string> body);
  void OnManifestSigFetched(std::unique_ptr<network::SimpleURLLoader> loader,
                            std::string manifest_body,
                            std::optional<std::string> sig_body);
  void FinishManifestWaiters(mojom::TranslateErrorCode error,
                             const std::string& detail);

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

  void StartDownloadAfterInstallCheck(
      uint64_t download_id,
      std::vector<ManifestModel> leg_models,
      std::vector<bool> leg_installed);
  void StartNextDownloadJob(uint64_t download_id);
  void OnFileDownloadProgress(uint64_t download_id, uint64_t current_bytes);
  void OnFileDownloaded(uint64_t download_id, base::FilePath temp_path);
  void OnLegVerifiedAndInstalled(uint64_t download_id,
                                 std::string pair,
                                 mojom::TranslateErrorCode error,
                                 std::string detail);
  void FinishDownload(uint64_t download_id,
                      mojom::TranslateErrorCode error,
                      std::string detail);

  raw_ptr<Profile> profile_;
  base::FilePath regular_root_;
  base::FilePath otr_root_;

  std::optional<Manifest> manifest_;
  bool fetching_manifest_ = false;
  std::vector<ManifestCallback> manifest_waiters_;

  uint64_t next_download_id_ = 1;
  std::map<uint64_t, std::unique_ptr<ActiveDownload>> active_downloads_;

  base::WeakPtrFactory<TranslateModelStore> weak_factory_{this};
};

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_MODEL_STORE_H_
