#include "open/translate/model_store.h"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "crypto/hash.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "net/base/load_flags.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "open/translate/config.h"
#include "open/translate/prefs.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/zlib/google/compression_utils.h"

namespace open_desktop::translate {
namespace {

constexpr size_t kMaxManifestBytes = 2 * 1024 * 1024;
constexpr size_t kMaxSignatureBytes = 512;
constexpr base::TimeDelta kManifestRefreshInterval = base::Days(7);

constexpr char kTranslationsDir[] = "Translations";
constexpr char kModelsSubdir[] = "models";
constexpr char kTempSubdir[] = "tmp";
constexpr char kPrivatePrefix[] = "private-";
constexpr char kMetaFileName[] = "meta.json";
constexpr char kModelFileName[] = "model.bin";
constexpr char kLexFileName[] = "lex.bin";
constexpr char kVocabFileName[] = "vocab.spm";
constexpr char kManifestCacheFile[] = "manifest.json";
constexpr char kManifestSigCacheFile[] = "manifest.json.sig";
constexpr char kManifestMetaCacheFile[] = "manifest_meta.json";
constexpr base::TimeDelta kManifestRequestTimeout = base::Seconds(30);
constexpr base::TimeDelta kFileDownloadTimeout = base::Minutes(30);

constexpr net::NetworkTrafficAnnotationTag kTranslateDownloadAnnotation =
    net::DefineNetworkTrafficAnnotation("open_translate_model_download", R"(
        semantics {
          sender: "Open On-Device Translation"
          description:
            "Downloads the signed translation model list and verified "
            "language model files chosen by the user for offline translation."
          trigger:
            "User requests on-device page translation or confirms downloading "
            "a language model."
          data: "None. No page content, URL, language history, cookies, or "
                "user identifiers are sent."
          destination: OTHER
          destination_other:
            "Static model host configured in Desktop/VERSIONS."
        }
        policy {
          cookies_allowed: NO
          setting: "Controlled by open.translate.enabled preference."
          policy_exception_justification: "Not implemented."
        })");

struct ActivePrivateDirs {
  base::Lock lock;
  std::set<std::string> names;
};

ActivePrivateDirs& GetActivePrivateDirs() {
  static base::NoDestructor<ActivePrivateDirs> instance;
  return *instance;
}

void RegisterActivePrivateDir(const std::string& name) {
  if (name.empty()) {
    return;
  }
  auto& active = GetActivePrivateDirs();
  base::AutoLock guard(active.lock);
  active.names.insert(name);
}

void UnregisterActivePrivateDir(const std::string& name) {
  if (name.empty()) {
    return;
  }
  auto& active = GetActivePrivateDirs();
  base::AutoLock guard(active.lock);
  active.names.erase(name);
}

std::set<std::string> SnapshotActivePrivateDirs() {
  auto& active = GetActivePrivateDirs();
  base::AutoLock guard(active.lock);
  return active.names;
}

void DeleteLeftoverPrivateDirsOnPool(const base::FilePath& regular_root) {
  if (regular_root.empty() || !base::DirectoryExists(regular_root)) {
    return;
  }
  const std::set<std::string> live = SnapshotActivePrivateDirs();
  base::FileEnumerator enumerator(regular_root, /*recursive=*/false,
                                  base::FileEnumerator::DIRECTORIES);
  for (base::FilePath dir = enumerator.Next(); !dir.empty();
       dir = enumerator.Next()) {
    const std::string name = dir.BaseName().AsUTF8Unsafe();
    if (!base::StartsWith(name, kPrivatePrefix, base::CompareCase::SENSITIVE)) {
      continue;
    }
    if (live.contains(name)) {
      continue;
    }
    base::DeletePathRecursively(dir);
  }
}

std::unique_ptr<network::ResourceRequest> CreateAnonymousRequest(
    const GURL& url) {
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url;
  request->method = "GET";
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  request->load_flags =
      net::LOAD_DISABLE_CACHE | net::LOAD_DO_NOT_SAVE_COOKIES;
  request->referrer = GURL();
  request->request_initiator = std::nullopt;
  return request;
}

GURL JoinBaseUrl(const GURL& base_url, std::string_view suffix) {
  return ResolveManifestFileUrl(base_url, suffix);
}

base::FilePath PairVersionDir(const base::FilePath& root,
                              std::string_view pair,
                              std::string_view version) {
  return root.AppendASCII(kModelsSubdir)
      .AppendASCII(pair)
      .AppendASCII(version);
}

struct StoredFileMeta {
  std::string filename;
  uint64_t bytes = 0;
  std::array<uint8_t, 32> sha256{};
};

struct StoredModelMeta {
  std::string pair;
  std::string version;
  std::string gemm_precision;
  uint64_t disk_bytes = 0;
  base::Time last_used;
  StoredFileMeta model;
  StoredFileMeta lex;
  StoredFileMeta vocab;
};

bool ParseStoredFileMeta(const base::DictValue* dict,
                         const char* filename,
                         StoredFileMeta* out) {
  if (!dict) {
    return false;
  }
  const std::string* sha = dict->FindString("sha256");
  const std::optional<double> bytes = dict->FindDouble("bytes");
  if (!sha || !bytes || *bytes <= 0 ||
      *bytes > static_cast<double>(kMaxModelFileBytes)) {
    return false;
  }
  StoredFileMeta meta;
  meta.filename = filename;
  meta.bytes = static_cast<uint64_t>(*bytes);
  if (!ParseSha256Hex(*sha, &meta.sha256)) {
    return false;
  }
  *out = std::move(meta);
  return true;
}

std::optional<StoredModelMeta> ReadMetaFile(const base::FilePath& version_dir) {
  std::string content;
  if (!base::ReadFileToStringWithMaxSize(
          version_dir.AppendASCII(kMetaFileName), &content, 64 * 1024)) {
    return std::nullopt;
  }
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(content, base::JSON_PARSE_RFC);
  if (!dict) {
    return std::nullopt;
  }
  const std::string* pair = dict->FindString("pair");
  const std::string* version = dict->FindString("version");
  const std::string* precision = dict->FindString("gemm_precision");
  const std::optional<double> last_used_ms = dict->FindDouble("last_used_ms");
  if (!pair || !version || !IsValidPairCode(*pair) ||
      !IsValidVersionToken(*version)) {
    return std::nullopt;
  }
  StoredModelMeta meta;
  meta.pair = *pair;
  meta.version = *version;
  meta.gemm_precision =
      (precision && !precision->empty()) ? *precision : "int8shiftAlphaAll";
  if (last_used_ms) {
    meta.last_used = base::Time::FromMillisecondsSinceUnixEpoch(
        static_cast<int64_t>(*last_used_ms));
  }
  if (!ParseStoredFileMeta(dict->FindDict("model"), kModelFileName,
                           &meta.model) ||
      !ParseStoredFileMeta(dict->FindDict("lex"), kLexFileName, &meta.lex) ||
      !ParseStoredFileMeta(dict->FindDict("vocab"), kVocabFileName,
                           &meta.vocab)) {
    return std::nullopt;
  }
  meta.disk_bytes = meta.model.bytes + meta.lex.bytes + meta.vocab.bytes;
  return meta;
}

bool WriteMetaFile(const base::FilePath& version_dir,
                   const StoredModelMeta& meta) {
  base::DictValue root;
  root.Set("pair", meta.pair);
  root.Set("version", meta.version);
  root.Set("gemm_precision", meta.gemm_precision);
  root.Set("last_used_ms",
           static_cast<double>(meta.last_used.InMillisecondsSinceUnixEpoch()));

  auto make_file_dict = [](const StoredFileMeta& fm) {
    base::DictValue d;
    d.Set("bytes", static_cast<double>(fm.bytes));
    d.Set("sha256", FormatSha256Hex(fm.sha256));
    return d;
  };
  root.Set("model", make_file_dict(meta.model));
  root.Set("lex", make_file_dict(meta.lex));
  root.Set("vocab", make_file_dict(meta.vocab));

  std::optional<std::string> json = base::WriteJson(root);
  if (!json) {
    return false;
  }
  return base::WriteFile(version_dir.AppendASCII(kMetaFileName), *json);
}

bool VerifyOnDiskFile(const base::FilePath& path,
                      uint64_t expected_bytes,
                      base::span<const uint8_t, 32> expected_sha256) {
  std::optional<int64_t> actual_size = base::GetFileSize(path);
  if (!actual_size || *actual_size < 0 ||
      static_cast<uint64_t>(*actual_size) != expected_bytes) {
    return false;
  }
  base::File file(path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  if (!file.IsValid()) {
    return false;
  }
  std::array<uint8_t, 32> actual_digest{};
  if (!crypto::hash::HashFile(crypto::hash::kSha256, &file, actual_digest)) {
    return false;
  }
  return std::equal(actual_digest.begin(), actual_digest.end(),
                    expected_sha256.begin());
}

bool IsModelInstalledInRoot(const base::FilePath& root,
                            const ManifestModel& model) {
  if (root.empty()) {
    return false;
  }
  const base::FilePath dir = PairVersionDir(root, model.pair, model.version);
  std::optional<StoredModelMeta> meta = ReadMetaFile(dir);
  if (!meta || meta->pair != model.pair || meta->version != model.version) {
    return false;
  }
  return VerifyOnDiskFile(dir.AppendASCII(kModelFileName),
                          model.model.uncompressed_bytes,
                          model.model.uncompressed_sha256) &&
         VerifyOnDiskFile(dir.AppendASCII(kLexFileName),
                          model.lex.uncompressed_bytes,
                          model.lex.uncompressed_sha256) &&
         VerifyOnDiskFile(dir.AppendASCII(kVocabFileName),
                          model.vocab.uncompressed_bytes,
                          model.vocab.uncompressed_sha256);
}

std::vector<bool> CheckLegsInstalledOnPool(
    const base::FilePath& primary_root,
    const base::FilePath& fallback_root,
    const std::vector<ManifestModel>& leg_models) {
  std::vector<bool> installed;
  installed.reserve(leg_models.size());
  for (const auto& model : leg_models) {
    const bool ok = IsModelInstalledInRoot(primary_root, model) ||
                    (!fallback_root.empty() &&
                     IsModelInstalledInRoot(fallback_root, model));
    installed.push_back(ok);
  }
  return installed;
}

base::Time ReadCachedManifestTime(const base::FilePath& root) {
  std::string meta_json;
  if (base::ReadFileToStringWithMaxSize(
          root.AppendASCII(kManifestMetaCacheFile), &meta_json, 4096)) {
    if (auto dict =
            base::JSONReader::ReadDict(meta_json, base::JSON_PARSE_RFC)) {
      if (auto ms = dict->FindDouble("fetched_at_ms")) {
        return base::Time::FromMillisecondsSinceUnixEpoch(
            static_cast<int64_t>(*ms));
      }
    }
  }
  base::File::Info info;
  if (base::GetFileInfo(root.AppendASCII(kManifestCacheFile), &info)) {
    return info.last_modified;
  }
  return base::Time();
}

void SaveCachedManifestOnPool(const base::FilePath& root,
                              const std::string& body,
                              const std::string& sig,
                              base::Time fetched_at) {
  if (root.empty() || !base::CreateDirectory(root)) {
    return;
  }
  base::WriteFile(root.AppendASCII(kManifestCacheFile), body);
  base::WriteFile(root.AppendASCII(kManifestSigCacheFile), sig);
  base::DictValue meta;
  meta.Set("fetched_at_ms",
           static_cast<double>(fetched_at.InMillisecondsSinceUnixEpoch()));
  if (auto json = base::WriteJson(meta)) {
    base::WriteFile(root.AppendASCII(kManifestMetaCacheFile), *json);
  }
}

bool VerifyDecompressAndWriteOne(const base::FilePath& gz_path,
                                 const ManifestFile& spec,
                                 const base::FilePath& dest_path,
                                 std::string* error) {
  std::optional<int64_t> comp_size = base::GetFileSize(gz_path);
  if (!comp_size || *comp_size < 0 ||
      static_cast<uint64_t>(*comp_size) != spec.compressed_bytes) {
    *error = "Downloaded model file size did not match signed manifest.";
    return false;
  }

  std::optional<std::vector<uint8_t>> compressed =
      base::ReadFileToBytes(gz_path);
  if (!compressed || compressed->size() != spec.compressed_bytes) {
    *error = "Could not read downloaded model file.";
    return false;
  }

  const std::array<uint8_t, 32> actual_comp_sha =
      crypto::hash::Sha256(*compressed);
  if (!std::equal(actual_comp_sha.begin(), actual_comp_sha.end(),
                  spec.compressed_sha256.begin())) {
    *error = "Compressed model checksum mismatch.";
    return false;
  }

  if (compression::GetUncompressedSize(*compressed) !=
      spec.uncompressed_bytes) {
    *error = "Uncompressed model size did not match signed manifest.";
    return false;
  }

  std::string uncompressed;
  if (!compression::GzipUncompress(*compressed, &uncompressed) ||
      uncompressed.size() != spec.uncompressed_bytes) {
    *error = "Failed to decompress model file.";
    return false;
  }

  const std::array<uint8_t, 32> actual_uncomp_sha =
      crypto::hash::Sha256(base::as_byte_span(uncompressed));
  if (!std::equal(actual_uncomp_sha.begin(), actual_uncomp_sha.end(),
                  spec.uncompressed_sha256.begin())) {
    *error = "Uncompressed model checksum mismatch.";
    return false;
  }

  if (!base::WriteFile(dest_path, uncompressed)) {
    *error = "Failed to store verified model file.";
    return false;
  }
  return true;
}

std::vector<InstalledModelInfo> ScanInstalledInRoot(
    const base::FilePath& root) {
  std::vector<InstalledModelInfo> out;
  if (root.empty()) {
    return out;
  }
  const base::FilePath models_dir = root.AppendASCII(kModelsSubdir);
  if (!base::DirectoryExists(models_dir)) {
    return out;
  }
  base::FileEnumerator pair_enum(models_dir, /*recursive=*/false,
                                 base::FileEnumerator::DIRECTORIES);
  for (base::FilePath pair_dir = pair_enum.Next(); !pair_dir.empty();
       pair_dir = pair_enum.Next()) {
    const std::string pair_name = pair_dir.BaseName().AsUTF8Unsafe();
    if (!IsValidPairCode(pair_name)) {
      continue;
    }
    base::FileEnumerator ver_enum(pair_dir, /*recursive=*/false,
                                  base::FileEnumerator::DIRECTORIES);
    for (base::FilePath ver_dir = ver_enum.Next(); !ver_dir.empty();
         ver_dir = ver_enum.Next()) {
      std::optional<StoredModelMeta> meta = ReadMetaFile(ver_dir);
      if (!meta || meta->pair != pair_name) {
        continue;
      }
      InstalledModelInfo info;
      info.pair = meta->pair;
      info.version = meta->version;
      info.disk_bytes = meta->disk_bytes;
      info.last_used = meta->last_used;
      out.push_back(std::move(info));
    }
  }
  return out;
}

void EnforceDiskQuotaOnPool(const base::FilePath& root,
                            uint64_t quota_bytes,
                            const std::set<std::string>& protected_pairs) {
  std::vector<InstalledModelInfo> installed = ScanInstalledInRoot(root);
  uint64_t total_bytes = 0;
  for (const auto& item : installed) {
    total_bytes += item.disk_bytes;
  }
  if (total_bytes <= quota_bytes) {
    return;
  }
  std::sort(installed.begin(), installed.end(),
            [](const InstalledModelInfo& a, const InstalledModelInfo& b) {
              return a.last_used < b.last_used;
            });
  for (const auto& item : installed) {
    if (total_bytes <= quota_bytes) {
      break;
    }
    if (protected_pairs.contains(item.pair)) {
      continue;
    }
    base::DeletePathRecursively(PairVersionDir(root, item.pair, item.version));
    total_bytes =
        (total_bytes > item.disk_bytes) ? (total_bytes - item.disk_bytes) : 0;
  }
}

struct InstallOutcome {
  mojom::TranslateErrorCode error = mojom::TranslateErrorCode::kNone;
  std::string detail;
};

InstallOutcome VerifyAndInstallLegOnPool(
    const base::FilePath& writable_root,
    const ManifestModel& model,
    const std::map<std::string, base::FilePath>& temp_files,
    uint64_t quota_bytes,
    const std::set<std::string>& protected_pairs) {
  auto cleanup_temps = [&temp_files]() {
    for (const auto& [_, path] : temp_files) {
      if (!path.empty()) {
        base::DeleteFile(path);
      }
    }
  };

  if (model.total_uncompressed_bytes() > quota_bytes) {
    cleanup_temps();
    return {mojom::TranslateErrorCode::kDiskQuotaExceeded,
            "Translation storage limit is too small for this language pack."};
  }

  const base::FilePath stage_dir =
      writable_root.AppendASCII(kTempSubdir)
          .AppendASCII("stage-" + model.pair + "-" +
                       base::Uuid::GenerateRandomV4().AsLowercaseString());
  if (!base::CreateDirectory(stage_dir)) {
    cleanup_temps();
    return {mojom::TranslateErrorCode::kUnknown,
            "Failed to create model staging directory."};
  }

  auto fail_cleanup = [&](mojom::TranslateErrorCode code, std::string msg) {
    base::DeletePathRecursively(stage_dir);
    cleanup_temps();
    return InstallOutcome{code, std::move(msg)};
  };

  auto find_temp = [&](const std::string& kind) -> base::FilePath {
    auto it = temp_files.find(kind);
    return it != temp_files.end() ? it->second : base::FilePath();
  };

  std::string err;
  if (!VerifyDecompressAndWriteOne(find_temp("model"), model.model,
                                   stage_dir.AppendASCII(kModelFileName),
                                   &err) ||
      !VerifyDecompressAndWriteOne(find_temp("lex"), model.lex,
                                   stage_dir.AppendASCII(kLexFileName),
                                   &err) ||
      !VerifyDecompressAndWriteOne(find_temp("vocab"), model.vocab,
                                   stage_dir.AppendASCII(kVocabFileName),
                                   &err)) {
    return fail_cleanup(mojom::TranslateErrorCode::kHashMismatch,
                        std::move(err));
  }

  StoredModelMeta meta;
  meta.pair = model.pair;
  meta.version = model.version;
  meta.gemm_precision = model.gemm_precision;
  meta.disk_bytes = model.total_uncompressed_bytes();
  meta.last_used = base::Time::Now();
  meta.model = {kModelFileName, model.model.uncompressed_bytes,
                model.model.uncompressed_sha256};
  meta.lex = {kLexFileName, model.lex.uncompressed_bytes,
              model.lex.uncompressed_sha256};
  meta.vocab = {kVocabFileName, model.vocab.uncompressed_bytes,
                model.vocab.uncompressed_sha256};
  if (!WriteMetaFile(stage_dir, meta)) {
    return fail_cleanup(mojom::TranslateErrorCode::kUnknown,
                        "Failed to write model metadata.");
  }

  const base::FilePath pair_dir =
      writable_root.AppendASCII(kModelsSubdir).AppendASCII(model.pair);
  if (!base::CreateDirectory(pair_dir)) {
    return fail_cleanup(mojom::TranslateErrorCode::kUnknown,
                        "Failed to create model directory.");
  }
  const base::FilePath final_dir = pair_dir.AppendASCII(model.version);
  if (base::DirectoryExists(final_dir)) {
    base::DeletePathRecursively(final_dir);
  }
  if (!base::Move(stage_dir, final_dir)) {
    return fail_cleanup(mojom::TranslateErrorCode::kUnknown,
                        "Failed to finalize model installation.");
  }

  base::FileEnumerator old_enum(pair_dir, /*recursive=*/false,
                                base::FileEnumerator::DIRECTORIES);
  for (base::FilePath entry = old_enum.Next(); !entry.empty();
       entry = old_enum.Next()) {
    if (entry != final_dir) {
      base::DeletePathRecursively(entry);
    }
  }

  cleanup_temps();
  EnforceDiskQuotaOnPool(writable_root, quota_bytes, protected_pairs);
  return {mojom::TranslateErrorCode::kNone, std::string()};
}

mojom::TranslateModelBuffersPtr ReadVerifiedModelFromDir(
    const base::FilePath& version_dir,
    const std::optional<ManifestModel>& expected_manifest_model,
    bool update_last_used) {
  std::optional<StoredModelMeta> meta = ReadMetaFile(version_dir);
  if (!meta) {
    return nullptr;
  }
  if (expected_manifest_model &&
      (meta->version != expected_manifest_model->version ||
       meta->model.sha256 !=
           expected_manifest_model->model.uncompressed_sha256 ||
       meta->lex.sha256 != expected_manifest_model->lex.uncompressed_sha256 ||
       meta->vocab.sha256 !=
           expected_manifest_model->vocab.uncompressed_sha256)) {
    return nullptr;
  }

  auto read_and_verify = [&](const StoredFileMeta& fm)
      -> std::optional<mojo_base::BigBuffer> {
    std::optional<std::vector<uint8_t>> bytes =
        base::ReadFileToBytes(version_dir.AppendASCII(fm.filename));
    if (!bytes || bytes->size() != fm.bytes) {
      return std::nullopt;
    }
    const std::array<uint8_t, 32> digest = crypto::hash::Sha256(*bytes);
    if (!std::equal(digest.begin(), digest.end(), fm.sha256.begin())) {
      return std::nullopt;
    }
    return mojo_base::BigBuffer(*bytes);
  };

  auto model_buf = read_and_verify(meta->model);
  auto lex_buf = read_and_verify(meta->lex);
  auto vocab_buf = read_and_verify(meta->vocab);
  if (!model_buf || !lex_buf || !vocab_buf) {
    return nullptr;
  }

  if (update_last_used) {
    meta->last_used = base::Time::Now();
    WriteMetaFile(version_dir, *meta);
  }

  return mojom::TranslateModelBuffers::New(
      std::move(*model_buf), std::move(*lex_buf), std::move(*vocab_buf),
      meta->gemm_precision);
}

mojom::TranslateModelBuffersPtr ReadInstalledModelOnPool(
    const base::FilePath& primary_root,
    const base::FilePath& fallback_root,
    const std::string& pair,
    const std::optional<ManifestModel>& expected,
    bool is_otr) {
  auto try_root = [&](const base::FilePath& root,
                      bool writable) -> mojom::TranslateModelBuffersPtr {
    if (root.empty()) {
      return nullptr;
    }
    if (expected) {
      return ReadVerifiedModelFromDir(
          PairVersionDir(root, pair, expected->version), expected, writable);
    }
    const base::FilePath pair_dir =
        root.AppendASCII(kModelsSubdir).AppendASCII(pair);
    if (!base::DirectoryExists(pair_dir)) {
      return nullptr;
    }
    base::FileEnumerator ver_enum(pair_dir, /*recursive=*/false,
                                  base::FileEnumerator::DIRECTORIES);
    for (base::FilePath ver_dir = ver_enum.Next(); !ver_dir.empty();
         ver_dir = ver_enum.Next()) {
      if (auto bufs =
              ReadVerifiedModelFromDir(ver_dir, std::nullopt, writable)) {
        return bufs;
      }
    }
    return nullptr;
  };

  if (auto bufs = try_root(primary_root, !is_otr)) {
    return bufs;
  }
  return try_root(fallback_root, /*writable=*/false);
}

bool RemovePairOnPool(const base::FilePath& root, const std::string& pair) {
  if (root.empty() || !IsValidPairCode(pair)) {
    return false;
  }
  const base::FilePath pair_dir =
      root.AppendASCII(kModelsSubdir).AppendASCII(pair);
  if (!base::DirectoryExists(pair_dir)) {
    return true;
  }
  return base::DeletePathRecursively(pair_dir);
}

std::vector<InstalledModelInfo> ListInstalledOnPool(
    const base::FilePath& primary_root,
    const base::FilePath& fallback_root) {
  std::map<std::string, InstalledModelInfo> merged;
  for (auto& info : ScanInstalledInRoot(fallback_root)) {
    merged.insert_or_assign(info.pair, std::move(info));
  }
  for (auto& info : ScanInstalledInRoot(primary_root)) {
    merged.insert_or_assign(info.pair, std::move(info));
  }
  std::vector<InstalledModelInfo> out;
  out.reserve(merged.size());
  for (auto& [_, info] : merged) {
    out.push_back(std::move(info));
  }
  return out;
}

}  // namespace

void RegisterModelBackend() {
  SetModelBackendFactory(&TranslateModelStore::Create);
}

// static
std::unique_ptr<ModelBackend> TranslateModelStore::Create(Profile* profile) {
  return std::make_unique<TranslateModelStore>(profile);
}

TranslateModelStore::CachedManifestData::CachedManifestData() = default;
TranslateModelStore::CachedManifestData::CachedManifestData(
    CachedManifestData&&) = default;
TranslateModelStore::CachedManifestData&
TranslateModelStore::CachedManifestData::operator=(CachedManifestData&&) =
    default;
TranslateModelStore::CachedManifestData::~CachedManifestData() = default;

TranslateModelStore::FileDownloadJob::FileDownloadJob() = default;
TranslateModelStore::FileDownloadJob::FileDownloadJob(const FileDownloadJob&) =
    default;
TranslateModelStore::FileDownloadJob&
TranslateModelStore::FileDownloadJob::operator=(const FileDownloadJob&) =
    default;
TranslateModelStore::FileDownloadJob::FileDownloadJob(FileDownloadJob&&) =
    default;
TranslateModelStore::FileDownloadJob&
TranslateModelStore::FileDownloadJob::operator=(FileDownloadJob&&) = default;
TranslateModelStore::FileDownloadJob::~FileDownloadJob() = default;

TranslateModelStore::ManifestWaiter::ManifestWaiter() = default;
TranslateModelStore::ManifestWaiter::ManifestWaiter(bool user_initiated_arg,
                                                    ManifestCallback cb)
    : user_initiated(user_initiated_arg), callback(std::move(cb)) {}
TranslateModelStore::ManifestWaiter::ManifestWaiter(ManifestWaiter&&) = default;
TranslateModelStore::ManifestWaiter&
TranslateModelStore::ManifestWaiter::operator=(ManifestWaiter&&) = default;
TranslateModelStore::ManifestWaiter::~ManifestWaiter() = default;

TranslateModelStore::ActiveDownload::ActiveDownload() = default;
TranslateModelStore::ActiveDownload::~ActiveDownload() {
  loader.reset();
  for (const auto& [_, path] : leg_temp_files) {
    if (!path.empty()) {
      base::ThreadPool::PostTask(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
          base::BindOnce([](base::FilePath p) { base::DeleteFile(p); }, path));
    }
  }
}

TranslateModelStore::TranslateModelStore(Profile* profile) : profile_(profile) {
  if (!profile_) {
    return;
  }
  profile_observation_.Observe(profile_);
  if (!profile_->IsOffTheRecord()) {
    regular_root_ = profile_->GetPath().AppendASCII(kTranslationsDir);
    // Clean up any leftover private-* folders from crashed Private windows.
    base::ThreadPool::PostTask(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
        base::BindOnce(&DeleteLeftoverPrivateDirsOnPool, regular_root_));
  } else if (Profile* original = profile_->GetOriginalProfile()) {
    otr_dir_name_ =
        kPrivatePrefix + base::Uuid::GenerateRandomV4().AsLowercaseString();
    otr_root_ = original->GetPath()
                    .AppendASCII(kTranslationsDir)
                    .AppendASCII(otr_dir_name_);
    RegisterActivePrivateDir(otr_dir_name_);
  }
}

TranslateModelStore::~TranslateModelStore() {
  profile_shutting_down_ = true;
  profile_observation_.Reset();
  manifest_loaders_.clear();
  active_downloads_.clear();
  CleanupOtrStorage();
}

void TranslateModelStore::OnProfileWillBeDestroyed(Profile* profile) {
  if (profile != profile_) {
    return;
  }
  profile_shutting_down_ = true;
  profile_observation_.Reset();
  manifest_loaders_.clear();
  auto downloads = std::move(active_downloads_);
  active_downloads_.clear();
  for (auto& [_, dl] : downloads) {
    if (!dl) {
      continue;
    }
    dl->loader.reset();
    if (dl->on_done) {
      std::move(dl->on_done)
          .Run(mojom::TranslateErrorCode::kCancelled, std::string());
    }
  }
  FinishManifestWaiters(mojom::TranslateErrorCode::kCancelled, std::string());
  CleanupOtrStorage();
  weak_factory_.InvalidateWeakPtrs();
  profile_ = nullptr;
}

void TranslateModelStore::CleanupOtrStorage() {
  if (!otr_dir_name_.empty()) {
    UnregisterActivePrivateDir(otr_dir_name_);
    otr_dir_name_.clear();
  }
  if (!otr_root_.empty()) {
    base::FilePath temp_path = std::move(otr_root_);
    otr_root_.clear();
    base::ThreadPool::PostTask(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
        base::BindOnce(
            [](base::FilePath p) { base::DeletePathRecursively(p); },
            std::move(temp_path)));
  }
}

bool TranslateModelStore::IsOffTheRecord() const {
  return profile_ && profile_->IsOffTheRecord();
}

base::FilePath TranslateModelStore::WritableRoot() {
  return IsOffTheRecord() ? otr_root_ : regular_root_;
}

base::FilePath TranslateModelStore::ReadOnlyOriginalRoot() const {
  if (!profile_ || !profile_->IsOffTheRecord()) {
    return base::FilePath();
  }
  Profile* original = profile_->GetOriginalProfile();
  if (!original) {
    return base::FilePath();
  }
  return original->GetPath().AppendASCII(kTranslationsDir);
}

bool TranslateModelStore::IsManifestStale() const {
  if (!manifest_) {
    return true;
  }
  if (manifest_fetched_at_.is_null()) {
    return true;
  }
  return (base::Time::Now() - manifest_fetched_at_) >= kManifestRefreshInterval;
}

uint64_t TranslateModelStore::CachedManifestSerialForTesting() const {
  return manifest_ ? manifest_->serial : 0;
}

std::string TranslateModelStore::LastManifestErrorForTesting() const {
  return last_manifest_error_;
}

void TranslateModelStore::PlanPair(
    std::string_view source_lang,
    std::string_view target_lang,
    base::OnceCallback<void(PairPlan,
                            mojom::TranslateErrorCode,
                            std::string)> callback,
    bool user_initiated) {
  if (profile_shutting_down_ || !profile_ || !IsFeatureAvailable()) {
    std::move(callback).Run(PairPlan{},
                            mojom::TranslateErrorCode::kFeatureDisabled,
                            "Translation is not configured.");
    return;
  }
  EnsureManifest(user_initiated,
                 base::BindOnce(&TranslateModelStore::ContinuePlanPair,
                                weak_factory_.GetWeakPtr(),
                                std::string(source_lang),
                                std::string(target_lang), std::move(callback)));
}

uint64_t TranslateModelStore::DownloadLegs(
    std::vector<std::string> legs,
    base::RepeatingCallback<void(uint64_t, uint64_t)> on_progress,
    base::OnceCallback<void(mojom::TranslateErrorCode, std::string)> on_done) {
  const uint64_t id = next_download_id_++;
  if (profile_shutting_down_ || !profile_ || !IsFeatureAvailable()) {
    std::move(on_done).Run(mojom::TranslateErrorCode::kFeatureDisabled,
                           "Translation is not configured.");
    return id;
  }
  const TranslateConfig config = GetConfig();
  if (!manifest_ || !config.valid || legs.empty()) {
    std::move(on_done).Run(mojom::TranslateErrorCode::kUnsupportedPair,
                           "Translation model list is not ready.");
    return id;
  }

  // Trigger a background manifest refresh if the cached list is >7 days old
  // while continuing with the current valid list.
  if (IsManifestStale()) {
    MaybeStartBackgroundRefresh();
  }

  auto dl = std::make_unique<ActiveDownload>();
  dl->id = id;
  dl->legs = legs;
  dl->on_progress = std::move(on_progress);
  dl->on_done = std::move(on_done);

  std::vector<ManifestModel> leg_models;
  leg_models.reserve(legs.size());
  for (const std::string& pair : legs) {
    auto it = manifest_->models.find(pair);
    if (it == manifest_->models.end()) {
      std::move(dl->on_done)
          .Run(mojom::TranslateErrorCode::kUnsupportedPair,
               "Requested language pack is not in the signed manifest.");
      return id;
    }
    leg_models.push_back(it->second);
  }

  active_downloads_.emplace(id, std::move(dl));
  const base::FilePath primary = WritableRoot();
  const base::FilePath fallback = ReadOnlyOriginalRoot();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&CheckLegsInstalledOnPool, primary, fallback, leg_models),
      base::BindOnce(&TranslateModelStore::StartDownloadAfterInstallCheck,
                     weak_factory_.GetWeakPtr(), id, std::move(leg_models)));
  return id;
}

