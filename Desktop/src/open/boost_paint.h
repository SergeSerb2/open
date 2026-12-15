#ifndef OPEN_BOOST_PAINT_H_
#define OPEN_BOOST_PAINT_H_

#include "open/boost_color.h"
#include "third_party/blink/renderer/platform/platform_export.h"

namespace blink {
PLATFORM_EXPORT const OpenBoostColor*& CurrentOpenBoost();
}  // namespace blink

#endif  // OPEN_BOOST_PAINT_H_
