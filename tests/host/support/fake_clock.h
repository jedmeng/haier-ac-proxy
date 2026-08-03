#pragma once

#include <cstdint>

namespace test_support {

class FakeClock {
 public:
  uint32_t millis() const { return now_ms_; }
  uint64_t micros() const { return static_cast<uint64_t>(now_ms_) * 1000U; }
  void advance(uint32_t milliseconds) { now_ms_ += milliseconds; }
  void reset() { now_ms_ = 0; }

 private:
  uint32_t now_ms_{0};
};

}  // namespace test_support