void TranslateModelStore::CancelDownload(uint64_t download_id) {
  auto it = active_downloads_.find(download_id);
  if (it == active_downloads_.end()) {
    return;
  }
  auto dl = std::move(it->second);
  active_downloads_.erase(it);
  dl->loader.reset();
  if (dl->on_done) {
    std::move(dl->on_done)
        .Run(mojom::TranslateErrorCode::kCancelled, std::string());
  }
}

void TranslateModelStore::ReadInstalledModel(
    std::string_view pair,
    base::OnceCallback<void(mojom::TranslateModelBuffersPtr)> callback) {
  if (profile_shutting_down_ || !profile_ || !IsFeatureAvailable() ||
      !IsValidPairCode(pair)) {
    std::move(callback).Run(nullptr);
    return;
  }
  std::optional<ManifestModel> expected;
  if (manifest_) {
    auto it = manifest_->models.find(std::string(pair));
    if (it != manifest_->models.end()) {
      expected = it->second;
    }
  }
  const base::FilePath primary = WritableRoot();
  const base::FilePath fallback = ReadOnlyOriginalRoot();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ReadInstalledModelOnPool, primary, fallback,
                     std::string(pair), std::move(expected), IsOffTheRecord()),
      std::move(callback));
}

void TranslateModelStore::RemovePair(std::string_view pair,
                                     base::OnceCallback<void(bool)> callback) {
  if (profile_shutting_down_ || !profile_ || !IsValidPairCode(pair)) {
    std::move(callback).Run(false);
    return;
  }
  const base::FilePath target_root = WritableRoot();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&RemovePairOnPool, target_root, std::string(pair)),
      std::move(callback));
}

