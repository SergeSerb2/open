// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "open/adblock/lists.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/grit/browser_resources.h"
#include "content/public/browser/storage_partition.h"
#include "crypto/hash.h"
#include "net/base/load_flags.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "open/adblock/service.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "ui/base/resource/resource_bundle.h"

namespace open_desktop::adblock {
namespace {

constexpr char kSource[] = "https://easylist.to/easylist/";
constexpr auto kInterval = base::Days(4);
constexpr size_t kListLimit = 16 << 20;
constexpr size_t kCacheLimit = 32 << 20;

GURL Source() {
  auto* command = base::CommandLine::ForCurrentProcess();
  if (!command->HasSwitch("open-adblock-test-source")) {
    return GURL(kSource);
  }
  GURL url(command->GetSwitchValueASCII("open-adblock-test-source"));
  CHECK(url.is_valid() && url.SchemeIs("http") && url.host() == "127.0.0.1" &&
        url.has_port() && !url.has_username() && !url.has_password() &&
        url.path() == "/" && !url.has_query() && !url.has_ref());
  return url;
}

constexpr size_t kVersionSize = 12;
// The versions in easylist.dat, known without unpacking it.
constexpr char kBundledEasyList[] = "202612230217";
constexpr char kBundledPrivacy[] = "202612230210";

bool ValidVersion(std::string_view version) {
  return version.size() == kVersionSize &&
         std::ranges::all_of(version,
                             [](char c) { return base::IsAsciiDigit(c); });
}

// The version of a usable list, else an empty string.
std::string CheckList(std::string_view body,
                      std::string_view title,
                      bool local) {
  if (!body.starts_with("[Adblock Plus ") || !body.ends_with('\n') ||
      !base::IsStringUTF8(body) || body.contains('\0')) {
    return {};
  }
  const auto header = body.substr(0, 512);
  constexpr std::string_view marker = "\n! Version: ";
  const auto pos = header.find(marker);
  if (!header.contains(title) || pos == std::string_view::npos) {
    return {};
  }
  const auto line = header.substr(pos + marker.size());
  const std::string version(line.substr(0, line.find('\n')));
  if (!ValidVersion(version)) {
    return {};
  }
  size_t rules = 0;
  while (!body.empty()) {
    auto end = body.find('\n');
    if (end && body.front() != '!' && body.front() != '[') {
      ++rules;
    }
    body.remove_prefix(end + 1);
  }
  return rules >= (local ? 1u : 30000u) ? version : std::string();
}

std::string Prefix() {
  return std::string(open_adblock::open_adblock_engine_format()) + "\n";
}

void Install(scoped_refptr<Matcher> matcher,
             std::shared_ptr<const EngineHolder> engine) {
  matcher->SetEngine(std::move(engine));
  matcher->SetFirstLoadPending(false, true);
}

}  // namespace

struct Lists::Snapshot {
  std::shared_ptr<const EngineHolder> engine;
  ListVersions versions;
  base::Time checked;
};

// The digest, then the format line, the versions line and the engine's data.
// Only the compiled-in IDR_OPEN_ADBLOCK resource may pass |trusted| = true to
// skip SHA-256 and the ~2M-node MessagePack pre-walk; disk caches and updates
// always verify both.
Lists::Snapshot Lists::Read(std::string_view bytes, bool trusted) {
  // Bind the digest to the exact bridge format as well as the data.
  const auto prefix = Prefix();
  constexpr size_t versions_size = 2 * kVersionSize + 2;
  if (bytes.size() <= 64 + prefix.size() + versions_size ||
      !bytes.substr(64).starts_with(prefix) ||
      (!trusted &&
       bytes.substr(0, 64) !=
           base::HexEncodeLower(crypto::hash::Sha256(bytes.substr(64))))) {
    return {};
  }
  bytes.remove_prefix(64 + prefix.size());
  if (bytes.substr(kVersionSize, 1) != " " ||
      bytes.substr(versions_size - 1, 1) != "\n") {
    return {};
  }
  ListVersions versions{
      std::string(bytes.substr(0, kVersionSize)),
      std::string(bytes.substr(kVersionSize + 1, kVersionSize))};
  if (!ValidVersion(versions.easylist) || !ValidVersion(versions.privacy)) {
    return {};
  }
  bytes.remove_prefix(versions_size);
  auto engine = open_adblock::open_adblock_create_empty();
  const rust::Slice<const uint8_t> dat(
      reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
  const bool loaded =
      trusted ? open_adblock::open_adblock_deserialize_trusted(*engine, dat)
              : open_adblock::open_adblock_deserialize(*engine, dat);
  if (!loaded) {
    return {};
  }
  auto holder = MakeEngineHolder(std::move(engine));
  VLOG(1) << "AdBlock: dat_bytes=" << bytes.size() << " regex_program_bytes="
          << open_adblock::open_adblock_regex_program_memory_usage(
                 *holder->engine);
  return {std::move(holder), std::move(versions)};
}

Lists::Lists(Profile* profile)
    : profile_(profile),
      source_(Source()),
      local_(source_.SchemeIs("http")),
      path_(profile->GetPath().AppendASCII(local_ ? "AdBlockTest.dat"
                                                  : "AdBlock.dat")) {}

Lists::~Lists() = default;

base::CallbackListSubscription Lists::Subscribe(
    scoped_refptr<Matcher> matcher) {
  if (loaded_) {
    Install(matcher, engine_);
  } else {
    matcher->SetFirstLoadPending(true, false);
  }
  return changed_.Add(base::BindRepeating(&Install, std::move(matcher)));
}

void Lists::Start() {
  if (started_) {
    if (std::exchange(waiting_, false)) {
      Fetch();
    }
    return;
  }
  started_ = true;
  AdBlockBuildTaskRunner()->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&Load, path_, local_),
      base::BindOnce(&Lists::Loaded, weak_.GetWeakPtr()));
}

