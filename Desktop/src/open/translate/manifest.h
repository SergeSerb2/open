#ifndef OPEN_TRANSLATE_MANIFEST_H_
#define OPEN_TRANSLATE_MANIFEST_H_

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "open/translate/config.h"
#include "url/gurl.h"

namespace open_desktop::translate {

inline constexpr uint64_t kMaxModelFileBytes = 256ULL * 1024ULL * 1024ULL;

struct ManifestFile {
  std::string path;
  uint64_t compressed_bytes = 0;
  uint64_t uncompressed_bytes = 0;
  std::array<uint8_t, 32> compressed_sha256{};
  std::array<uint8_t, 32> uncompressed_sha256{};
};

struct ManifestModel {
  ManifestModel();
  ManifestModel(const ManifestModel&);
  ManifestModel& operator=(const ManifestModel&);
  ManifestModel(ManifestModel&&);
  ManifestModel& operator=(ManifestModel&&);
  ~ManifestModel();

  std::string pair;
  std::string from;
  std::string to;
  std::string version;
  std::string gemm_precision;
  ManifestFile model;
  ManifestFile lex;
  ManifestFile vocab;

  uint64_t total_compressed_bytes() const {
    return model.compressed_bytes + lex.compressed_bytes +
           vocab.compressed_bytes;
  }
  uint64_t total_uncompressed_bytes() const {
    return model.uncompressed_bytes + lex.uncompressed_bytes +
           vocab.uncompressed_bytes;
  }
};

struct ManifestLanguage {
  std::string code;
  std::string name;
};

struct Manifest {
  Manifest();
  Manifest(const Manifest&);
  Manifest& operator=(const Manifest&);
  Manifest(Manifest&&);
  Manifest& operator=(Manifest&&);
  ~Manifest();

  int schema_version = 0;
  uint64_t serial = 0;
  std::vector<ManifestLanguage> languages;
  std::map<std::string, ManifestModel> models;
};

bool IsValidPairCode(std::string_view pair);
bool IsValidVersionToken(std::string_view version);
bool ParseSha256Hex(std::string_view hex, std::array<uint8_t, 32>* out);
std::string FormatSha256Hex(base::span<const uint8_t, 32> digest);

// Resolves a relative manifest file path against `base_url` while enforcing
// same-origin and rejecting traversal, schemes, queries, or fragments.
GURL ResolveManifestFileUrl(const GURL& base_url,
                            std::string_view relative_path);

// Verifies the Ed25519 signature over the exact raw `manifest_bytes` against
// `config.manifest_public_key`, checks that `serial >= min_serial`, and parses
// & validates all fields.
// `raw_signature` may be 64 raw bytes or base64-encoded 64 bytes.
bool VerifyAndParseManifest(std::string_view manifest_bytes,
                            std::string_view raw_signature,
                            const TranslateConfig& config,
                            Manifest* out,
                            bool* signature_failed,
                            std::string* error,
                            uint64_t min_serial = 0);

}  // namespace open_desktop::translate

#endif  // OPEN_TRANSLATE_MANIFEST_H_