void TranslateModelStore::ListInstalled(
    base::OnceCallback<void(std::vector<InstalledModelInfo>)> callback) {
  if (profile_shutting_down_ || !profile_) {
    std::move(callback).Run({});
    return;
  }
  const base::FilePath primary = WritableRoot();
  const base::FilePath fallback = ReadOnlyOriginalRoot();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ListInstalledOnPool, primary, fallback),
      std::move(callback));
}

void TranslateModelStore::EnsureManifest(bool user_initiated,
                                         ManifestCallback callback) {
  if (manifest_) {
    if (user_initiated && IsManifestStale()) {
      MaybeStartBackgroundRefresh();
    }
    std::move(callback).Run(mojom::TranslateErrorCode::kNone, std::string());
    return;
  }

  manifest_waiters_.push_back({user_initiated, std::move(callback)});
  if (loading_initial_manifest_) {
    return;
  }
  loading_initial_manifest_ = true;

  const TranslateConfig config = GetConfig();
  if (!config.valid) {
    FinishManifestWaiters(mojom::TranslateErrorCode::kFeatureDisabled,
                          "Translation is not configured.");
    return;
  }

  if (!checked_disk_manifest_) {
    const base::FilePath cache_root =
        IsOffTheRecord() ? ReadOnlyOriginalRoot() : regular_root_;
    if (!cache_root.empty()) {
      base::ThreadPool::PostTaskAndReplyWithResult(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
          base::BindOnce(
              [](const base::FilePath& root, const TranslateConfig& cfg)
                  -> std::optional<CachedManifestData> {
                std::string body;
                std::string sig;
                if (!base::ReadFileToStringWithMaxSize(
                        root.AppendASCII(kManifestCacheFile), &body,
                        kMaxManifestBytes) ||
                    !base::ReadFileToStringWithMaxSize(
                        root.AppendASCII(kManifestSigCacheFile), &sig,
                        kMaxSignatureBytes)) {
                  return std::nullopt;
                }
                Manifest parsed;
                bool sig_failed = false;
                std::string err;
                if (!VerifyAndParseManifest(body, sig, cfg, &parsed,
                                            &sig_failed, &err,
                                            cfg.min_manifest_serial)) {
                  return std::nullopt;
                }
                CachedManifestData data;
                data.manifest = std::move(parsed);
                data.fetched_at = ReadCachedManifestTime(root);
                return data;
              },
              cache_root, config),
          base::BindOnce(&TranslateModelStore::OnDiskManifestChecked,
                         weak_factory_.GetWeakPtr()));
      return;
    }
    checked_disk_manifest_ = true;
  }

  // No cached manifest on disk. Fetch remotely only if at least one waiter
  // came from a user-initiated action (bar opened, download, or "always").
  const bool any_user_initiated =
      std::any_of(manifest_waiters_.begin(), manifest_waiters_.end(),
                  [](const ManifestWaiter& w) { return w.user_initiated; });
  if (!any_user_initiated) {
    FinishManifestWaiters(mojom::TranslateErrorCode::kNone, std::string());
    return;
  }
  FetchRemoteManifest(/*is_background_refresh=*/false, ManifestCallback());
}

