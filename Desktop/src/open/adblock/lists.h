// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef OPEN_ADBLOCK_LISTS_H_
#define OPEN_ADBLOCK_LISTS_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "open/adblock/matcher.h"
#include "url/gurl.h"

class Profile;
namespace network {
class SimpleURLLoader;
}

namespace open_desktop::adblock {

// The `! Version:` of each list: twelve digits, so text order is time order.
struct ListVersions {
  // Whether either list is older than in |other|.
  bool IsOlderThan(const ListVersions& other) const {
    return easylist < other.easylist || privacy < other.privacy;
  }
  std::string easylist;
  std::string privacy;
};

class Lists {
 public:
  explicit Lists(Profile* profile);
  ~Lists();
  base::CallbackListSubscription Subscribe(scoped_refptr<Matcher> matcher);
  void Start();

 private:
  struct Snapshot;
  static Snapshot Read(std::string_view bytes, bool trusted);
  static Snapshot Load(base::FilePath path, bool local);
  static Snapshot Build(base::FilePath path,
                        bool local,
                        ListVersions in_use,
                        std::string easylist,
                        std::string privacy);
  void Loaded(Snapshot snapshot);
  void Fetch();
  void Received(std::optional<std::string> body);
  void Updated(Snapshot snapshot);
  void Publish(Snapshot snapshot);

  const raw_ptr<Profile> profile_;
  const GURL source_;
  const bool local_;
  const base::FilePath path_;
  bool started_ = false;
  // The first read has ended, maybe without an engine.
  bool loaded_ = false;
  // A list check is due, but blocking is off or the setup still asks.
  bool waiting_ = false;
  ListVersions versions_;
  std::shared_ptr<const EngineHolder> engine_;
  base::RepeatingCallbackList<void(std::shared_ptr<const EngineHolder>)>
      changed_;
  base::OneShotTimer timer_;
  std::unique_ptr<network::SimpleURLLoader> loader_;
  std::string easylist_;
  base::WeakPtrFactory<Lists> weak_{this};
};

}  // namespace open_desktop::adblock

#endif  // OPEN_ADBLOCK_LISTS_H_
