#ifndef OPEN_TRANSLATE_BACKENDS_H_
#define OPEN_TRANSLATE_BACKENDS_H_

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "open/translate/translate.mojom.h"

class Profile;

namespace open_desktop::translate {

struct LanguageInfo {
  std::string code;
  std::string name;
};

struct PairPlan {
  PairPlan();
  PairPlan(const PairPlan&);
  PairPlan& operator=(const PairPlan&);
  PairPlan(PairPlan&&);
  PairPlan& operator=(PairPlan&&);
  ~PairPlan();

  bool supported = false;
  bool installed = false;
  bool using_pivot = false;
  // One entry for a direct pair (e.g. "fren") or two entries when pivoting
  // through English (e.g. "fren", "ende").
  std::vector<std::string> legs;
  // Exact compressed transfer size and uncompressed on-disk size of missing
  // legs, known from the signed manifest before downloading any model bytes.
  uint64_t download_bytes = 0;
  uint64_t disk_bytes = 0;
  std::vector<LanguageInfo> source_languages;
  std::vector<LanguageInfo> target_languages;
};

struct InstalledModelInfo {
  std::string pair;
  std::string version;
  uint64_t disk_bytes = 0;
  base::Time last_used;
};

// Profile-scoped model manifest verifier, downloader, and disk cache (Step C).
class ModelBackend {
 public:
  virtual ~ModelBackend() = default;

  virtual void PlanPair(
      std::string_view source_lang,
      std::string_view target_lang,
      base::OnceCallback<void(PairPlan,
                              mojom::TranslateErrorCode,
                              std::string)> callback,
      bool user_initiated = true) = 0;

  virtual uint64_t DownloadLegs(
      std::vector<std::string> legs,
      base::RepeatingCallback<void(uint64_t downloaded_bytes,
                                   uint64_t total_bytes)> on_progress,
      base::OnceCallback<void(mojom::TranslateErrorCode, std::string)>
          on_done) = 0;

  virtual void CancelDownload(uint64_t download_id) = 0;

  // Opens verified on-disk model files read-only and returns buffers for the
  // sandboxed engine renderer.
  virtual void ReadInstalledModel(
      std::string_view pair,
      base::OnceCallback<void(mojom::TranslateModelBuffersPtr)> callback) = 0;

  virtual void RemovePair(std::string_view pair,
                          base::OnceCallback<void(bool)> callback) = 0;

  virtual void ListInstalled(
      base::OnceCallback<void(std::vector<InstalledModelInfo>)> callback) = 0;

  virtual uint64_t CachedManifestSerialForTesting() const { return 0; }
  virtual std::string LastManifestErrorForTesting() const { return {}; }
};

// Profile-scoped sandboxed engine renderer host (Step B).
class EngineBackend {
 public:
  virtual ~EngineBackend() = default;

  virtual uint64_t TranslateBatch(
      std::vector<std::string> legs,
      std::vector<std::string> pieces,
      bool html_mode,
      base::OnceCallback<void(mojom::TranslateBatchResultPtr)> callback) = 0;

  virtual void CancelRequest(uint64_t request_id) = 0;
  virtual void CancelAll() = 0;
  virtual void TeardownNow() = 0;
  virtual bool SimulateCrashForTesting() { return false; }
};

using ModelBackendFactory = std::unique_ptr<ModelBackend> (*)(Profile*);
using EngineBackendFactory = std::unique_ptr<EngineBackend> (*)(Profile*);

void SetModelBackendFactory(ModelBackendFactory factory);
void SetEngineBackendFactory(EngineBackendFactory factory);

ModelBackend* GetModelBackend(Profile* profile);
EngineBackend* GetEngineBackend(Profile* profile);

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_BACKENDS_H_
