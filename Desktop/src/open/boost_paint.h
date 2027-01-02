#ifndef OPEN_BOOST_PAINT_H_
#define OPEN_BOOST_PAINT_H_

#include "base/memory/stack_allocated.h"
#include "open/boost_color.h"
#include "third_party/blink/renderer/platform/platform_export.h"

namespace blink {

// Sets the active Boost color transform for the current paint scope while
// keeping zero-boost Color::toSkColor4f() free of TLS lookups.
class PLATFORM_EXPORT ScopedOpenBoostPaint {
  STACK_ALLOCATED();

 public:
  explicit ScopedOpenBoostPaint(const OpenBoostColor* next);
  ScopedOpenBoostPaint(const ScopedOpenBoostPaint&) = delete;
  ScopedOpenBoostPaint& operator=(const ScopedOpenBoostPaint&) = delete;
  ~ScopedOpenBoostPaint();

 private:
  const OpenBoostColor* previous_ = nullptr;
  bool changed_ = false;
};

}  // namespace blink

#endif  // OPEN_BOOST_PAINT_H_