void TranslateModelStore::OnDiskManifestChecked(
    std::optional<CachedManifestData> cached) {
  checked_disk_manifest_ = true;
  const bool any_user_initiated =
      std::any_of(manifest_waiters_.begin(), manifest_waiters_.end(),
                  [](const ManifestWaiter& w) { return w.user_initiated; });
  if (cached) {
    manifest_ = std::move(cached->manifest);
    manifest_fetched_at_ = cached->fetched_at;
    auto self = weak_factory_.GetWeakPtr();
    FinishManifestWaiters(mojom::TranslateErrorCode::kNone, std::string());
    if (!self || profile_shutting_down_) {
      return;
    }
    if (any_user_initiated && IsManifestStale()) {
      MaybeStartBackgroundRefresh();
    }
    return;
  }
  if (!any_user_initiated) {
    FinishManifestWaiters(mojom::TranslateErrorCode::kNone, std::string());
    return;
  }
  FetchRemoteManifest(/*is_background_refresh=*/false, ManifestCallback());
}

void TranslateModelStore::MaybeStartBackgroundRefresh() {
  if (refreshing_manifest_ || !manifest_) {
    return;
  }
  refreshing_manifest_ = true;
  FetchRemoteManifest(
      /*is_background_refresh=*/true,
      base::BindOnce(&TranslateModelStore::OnBackgroundRefreshDone,
                     weak_factory_.GetWeakPtr()));
}

