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
  FakeUart<> &air() { return air_; }

  void loop(size_t budget = 128) {
    relay_(wifi_, air_, wifi_capture_, wifi_capture_size_, budget);
    relay_(air_, wifi_, air_capture_, air_capture_size_, budget);
  }

  void reset() {
    wifi_.clear_tx();
    air_.clear_tx();
    wifi_capture_size_ = 0;
    air_capture_size_ = 0;
  }

  size_t wifi_capture_size() const { return wifi_capture_size_; }
  size_t air_capture_size() const { return air_capture_size_; }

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
  FakeUart<> air_{};
  bool capture_enabled_{false};
  std::array<uint8_t, 4096> wifi_capture_{};
  std::array<uint8_t, 4096> air_capture_{};
  size_t wifi_capture_size_{0};
  size_t air_capture_size_{0};
};

}  // namespace test_support