Lists::Snapshot Lists::Load(base::FilePath path, bool local) {
  std::string bytes;
  base::File::Info info;
  if (base::GetFileInfo(path, &info)) {
    if (base::ReadFileToStringWithMaxSize(path, &bytes, kCacheLimit)) {
      auto cached = Read(bytes, /*trusted=*/false);
      const ListVersions bundled{kBundledEasyList, kBundledPrivacy};
      if (cached.engine && (local || !cached.versions.IsOlderThan(bundled))) {
        cached.checked = info.last_modified;
        return cached;
      }
    }
    LOG(ERROR) << "AdBlock: cached engine is invalid or older than ours";
  }
  if (local) {
    return {};
  }
  bytes = ui::ResourceBundle::GetSharedInstance().LoadDataResourceString(
      IDR_OPEN_ADBLOCK);
  auto bundled = Read(bytes, /*trusted=*/true);
  if (!bundled.engine) {
    LOG(ERROR) << "AdBlock: invalid bundled engine";
    return bundled;
  }
  DCHECK_EQ(bundled.versions.easylist, kBundledEasyList);
  DCHECK_EQ(bundled.versions.privacy, kBundledPrivacy);
  return bundled;
}

void Lists::Loaded(Snapshot snapshot) {
  // Give first paint priority. An overdue cache and a new install both check
  // once after startup. The loopback fixture gets one attempt per launch.
  auto delay = std::clamp(snapshot.checked + kInterval - base::Time::Now(),
                          base::Seconds(60), kInterval);
  if (snapshot.engine || !local_) {
    Publish(std::move(snapshot));
  }
  timer_.Start(FROM_HERE, local_ ? base::TimeDelta() : delay, this,
               &Lists::Fetch);
}