void TranslateModelStore::OnBackgroundRefreshDone(
    mojom::TranslateErrorCode error,
    std::string detail) {
  refreshing_manifest_ = false;
  if (error != mojom::TranslateErrorCode::kNone) {
    last_manifest_error_ = std::move(detail);
  } else {
    last_manifest_error_.clear();
  }
}

void TranslateModelStore::FetchRemoteManifest(bool is_background_refresh,
                                              ManifestCallback refresh_done) {
  if (profile_shutting_down_ || !profile_) {
    if (is_background_refresh) {
      if (refresh_done) {
        std::move(refresh_done)
            .Run(mojom::TranslateErrorCode::kCancelled, std::string());
      }
    } else {
      FinishManifestWaiters(mojom::TranslateErrorCode::kCancelled,
                            std::string());
    }
    return;
  }
  const TranslateConfig config = GetConfig();
  if (!config.valid || !g_browser_process ||
      !g_browser_process->shared_url_loader_factory()) {
    const std::string err = "Unable to fetch translation model list.";
    if (is_background_refresh) {
      if (refresh_done) {
        std::move(refresh_done)
            .Run(mojom::TranslateErrorCode::kOfflineOrNetwork, err);
      }
    } else {
      FinishManifestWaiters(mojom::TranslateErrorCode::kOfflineOrNetwork, err);
    }
    return;
  }
  const GURL manifest_url = JoinBaseUrl(config.model_base_url, "manifest.json");
  if (!manifest_url.is_valid()) {
    const std::string err = "Invalid translation model server address.";
    if (is_background_refresh) {
      if (refresh_done) {
        std::move(refresh_done)
            .Run(mojom::TranslateErrorCode::kFeatureDisabled, err);
      }
    } else {
      FinishManifestWaiters(mojom::TranslateErrorCode::kFeatureDisabled, err);
    }
    return;
  }

  auto loader = network::SimpleURLLoader::Create(
      CreateAnonymousRequest(manifest_url), kTranslateDownloadAnnotation);
  loader->SetTimeoutDuration(kManifestRequestTimeout);
  network::SimpleURLLoader* raw_loader = loader.get();
  const uint64_t loader_id = next_manifest_loader_id_++;
  manifest_loaders_.emplace(loader_id, std::move(loader));
  raw_loader->DownloadToString(
      g_browser_process->shared_url_loader_factory().get(),
      base::BindOnce(&TranslateModelStore::OnManifestBodyFetched,
                     weak_factory_.GetWeakPtr(), loader_id,
                     is_background_refresh, std::move(refresh_done)),
      kMaxManifestBytes);
}

