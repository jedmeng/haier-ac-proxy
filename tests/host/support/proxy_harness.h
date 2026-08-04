#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "fake_uart.h"

namespace test_support {

class ProxyHarness {
 public:
  void set_capture(bool enabled) { capture_enabled_ = enabled; }
  FakeUart<> &wifi() { return wifi_; }
  FakeUart<> &ac() { return ac_; }

  void loop(size_t budget = 128) {
    relay_(wifi_, ac_, wifi_capture_, wifi_capture_size_, budget);
    relay_(ac_, wifi_, ac_capture_, ac_capture_size_, budget);
  }

  void reset() {
    wifi_.clear_tx();
    ac_.clear_tx();
    wifi_capture_size_ = 0;
    ac_capture_size_ = 0;
  }

  size_t wifi_capture_size() const { return wifi_capture_size_; }
  size_t ac_capture_size() const { return ac_capture_size_; }

 private:
  void relay_(FakeUart<> &source, FakeUart<> &target, std::array<uint8_t, 4096> &capture,
              size_t &capture_size, size_t budget) {
    uint8_t value = 0;
    size_t count = 0;
    while (count++ < budget && source.read(value)) {
      target.write(value);
      if (capture_enabled_ && capture_size < capture.size())
        capture[capture_size++] = value;
    }
  }

  FakeUart<> wifi_{};
  FakeUart<> ac_{};
  bool capture_enabled_{false};
  std::array<uint8_t, 4096> wifi_capture_{};
  std::array<uint8_t, 4096> ac_capture_{};
  size_t wifi_capture_size_{0};
  size_t ac_capture_size_{0};
};

}  // namespace test_support
