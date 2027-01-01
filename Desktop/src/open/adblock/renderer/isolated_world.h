// Copyright 2026 The Open Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef OPEN_ADBLOCK_RENDERER_ISOLATED_WORLD_H_
#define OPEN_ADBLOCK_RENDERER_ISOLATED_WORLD_H_

#include "chrome/common/chrome_isolated_world_ids.h"

namespace open_desktop::adblock {

inline constexpr int kAdBlockWorldId = ISOLATED_WORLD_ID_OPEN_ADBLOCK;
static_assert(kAdBlockWorldId < ISOLATED_WORLD_ID_EXTENSIONS);
static_assert(kAdBlockWorldId <= content::ISOLATED_WORLD_ID_MAX);

}  // namespace open_desktop::adblock

#endif  // OPEN_ADBLOCK_RENDERER_ISOLATED_WORLD_H_