void TranslateModelStore::OnManifestBodyFetched(
    uint64_t loader_id,
    bool is_background_refresh,
    ManifestCallback refresh_done,
    std::optional<std::string> body) {
  manifest_loaders_.erase(loader_id);
  if (profile_shutting_down_ || !profile_) {
    return;
  }
  if (!body || body->empty()) {
    const std::string err = "Could not download translation model list.";
    if (is_background_refresh) {
      if (refresh_done) {
        std::move(refresh_done)
            .Run(mojom::TranslateErrorCode::kOfflineOrNetwork, err);
      }
    } else {
      FinishManifestWaiters(mojom::TranslateErrorCode::kOfflineOrNetwork, err);
    }
    return;
  }
  const TranslateConfig config = GetConfig();
  const GURL sig_url = JoinBaseUrl(config.model_base_url, "manifest.json.sig");
  if (!config.valid || !sig_url.is_valid() || !g_browser_process ||
      !g_browser_process->shared_url_loader_factory()) {
    const std::string err = "Translation model server is not configured.";
    if (is_background_refresh) {
      if (refresh_done) {
        std::move(refresh_done)
            .Run(mojom::TranslateErrorCode::kFeatureDisabled, err);
      }
    } else {
      FinishManifestWaiters(mojom::TranslateErrorCode::kFeatureDisabled, err);
    }
    return;
  }

  auto sig_loader = network::SimpleURLLoader::Create(
      CreateAnonymousRequest(sig_url), kTranslateDownloadAnnotation);
  sig_loader->SetTimeoutDuration(kManifestRequestTimeout);
  network::SimpleURLLoader* raw_sig_loader = sig_loader.get();
  const uint64_t sig_loader_id = next_manifest_loader_id_++;
  manifest_loaders_.emplace(sig_loader_id, std::move(sig_loader));
  raw_sig_loader->DownloadToString(
      g_browser_process->shared_url_loader_factory().get(),
      base::BindOnce(&TranslateModelStore::OnManifestSigFetched,
                     weak_factory_.GetWeakPtr(), sig_loader_id,
                     is_background_refresh, std::move(refresh_done),
                     std::move(*body)),
      kMaxSignatureBytes);
}

