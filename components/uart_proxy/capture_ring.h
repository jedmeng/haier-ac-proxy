#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "capture_record.h"

namespace esphome::uart_proxy {

/**
 * 固定 32 槽抓包环。
 *
 * 抓包属于旁路能力，队列满时不能反压 UART，所以策略是丢弃最旧记录。被丢记录携带的
 * dropped_before 与本次丢失合并，并传播到下一条可上报记录。
 */
class CaptureRing {
 public:
  bool push(const CaptureRecord &record) {
    bool dropped = false;
    if (count_ == slots_.size()) {
      const CaptureRecord removed = slots_[head_];
      head_ = increment_(head_);
      count_--;
      // 被丢弃记录携带的 gap 与本次丢失合并，并向队首传播。
      const uint32_t lost = saturating_add_(removed.dropped_before, 1);
      if (count_ != 0)
        slots_[head_].dropped_before = saturating_add_(slots_[head_].dropped_before, lost);
      else
        pending_dropped_ = saturating_add_(pending_dropped_, lost);
      dropped = true;
      dropped_total_++;
    }

    CaptureRecord stored = record;
    // 环为空时，gap 暂存在 pending_dropped_，由下一条真实记录承载。
    if (pending_dropped_ != 0) {
      stored.dropped_before = saturating_add_(stored.dropped_before, pending_dropped_);
      pending_dropped_ = 0;
    }
    slots_[tail_] = stored;
    tail_ = increment_(tail_);
    count_++;
    if (count_ > high_water_mark_)
      high_water_mark_ = count_;
    return !dropped;
  }

  bool move_to_batch(const CaptureSession &session, UploadBatch &batch, size_t limit = CAPTURE_BATCH_CAPACITY) {
    // 不覆盖尚未确认结果的 active batch，确保重试 payload 完全一致。
    if (!batch.empty() || count_ == 0 || limit == 0)
      return false;
    batch.session = session;
    const size_t take = count_ < limit ? count_ : limit;
    for (size_t i = 0; i < take; i++) {
      batch.records[i] = slots_[head_];
      head_ = increment_(head_);
      count_--;
    }
    batch.count = static_cast<uint8_t>(take);
    batch.first_sequence = batch.records[0].sequence;
    batch.last_sequence = batch.records[take - 1].sequence;
    return true;
  }

  size_t size() const { return count_; }
  size_t capacity() const { return slots_.size(); }
  size_t high_water_mark() const { return high_water_mark_; }
  uint64_t dropped_total() const { return dropped_total_; }
  bool empty() const { return count_ == 0; }
  void clear() {
    head_ = 0;
    tail_ = 0;
    count_ = 0;
    pending_dropped_ = 0;
  }

 private:
  static uint32_t saturating_add_(uint32_t left, uint32_t right) {
    // gap 计数溢出时饱和到 UINT32_MAX，不能回绕成“没有丢包”。
    const uint32_t result = left + right;
    return result < left ? UINT32_MAX : result;
  }
  size_t increment_(size_t index) const { return (index + 1U) % slots_.size(); }

  std::array<CaptureRecord, CAPTURE_QUEUE_CAPACITY> slots_{};
  size_t head_{0};
  size_t tail_{0};
  size_t count_{0};
  size_t high_water_mark_{0};
  uint32_t pending_dropped_{0};
  uint64_t dropped_total_{0};
};

}  // namespace esphome::uart_proxy
