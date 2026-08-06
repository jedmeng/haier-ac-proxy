#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core_types.h"
#include "transaction_queue.h"

namespace esphome::uart_proxy {

// hOn 轮询调度器只保存“下一次允许查询”的时刻。收到任意来源的对应响应时，
// next_due 会从响应时刻重新计算，因此原 WiFi 的新鲜查询结果可以抑制代理轮询。
class HonPollScheduler {
 public:
  void set_enabled(bool enabled) { enabled_ = enabled; }

  void set_interval(HonPollKind kind, uint32_t interval_ms) {
    slots_[index_(kind)].interval_ms = interval_ms;
  }

  void start(uint32_t now_ms) {
    started_ = true;
    cursor_ = 0;
    for (auto &slot : slots_)
      slot.next_due_ms = now_ms + slot.interval_ms;
  }

  bool next_due(uint32_t now_ms, HonPollKind &kind) const {
    if (!enabled_ || !started_)
      return false;
    for (size_t offset = 0; offset < slots_.size(); offset++) {
      const size_t index = (cursor_ + offset) % slots_.size();
      const auto &slot = slots_[index];
      if (slot.interval_ms == 0 || !deadline_reached(now_ms, slot.next_due_ms))
        continue;
      kind = static_cast<HonPollKind>(index);
      return true;
    }
    return false;
  }

  void note_request(HonPollKind kind, uint32_t now_ms) {
    const size_t index = index_(kind);
    slots_[index].next_due_ms = now_ms + slots_[index].interval_ms;
    cursor_ = (index + 1U) % slots_.size();
  }

  void note_response(HonPollKind kind, uint32_t now_ms) {
    const size_t index = index_(kind);
    slots_[index].next_due_ms = now_ms + slots_[index].interval_ms;
  }

  uint32_t interval(HonPollKind kind) const { return slots_[index_(kind)].interval_ms; }
  uint32_t next_due_time(HonPollKind kind) const { return slots_[index_(kind)].next_due_ms; }
  bool enabled() const { return enabled_; }

 private:
  struct Slot {
    uint32_t interval_ms{0};
    uint32_t next_due_ms{0};
  };

  static constexpr size_t SLOT_COUNT = static_cast<size_t>(HonPollKind::COUNT);
  static constexpr size_t index_(HonPollKind kind) { return static_cast<size_t>(kind); }

  std::array<Slot, SLOT_COUNT> slots_{{
      {10000, 0},
      {120000, 0},
      {10000, 0},
      {10000, 0},
  }};
  size_t cursor_{0};
  bool enabled_{true};
  bool started_{false};
};

}  // namespace esphome::uart_proxy
