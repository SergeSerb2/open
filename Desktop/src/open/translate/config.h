#ifndef OPEN_TRANSLATE_CONFIG_H_
#define OPEN_TRANSLATE_CONFIG_H_

#include <array>
#include <cstdint>

#include "url/gurl.h"

namespace open_desktop::translate {

// Command-line overrides accepted ONLY when the automation socket is enabled.
inline constexpr char kModelUrlSwitch[] = "open-translate-model-url";
inline constexpr char kPublicKeySwitch[] = "open-translate-public-key";
inline constexpr char kMinSerialSwitch[] = "open-translate-min-serial";

struct TranslateConfig {
  TranslateConfig();
  TranslateConfig(const TranslateConfig&);
  TranslateConfig& operator=(const TranslateConfig&);
  TranslateConfig(TranslateConfig&&);
  TranslateConfig& operator=(TranslateConfig&&);
  ~TranslateConfig();

  GURL model_base_url;
  std::array<uint8_t, 32> manifest_public_key{};
  uint64_t min_manifest_serial = 1;
  bool valid = false;
};

// Resolves model server URL and Ed25519 public key from Desktop/VERSIONS.
// When empty or invalid, `valid` is false and the entire feature stays hidden
// and makes zero network requests.
TranslateConfig GetConfig();

bool IsFeatureAvailable();

// Returns true when system physical memory is at least 16 GiB, allowing an
// English-pivoted pair to keep both models loaded in one worker (~530 MiB).
// Below 16 GiB, the engine runs the two legs one after the other.
bool AllowDualModelsInWorker();

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_CONFIG_H_
