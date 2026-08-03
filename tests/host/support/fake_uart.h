#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace test_support {

template<size_t Capacity = 4096> class FakeUart {
 public:
  bool inject(uint8_t value) {
    if (rx_count_ == Capacity)
      return false;
    rx_[rx_tail_] = value;
    rx_tail_ = increment_(rx_tail_);
    rx_count_++;
    return true;
  }

  bool read(uint8_t &value) {
    if (rx_count_ == 0)
      return false;
    value = rx_[rx_head_];
    rx_head_ = increment_(rx_head_);
    rx_count_--;
    return true;
  }

  bool write(uint8_t value) {
    if (tx_size_ == Capacity)
      return false;
    tx_[tx_size_++] = value;
    return true;
  }

  size_t rx_size() const { return rx_count_; }
  size_t tx_size() const { return tx_size_; }
  uint8_t tx_at(size_t index) const { return tx_[index]; }
  void clear_tx() { tx_size_ = 0; }

 private:
  size_t increment_(size_t value) const { return (value + 1U) % Capacity; }

  std::array<uint8_t, Capacity> rx_{};
  std::array<uint8_t, Capacity> tx_{};
  size_t rx_head_{0};
  size_t rx_tail_{0};
  size_t rx_count_{0};
  size_t tx_size_{0};
};

}  // namespace test_support