void Lists::Fetch() {
  constexpr auto annotation =
      net::DefineNetworkTrafficAnnotation("open_adblock_lists", R"(
    semantics {
      sender: "Open ad blocking"
      description: "Update EasyList and EasyPrivacy rules."
      trigger: "Periodically while ad blocking is enabled."
      data: "No user data."
      destination: WEBSITE
    }
    policy {
      cookies_allowed: NO
      setting: "Block ads and trackers"
      policy_exception_justification: "No enterprise policy."
    })");
  if (!Service::Get(profile_)->MayDownloadLists()) {
    easylist_.clear();
    waiting_ = true;  // Start() goes on.
    return;
  }
  auto request = std::make_unique<network::ResourceRequest>();
  request->url =
      source_.Resolve(easylist_.empty() ? "easylist.txt" : "easyprivacy.txt");
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  request->redirect_mode = network::mojom::RedirectMode::kError;
  request->load_flags = net::LOAD_DISABLE_CACHE;
  loader_ = network::SimpleURLLoader::Create(std::move(request), annotation);
  // SimpleURLLoader follows redirects itself. Restrict both requests to
  // the configured origin and paths, even if a server redirects them.
  loader_->SetOnRedirectCallback(base::BindRepeating(
      [](Lists* lists, const GURL&, const net::RedirectInfo&,
         const network::mojom::URLResponseHead&,
         std::vector<std::string>*) { lists->Received(std::nullopt); },
      base::Unretained(this)));
  loader_->SetTimeoutDuration(base::Seconds(45));
  loader_->DownloadToString(
      profile_->GetDefaultStoragePartition()
          ->GetURLLoaderFactoryForBrowserProcess()
          .get(),
      base::BindOnce(&Lists::Received, weak_.GetWeakPtr()), kListLimit);
}

void Lists::Received(std::optional<std::string> body) {
  loader_.reset();
  if (!body || body->empty()) {
    Updated({});
    return;
  }
  if (easylist_.empty()) {
    easylist_ = std::move(*body);
    Fetch();
    return;
  }
  AdBlockBuildTaskRunner()->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&Build, path_, local_, versions_, std::move(easylist_),
                     std::move(*body)),
      base::BindOnce(&Lists::Updated, weak_.GetWeakPtr()));
}

Lists::Snapshot Lists::Build(base::FilePath path,
                             bool local,
                             ListVersions in_use,
                             std::string easylist,
                             std::string privacy) {
  const ListVersions versions{
      CheckList(easylist, "\n! Title: EasyList\n", local),
      CheckList(privacy, "\n! Title: EasyPrivacy\n", local)};
  if (versions.easylist.empty() || versions.privacy.empty()) {
    return {};
  }
  // A stale mirror or a replayed file must not bring old rules back.
  if (versions.IsOlderThan(in_use)) {
    LOG(WARNING) << "AdBlock: refused lists older than the ones in use";
    return {};
  }
  // Release the parser and its inputs before allocating the engine that
  // will serve requests. The previous engine stays live through this swap.
  std::string bytes = base::StrCat(
      {Prefix(), versions.easylist, " ", versions.privacy, "\n"});
  {
    rust::Vec<rust::String> texts;
    texts.push_back(rust::String::lossy(easylist));
    texts.push_back(rust::String::lossy(privacy));
    std::string().swap(easylist);
    std::string().swap(privacy);
    auto built = open_adblock::open_adblock_build(
        rust::Slice<const rust::String>(texts.data(), texts.size()));
    auto report = open_adblock::open_adblock_build_report(*built);
    if (!report.refused.empty() || !report.lossless || report.list_count != 2) {
      return {};
    }
    auto dat = open_adblock::open_adblock_serialize(*built);
    if (dat.empty() || dat.size() > kCacheLimit - 1024 ||
        (!local && dat.size() < (2 << 20))) {
      return {};
    }
    bytes.append(reinterpret_cast<const char*>(dat.data()), dat.size());
    bytes.insert(0, base::HexEncodeLower(crypto::hash::Sha256(bytes)));
  }
  // Publish only the very engine that a restart would read.
  auto built = Read(bytes, /*trusted=*/false);
  if (!built.engine ||
      !base::ImportantFileWriter::WriteFileAtomically(path, bytes)) {
    return {};
  }
  return built;
}

void Lists::Updated(Snapshot snapshot) {
  easylist_.clear();
  bool success = !!snapshot.engine;
  if (success) {
    Publish(std::move(snapshot));
  } else {
    LOG(WARNING) << "AdBlock: list update failed, keeping current rules";
    if (!engine_) {
      Publish({});
    }
  }
  timer_.Start(FROM_HERE, success ? kInterval : base::Hours(6), this,
               &Lists::Fetch);
}

void Lists::Publish(Snapshot snapshot) {
  loaded_ = true;
  engine_ = std::move(snapshot.engine);
  versions_ = std::move(snapshot.versions);
  changed_.Notify(engine_);
}

}  // namespace open_desktop::adblock