void TranslateModelStore::OnManifestSigFetched(
    uint64_t loader_id,
    bool is_background_refresh,
    ManifestCallback refresh_done,
    std::string manifest_body,
    std::optional<std::string> sig_body) {
  manifest_loaders_.erase(loader_id);
  if (profile_shutting_down_ || !profile_) {
    return;
  }
  auto report_result = [&](mojom::TranslateErrorCode code,
                           const std::string& msg) {
    if (code != mojom::TranslateErrorCode::kNone) {
      last_manifest_error_ = msg;
    } else {
      last_manifest_error_.clear();
    }
    if (is_background_refresh) {
      if (refresh_done) {
        std::move(refresh_done).Run(code, msg);
      }
    } else {
      FinishManifestWaiters(code, msg);
    }
  };

  if (!sig_body || sig_body->empty()) {
    report_result(mojom::TranslateErrorCode::kSignatureInvalid,
                  "Could not download translation manifest signature.");
    return;
  }

  const TranslateConfig config = GetConfig();
  const uint64_t min_serial =
      std::max(config.min_manifest_serial,
               manifest_ ? manifest_->serial : uint64_t{1});
  Manifest parsed;
  bool sig_failed = false;
  std::string err;
  if (!VerifyAndParseManifest(manifest_body, *sig_body, config, &parsed,
                              &sig_failed, &err, min_serial)) {
    report_result(sig_failed ? mojom::TranslateErrorCode::kSignatureInvalid
                             : mojom::TranslateErrorCode::kUnknown,
                  err);
    return;
  }

  manifest_ = std::move(parsed);
  manifest_fetched_at_ = base::Time::Now();

  // Cache verified manifest on disk for regular profiles only.
  if (!IsOffTheRecord() && !regular_root_.empty()) {
    base::ThreadPool::PostTask(
        // The saved serial keeps an older signed list out after a restart.
        FROM_HERE,
        {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
         base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
        base::BindOnce(&SaveCachedManifestOnPool, regular_root_,
                       std::move(manifest_body), std::move(*sig_body),
                       manifest_fetched_at_));
  }

  report_result(mojom::TranslateErrorCode::kNone, std::string());
}

void TranslateModelStore::FinishManifestWaiters(
    mojom::TranslateErrorCode error,
    const std::string& detail) {
  loading_initial_manifest_ = false;
  if (error != mojom::TranslateErrorCode::kNone) {
    last_manifest_error_ = detail;
  }
  auto self = weak_factory_.GetWeakPtr();
  auto waiters = std::move(manifest_waiters_);
  manifest_waiters_.clear();
  for (auto& waiter : waiters) {
    if (waiter.callback) {
      std::move(waiter.callback).Run(error, detail);
      if (!self) {
        return;
      }
    }
  }
}

void TranslateModelStore::ContinuePlanPair(
    std::string source_lang,
    std::string target_lang,
    base::OnceCallback<void(PairPlan,
                            mojom::TranslateErrorCode,
                            std::string)> callback,
    mojom::TranslateErrorCode manifest_error,
    std::string manifest_detail) {
  if (manifest_error != mojom::TranslateErrorCode::kNone) {
    std::move(callback).Run(PairPlan{}, manifest_error,
                            std::move(manifest_detail));
    return;
  }
  if (!manifest_) {
    // Passive page detection without a cached manifest: stay quiet with zero
    // network requests until the person opens the bar or triggers translate.
    std::move(callback).Run(PairPlan{}, mojom::TranslateErrorCode::kNone,
                            std::string());
    return;
  }

  PairPlan plan;
  for (const auto& lang : manifest_->languages) {
    plan.source_languages.push_back({lang.code, lang.name});
    plan.target_languages.push_back({lang.code, lang.name});
  }

  const std::string src = NormalizeLanguageCode(source_lang);
  const std::string dst = NormalizeLanguageCode(target_lang);
  if (src.empty() || dst.empty() || src == dst) {
    std::move(callback).Run(std::move(plan), mojom::TranslateErrorCode::kNone,
                            std::string());
    return;
  }

  std::vector<ManifestModel> leg_models;
  const std::string direct_pair = src + dst;
  if (auto it = manifest_->models.find(direct_pair);
      it != manifest_->models.end()) {
    plan.supported = true;
    plan.using_pivot = false;
    plan.legs.push_back(direct_pair);
    leg_models.push_back(it->second);
  } else if (src != "en" && dst != "en") {
    const std::string leg1 = src + "en";
    const std::string leg2 = "en" + dst;
    auto it1 = manifest_->models.find(leg1);
    auto it2 = manifest_->models.find(leg2);
    if (it1 != manifest_->models.end() && it2 != manifest_->models.end()) {
      plan.supported = true;
      plan.using_pivot = true;
      plan.legs.push_back(leg1);
      plan.legs.push_back(leg2);
      leg_models.push_back(it1->second);
      leg_models.push_back(it2->second);
    }
  }

  if (!plan.supported) {
    std::move(callback).Run(std::move(plan), mojom::TranslateErrorCode::kNone,
                            std::string());
    return;
  }

  const base::FilePath primary = WritableRoot();
  const base::FilePath fallback = ReadOnlyOriginalRoot();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&CheckLegsInstalledOnPool, primary, fallback, leg_models),
      base::BindOnce(&TranslateModelStore::OnInstalledCheckForPlan,
                     weak_factory_.GetWeakPtr(), std::move(plan),
                     std::move(leg_models), std::move(callback)));
}

void TranslateModelStore::OnInstalledCheckForPlan(
    PairPlan plan,
    std::vector<ManifestModel> leg_models,
    base::OnceCallback<void(PairPlan,
                            mojom::TranslateErrorCode,
                            std::string)> callback,
    std::vector<bool> leg_installed) {
  bool all_installed = true;
  uint64_t missing_download = 0;
  uint64_t missing_disk = 0;
  for (size_t i = 0; i < leg_models.size(); ++i) {
    const bool ok = i < leg_installed.size() && leg_installed[i];
    if (!ok) {
      all_installed = false;
      missing_download += leg_models[i].total_compressed_bytes();
      missing_disk += leg_models[i].total_uncompressed_bytes();
    }
  }
  plan.installed = all_installed;
  plan.download_bytes = missing_download;
  plan.disk_bytes = missing_disk;
  std::move(callback).Run(std::move(plan), mojom::TranslateErrorCode::kNone,
                          std::string());
}

void TranslateModelStore::StartDownloadAfterInstallCheck(
    uint64_t download_id,
    std::vector<ManifestModel> leg_models,
    std::vector<bool> leg_installed) {
  auto it = active_downloads_.find(download_id);
  if (it == active_downloads_.end()) {
    return;
  }
  ActiveDownload* dl = it->second.get();
  const TranslateConfig config = GetConfig();
  if (!config.valid) {
    FinishDownload(download_id, mojom::TranslateErrorCode::kFeatureDisabled,
                   "Translation is not configured.");
    return;
  }

  dl->jobs.clear();
  dl->current_job_index = 0;
  dl->total_compressed_bytes = 0;
  dl->completed_compressed_bytes = 0;
  dl->leg_temp_files.clear();

  uint64_t required_disk_bytes = 0;
  for (size_t i = 0; i < leg_models.size(); ++i) {
    if (i < leg_installed.size() && leg_installed[i]) {
      continue;
    }
    const ManifestModel& model = leg_models[i];
    required_disk_bytes += model.total_uncompressed_bytes();
    dl->total_compressed_bytes += model.total_compressed_bytes();

    auto push_job = [&](const char* kind, const ManifestFile& file) {
      FileDownloadJob job;
      job.pair = model.pair;
      job.version = model.version;
      job.gemm_precision = model.gemm_precision;
      job.kind = kind;
      job.spec = file;
      job.url = ResolveManifestFileUrl(config.model_base_url, file.path);
      dl->jobs.push_back(std::move(job));
    };
    push_job("model", model.model);
    push_job("lex", model.lex);
    push_job("vocab", model.vocab);
  }

  if (dl->jobs.empty()) {
    FinishDownload(download_id, mojom::TranslateErrorCode::kNone,
                   std::string());
    return;
  }

  const uint64_t quota_bytes =
      static_cast<uint64_t>(GetDiskQuotaMb(profile_)) * 1024ULL * 1024ULL;
  if (required_disk_bytes > quota_bytes) {
    FinishDownload(
        download_id, mojom::TranslateErrorCode::kDiskQuotaExceeded,
        "Translation storage limit is too small for this language pack.");
    return;
  }

  StartNextDownloadJob(download_id);
}

