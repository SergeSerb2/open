#ifndef OPEN_CONTENT_CARD_H_
#define OPEN_CONTENT_CARD_H_

#include "build/build_config.h"

namespace open_desktop {
inline constexpr float kContentCardRadius = BUILDFLAG(IS_MAC) ? 10.f : 5.f;
}  // namespace open_desktop

#endif  // OPEN_CONTENT_CARD_H_
