#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core_types.h"

namespace esphome::uart_proxy {

constexpr size_t MAX_TRANSACTION_CAPACITY = 16;

// 单个事务从排队到完成的有限状态。队列中通常为 QUEUED，活动槽持有后续状态。
enum class TransactionState : uint8_t {
  EMPTY,
  QUEUED,
  DISPATCHING,
  WAITING_RESPONSE,
  COMPLETED,
  TIMED_OUT,
};

// Transaction 持有完整 wire 副本，因此离开组帧器后仍可安全排队和重试仲裁。
struct Transaction {
  uint32_t sequence{0};
  TransactionOrigin origin{TransactionOrigin::RAW};
  CaptureOrigin capture_origin{CaptureOrigin::RELAY};
  WireBuffer wire{};
  bool expects_response{false};
  uint8_t request_frame_type{0};
  uint16_t request_key{0};
  uint32_t enqueued_at_ms{0};
  uint32_t deadline_ms{0};
  TransactionState state{TransactionState::EMPTY};
  TransactionResult result{TransactionResult::NONE};
};

enum class AdmissionResult : uint8_t { ACCEPTED, BUSY, INVALID };

/**
 * 固定容量 FIFO。
 *
 * queue capacity 可在 2～16 间配置，但底层数组始终为 16 项。HA 事务只有在入队后仍能
 * 留出 wifi_reserved_slots 个空槽时才被接受，确保 Home Assistant 不会挤占原厂链路。
 */
class TransactionQueue {
 public:
  void configure(uint8_t capacity, uint8_t wifi_reserved_slots) {
    // 即使上层校验遗漏，也在设备端钳制到安全范围。
    capacity_ = capacity < 2 ? 2 : capacity > MAX_TRANSACTION_CAPACITY ? MAX_TRANSACTION_CAPACITY : capacity;
    wifi_reserved_slots_ =
        wifi_reserved_slots >= capacity_ ? static_cast<uint8_t>(capacity_ - 1U) : wifi_reserved_slots;
  }

  AdmissionResult enqueue(Transaction transaction) {
    if (transaction.wire.empty())
      return AdmissionResult::INVALID;
    const size_t free_slots = capacity_ - count_;
    if (free_slots == 0)
      return AdmissionResult::BUSY;
    // 保留槽限制代理主动产生的 HA/轮询事务；原 WiFi 和 RAW 可以使用全部剩余容量。
    if ((transaction.origin == TransactionOrigin::HOME_ASSISTANT ||
         transaction.origin == TransactionOrigin::POLL) &&
        free_slots <= wifi_reserved_slots_)
      return AdmissionResult::BUSY;
    transaction.sequence = next_sequence_++;
    transaction.state = TransactionState::QUEUED;
    slots_[tail_] = transaction;
    tail_ = increment_(tail_);
    count_++;
    if (count_ > high_water_mark_)
      high_water_mark_ = count_;
    return AdmissionResult::ACCEPTED;
  }

  bool pop(Transaction &out) {
    if (count_ == 0)
      return false;
    out = slots_[head_];
    slots_[head_] = {};
    head_ = increment_(head_);
    count_--;
    return true;
  }

  size_t size() const { return count_; }
  size_t capacity() const { return capacity_; }
  size_t high_water_mark() const { return high_water_mark_; }
  bool empty() const { return count_ == 0; }

 private:
  // 使用运行时 capacity_ 回绕，未启用的数组尾部永远不会进入读写窗口。
  size_t increment_(size_t index) const { return (index + 1U) % capacity_; }

  std::array<Transaction, MAX_TRANSACTION_CAPACITY> slots_{};
  size_t head_{0};
  size_t tail_{0};
  size_t count_{0};
  size_t high_water_mark_{0};
  uint8_t capacity_{8};
  uint8_t wifi_reserved_slots_{2};
  uint32_t next_sequence_{1};
};

inline bool deadline_reached(uint32_t now_ms, uint32_t deadline_ms) {
  // 有符号差比较可正确处理 millis() 的 32 位回绕，前提是单次超时小于 2^31 ms。
  return static_cast<int32_t>(now_ms - deadline_ms) >= 0;
}

}  // namespace esphome::uart_proxy
