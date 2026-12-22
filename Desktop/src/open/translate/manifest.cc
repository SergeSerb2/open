#include "open/translate/manifest.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/base64.h"
#include "base/json/json_reader.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"
#include "url/origin.h"

namespace open_desktop::translate {
namespace {

constexpr size_t kEd25519SignatureBytes = 64;
constexpr uint64_t kMaxManifestSerial = (1ULL << 53) - 1;

bool IsValidLangCode(std::string_view code) {
  if (code.size() < 2 || code.size() > 3) {
    return false;
  }
  for (char c : code) {
    if (!base::IsAsciiLower(c)) {
      return false;
    }
  }
  return true;
}

bool DecodeSignature(std::string_view raw,
                     std::array<uint8_t, kEd25519SignatureBytes>* out) {
  if (raw.size() == kEd25519SignatureBytes) {
    base::span(*out).copy_from(base::as_byte_span(raw));
    return true;
  }
  const std::string_view trimmed =
      base::TrimWhitespaceASCII(raw, base::TRIM_ALL);
  std::optional<std::vector<uint8_t>> decoded = base::Base64Decode(trimmed);
  if (!decoded || decoded->size() != kEd25519SignatureBytes) {
    return false;
  }
  base::span(*out).copy_from(*decoded);
  return true;
}

std::optional<uint64_t> ReadPositiveInt(const base::DictValue& dict,
                                        std::string_view key,
                                        uint64_t max_value) {
  const base::Value* val = dict.Find(key);
  if (!val) {
    return std::nullopt;
  }
  double number = 0.0;
  if (val->is_int()) {
    number = static_cast<double>(val->GetInt());
  } else if (val->is_double()) {
    number = val->GetDouble();
  } else {
    return std::nullopt;
  }
  if (number <= 0.0 || number > static_cast<double>(max_value)) {
    return std::nullopt;
  }
  const uint64_t parsed = static_cast<uint64_t>(number);
  if (static_cast<double>(parsed) != number) {
    return std::nullopt;
  }
  return parsed;
}

std::optional<uint64_t> ReadBoundedUint64(const base::DictValue& dict,
                                          std::string_view key) {
  return ReadPositiveInt(dict, key, kMaxModelFileBytes);
}

bool ParseManifestFile(const base::DictValue& dict,
                       const GURL& base_url,
                       ManifestFile* out) {
  const std::string* path = dict.FindString("path");
  const std::string* comp_sha = dict.FindString("compressed_sha256");
  const std::string* uncomp_sha = dict.FindString("uncompressed_sha256");
  const auto comp_bytes = ReadBoundedUint64(dict, "compressed_bytes");
  const auto uncomp_bytes = ReadBoundedUint64(dict, "uncompressed_bytes");
  if (!path || !comp_sha || !uncomp_sha || !comp_bytes || !uncomp_bytes) {
    return false;
  }
  if (!ResolveManifestFileUrl(base_url, *path).is_valid()) {
    return false;
  }
  ManifestFile parsed;
  parsed.path = *path;
  parsed.compressed_bytes = *comp_bytes;
  parsed.uncompressed_bytes = *uncomp_bytes;
  if (!ParseSha256Hex(*comp_sha, &parsed.compressed_sha256) ||
      !ParseSha256Hex(*uncomp_sha, &parsed.uncompressed_sha256)) {
    return false;
  }
  *out = std::move(parsed);
  return true;
}

}  // namespace

ManifestModel::ManifestModel() = default;
ManifestModel::ManifestModel(const ManifestModel&) = default;
ManifestModel& ManifestModel::operator=(const ManifestModel&) = default;
ManifestModel::ManifestModel(ManifestModel&&) = default;
ManifestModel& ManifestModel::operator=(ManifestModel&&) = default;
ManifestModel::~ManifestModel() = default;

Manifest::Manifest() = default;
Manifest::Manifest(const Manifest&) = default;
Manifest& Manifest::operator=(const Manifest&) = default;
Manifest::Manifest(Manifest&&) = default;
Manifest& Manifest::operator=(Manifest&&) = default;
Manifest::~Manifest() = default;

bool IsValidPairCode(std::string_view pair) {
  if (pair.size() != 4) {
    return false;
  }
  for (char c : pair) {
    if (!base::IsAsciiLower(c)) {
      return false;
    }
  }
  return true;
}

bool IsValidVersionToken(std::string_view version) {
  if (version.empty() || version.size() > 64) {
    return false;
  }
  if (version == "." || version == ".." ||
      version.find("..") != std::string_view::npos) {
    return false;
  }
  for (char c : version) {
    if (!base::IsAsciiAlpha(c) && !base::IsAsciiDigit(c) && c != '.' &&
        c != '-' && c != '_') {
      return false;
    }
  }
  return true;
}

bool ParseSha256Hex(std::string_view hex, std::array<uint8_t, 32>* out) {
  if (hex.size() != 64) {
    return false;
  }
  std::vector<uint8_t> bytes;
  if (!base::HexStringToBytes(hex, &bytes) || bytes.size() != out->size()) {
    return false;
  }
  base::span(*out).copy_from(bytes);
  return true;
}

std::string FormatSha256Hex(base::span<const uint8_t, 32> digest) {
  return base::ToLowerASCII(base::HexEncode(digest));
}

GURL ResolveManifestFileUrl(const GURL& base_url,
                            std::string_view relative_path) {
  if (!base_url.is_valid() || relative_path.empty() ||
      relative_path.size() > 512) {
    return GURL();
  }
  if (relative_path.front() == '/' ||
      relative_path.find("://") != std::string_view::npos ||
      relative_path.find('\\') != std::string_view::npos ||
      relative_path.find("..") != std::string_view::npos ||
      relative_path.find('?') != std::string_view::npos ||
      relative_path.find('#') != std::string_view::npos) {
    return GURL();
  }
  GURL root = base_url;
  if (!root.path().empty() && root.path().back() != '/') {
    GURL::Replacements repl;
    std::string slashed = std::string(root.path()) + "/";
    repl.SetPathStr(slashed);
    root = root.ReplaceComponents(repl);
  }
  GURL resolved = root.Resolve(relative_path);
  if (!resolved.is_valid() ||
      !url::IsSameOriginWith(base_url, resolved)) {
    return GURL();
  }
  return resolved;
}

bool VerifyAndParseManifest(std::string_view manifest_bytes,
                            std::string_view raw_signature,
                            const TranslateConfig& config,
                            Manifest* out,
                            bool* signature_failed,
                            std::string* error,
                            uint64_t min_serial) {
  if (signature_failed) {
    *signature_failed = false;
  }
  if (!config.valid) {
    if (error) {
      *error = "Translation model server is not configured.";
    }
    return false;
  }

  std::array<uint8_t, kEd25519SignatureBytes> signature{};
  if (!DecodeSignature(raw_signature, &signature)) {
    if (signature_failed) {
      *signature_failed = true;
    }
    if (error) {
      *error = "Invalid translation manifest signature format.";
    }
    return false;
  }

  const crypto::keypair::PublicKey pubkey =
      crypto::keypair::PublicKey::FromEd25519PublicKey(
          config.manifest_public_key);
  if (!crypto::sign::Verify(crypto::sign::ED25519, pubkey,
                            base::as_byte_span(manifest_bytes), signature)) {
    if (signature_failed) {
      *signature_failed = true;
    }
    if (error) {
      *error = "Translation manifest signature verification failed.";
    }
    return false;
  }

  std::optional<base::DictValue> root =
      base::JSONReader::ReadDict(manifest_bytes, base::JSON_PARSE_RFC);
  if (!root) {
    if (error) {
      *error = "Translation manifest is not valid JSON.";
    }
    return false;
  }

  const std::optional<int> schema = root->FindInt("schema_version");
  if (!schema || *schema != 1) {
    if (error) {
      *error = "Unsupported translation manifest version.";
    }
    return false;
  }

  const std::optional<uint64_t> serial =
      ReadPositiveInt(*root, "serial", kMaxManifestSerial);
  if (!serial) {
    if (error) {
      *error = "Translation manifest is missing a valid serial number.";
    }
    return false;
  }
  if (*serial < min_serial) {
    if (signature_failed) {
      *signature_failed = true;
    }
    if (error) {
      *error = "Translation manifest is older than the cached list.";
    }
    return false;
  }

  Manifest parsed;
  parsed.schema_version = *schema;
  parsed.serial = *serial;

  if (const base::ListValue* langs = root->FindList("languages")) {
    for (const base::Value& entry : *langs) {
      const base::DictValue* dict = entry.GetIfDict();
      if (!dict) {
        continue;
      }
      const std::string* code = dict->FindString("code");
      const std::string* name = dict->FindString("name");
      if (!code || !name || !IsValidLangCode(*code) || name->empty()) {
        continue;
      }
      parsed.languages.push_back({*code, *name});
    }
  }

  const base::ListValue* models = root->FindList("models");
  if (!models) {
    if (error) {
      *error = "Translation manifest lists no models.";
    }
    return false;
  }

  for (const base::Value& entry : *models) {
    const base::DictValue* dict = entry.GetIfDict();
    if (!dict) {
      return false;
    }
    const std::string* pair = dict->FindString("pair");
    const std::string* from = dict->FindString("from");
    const std::string* to = dict->FindString("to");
    const std::string* version = dict->FindString("version");
    const std::string* precision = dict->FindString("gemm_precision");
    const base::DictValue* files = dict->FindDict("files");
    if (!pair || !from || !to || !version || !files) {
      if (error) {
        *error = "Translation manifest entry is missing required fields.";
      }
      return false;
    }
    if (!IsValidPairCode(*pair) || !IsValidLangCode(*from) ||
        !IsValidLangCode(*to) || *pair != (*from + *to) ||
        !IsValidVersionToken(*version)) {
      if (error) {
        *error = "Translation manifest contains an invalid model descriptor.";
      }
      return false;
    }
    const base::DictValue* model_dict = files->FindDict("model");
    const base::DictValue* lex_dict = files->FindDict("lex");
    const base::DictValue* vocab_dict = files->FindDict("vocab");
    if (!model_dict || !lex_dict || !vocab_dict) {
      if (error) {
        *error = "Translation manifest entry is missing model files.";
      }
      return false;
    }

    ManifestModel model;
    model.pair = *pair;
    model.from = *from;
    model.to = *to;
    model.version = *version;
    model.gemm_precision =
        (precision && !precision->empty()) ? *precision : "int8shiftAlphaAll";
    if (!ParseManifestFile(*model_dict, config.model_base_url, &model.model) ||
        !ParseManifestFile(*lex_dict, config.model_base_url, &model.lex) ||
        !ParseManifestFile(*vocab_dict, config.model_base_url, &model.vocab)) {
      if (error) {
        *error = "Translation manifest file metadata is invalid.";
      }
      return false;
    }
    parsed.models.emplace(model.pair, std::move(model));
  }

  *out = std::move(parsed);
  return true;
}

}  // namespace open_desktop::translate