void TranslateModelStore::StartNextDownloadJob(uint64_t download_id) {
  auto it = active_downloads_.find(download_id);
  if (it == active_downloads_.end()) {
    return;
  }
  ActiveDownload* dl = it->second.get();
  if (dl->current_job_index >= dl->jobs.size()) {
    FinishDownload(download_id, mojom::TranslateErrorCode::kNone,
                   std::string());
    return;
  }
  if (!g_browser_process || !g_browser_process->shared_url_loader_factory()) {
    FinishDownload(download_id, mojom::TranslateErrorCode::kOfflineOrNetwork,
                   "Network is unavailable.");
    return;
  }

  const FileDownloadJob& job = dl->jobs[dl->current_job_index];
  if (!job.url.is_valid()) {
    FinishDownload(download_id, mojom::TranslateErrorCode::kUnknown,
                   "Invalid model file URL.");
    return;
  }

  dl->loader = network::SimpleURLLoader::Create(
      CreateAnonymousRequest(job.url), kTranslateDownloadAnnotation);
  dl->loader->SetTimeoutDuration(kFileDownloadTimeout);
  dl->loader->SetOnDownloadProgressCallback(
      base::BindRepeating(&TranslateModelStore::OnFileDownloadProgress,
                          weak_factory_.GetWeakPtr(), download_id));
  dl->loader->DownloadToTempFile(
      g_browser_process->shared_url_loader_factory().get(),
      base::BindOnce(&TranslateModelStore::OnFileDownloaded,
                     weak_factory_.GetWeakPtr(), download_id),
      static_cast<int64_t>(job.spec.compressed_bytes));
}

void TranslateModelStore::OnFileDownloadProgress(uint64_t download_id,
                                                 uint64_t current_bytes) {
  auto it = active_downloads_.find(download_id);
  if (it == active_downloads_.end()) {
    return;
  }
  ActiveDownload* dl = it->second.get();
  const uint64_t total_so_far =
      std::min(dl->completed_compressed_bytes + current_bytes,
               dl->total_compressed_bytes);
  if (dl->on_progress) {
    dl->on_progress.Run(total_so_far, dl->total_compressed_bytes);
  }
}

void TranslateModelStore::OnFileDownloaded(uint64_t download_id,
                                           base::FilePath temp_path) {
  auto it = active_downloads_.find(download_id);
  if (it == active_downloads_.end()) {
    if (!temp_path.empty()) {
      base::ThreadPool::PostTask(
          FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
          base::BindOnce([](base::FilePath p) { base::DeleteFile(p); },
                         std::move(temp_path)));
    }
    return;
  }
  ActiveDownload* dl = it->second.get();
  int http_status = 0;
  if (dl->loader && dl->loader->ResponseInfo() &&
      dl->loader->ResponseInfo()->headers) {
    http_status = dl->loader->ResponseInfo()->headers->response_code();
  }
  dl->loader.reset();

  if (temp_path.empty()) {
    // On HTTP 404 for a model file, refresh the signed manifest once (if not
    // already refreshed for this download) so updated model paths/versions work.
    if (http_status == 404 && !dl->refreshed_after_404) {
      dl->refreshed_after_404 = true;
      for (const auto& [_, path] : dl->leg_temp_files) {
        if (!path.empty()) {
          base::ThreadPool::PostTask(
              FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
              base::BindOnce([](base::FilePath p) { base::DeleteFile(p); },
                             path));
        }
      }
      dl->leg_temp_files.clear();
      FetchRemoteManifest(
          /*is_background_refresh=*/true,
          base::BindOnce(&TranslateModelStore::OnManifestRefreshedAfter404,
                         weak_factory_.GetWeakPtr(), download_id));
      return;
    }
    FinishDownload(download_id, mojom::TranslateErrorCode::kOfflineOrNetwork,
                   "Model download failed.");
    return;
  }

  const FileDownloadJob job = dl->jobs[dl->current_job_index];
  dl->completed_compressed_bytes += job.spec.compressed_bytes;
  dl->leg_temp_files.emplace(job.kind, std::move(temp_path));
  ++dl->current_job_index;
  const uint64_t completed_bytes = dl->completed_compressed_bytes;
  const uint64_t total_bytes = dl->total_compressed_bytes;
  auto on_progress = dl->on_progress;
  auto self = weak_factory_.GetWeakPtr();
  if (on_progress) {
    on_progress.Run(completed_bytes, total_bytes);
    if (!self || profile_shutting_down_) {
      return;
    }
    auto refreshed = active_downloads_.find(download_id);
    if (refreshed == active_downloads_.end()) {
      return;
    }
    dl = refreshed->second.get();
  }

  if (dl->leg_temp_files.size() == 3) {
    const std::string pair = job.pair;
    auto model_it = manifest_
                        ? manifest_->models.find(pair)
                        : std::map<std::string, ManifestModel>::iterator();
    if (!manifest_ || model_it == manifest_->models.end()) {
      FinishDownload(download_id, mojom::TranslateErrorCode::kUnknown,
                     "Model manifest changed during download.");
      return;
    }
    const base::FilePath root = WritableRoot();
    if (root.empty()) {
      FinishDownload(download_id, mojom::TranslateErrorCode::kUnknown,
                     "Translation storage folder is unavailable.");
      return;
    }
    const uint64_t quota_bytes =
        static_cast<uint64_t>(GetDiskQuotaMb(profile_)) * 1024ULL * 1024ULL;
    std::set<std::string> protected_pairs(dl->legs.begin(), dl->legs.end());
    auto files_for_leg = std::move(dl->leg_temp_files);
    dl->leg_temp_files.clear();

    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&VerifyAndInstallLegOnPool, root, model_it->second,
                       std::move(files_for_leg), quota_bytes,
                       std::move(protected_pairs)),
        base::BindOnce(
            [](base::WeakPtr<TranslateModelStore> self, uint64_t dl_id,
               std::string leg_pair, InstallOutcome outcome) {
              if (self) {
                self->OnLegVerifiedAndInstalled(dl_id, std::move(leg_pair),
                                                outcome.error,
                                                std::move(outcome.detail));
              }
            },
            weak_factory_.GetWeakPtr(), download_id, pair));
    return;
  }

  StartNextDownloadJob(download_id);
}

void TranslateModelStore::OnManifestRefreshedAfter404(
    uint64_t download_id,
    mojom::TranslateErrorCode error,
    std::string detail) {
  auto it = active_downloads_.find(download_id);
  if (it == active_downloads_.end()) {
    return;
  }
  if (error != mojom::TranslateErrorCode::kNone || !manifest_) {
    FinishDownload(download_id, error, std::move(detail));
    return;
  }
  ActiveDownload* dl = it->second.get();
  std::vector<ManifestModel> leg_models;
  leg_models.reserve(dl->legs.size());
  for (const std::string& pair : dl->legs) {
    auto model_it = manifest_->models.find(pair);
    if (model_it == manifest_->models.end()) {
      FinishDownload(download_id, mojom::TranslateErrorCode::kUnsupportedPair,
                     "Language pack is no longer listed in the model list.");
      return;
    }
    leg_models.push_back(model_it->second);
  }
  const base::FilePath primary = WritableRoot();
  const base::FilePath fallback = ReadOnlyOriginalRoot();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&CheckLegsInstalledOnPool, primary, fallback, leg_models),
      base::BindOnce(&TranslateModelStore::StartDownloadAfterInstallCheck,
                     weak_factory_.GetWeakPtr(), download_id,
                     std::move(leg_models)));
}

void TranslateModelStore::OnLegVerifiedAndInstalled(
    uint64_t download_id,
    std::string pair,
    mojom::TranslateErrorCode error,
    std::string detail) {
  if (!active_downloads_.contains(download_id)) {
    return;
  }
  if (error != mojom::TranslateErrorCode::kNone) {
    FinishDownload(download_id, error, std::move(detail));
    return;
  }
  StartNextDownloadJob(download_id);
}

void TranslateModelStore::FinishDownload(uint64_t download_id,
                                         mojom::TranslateErrorCode error,
                                         std::string detail) {
  auto it = active_downloads_.find(download_id);
  if (it == active_downloads_.end()) {
    return;
  }
  auto dl = std::move(it->second);
  active_downloads_.erase(it);
  if (dl->on_done) {
    std::move(dl->on_done).Run(error, std::move(detail));
  }
}

}  // namespace open_desktop::translate
