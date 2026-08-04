#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "capture_ring.h"
#include "capture_uploader.h"
#include "diagnostics.h"

namespace esphome::uart_proxy {

// 抓包生产、固定批次和重试状态机。record() 位于 UART 热路径；loop() 只做非阻塞状态推进。
class CaptureManager {
 public:
  void set_diagnostics(Diagnostics *diagnostics) { diagnostics_ = diagnostics; }
  void set_log_enabled(bool enabled) { log_enabled_ = enabled; }
  void set_upload_enabled(bool enabled) { upload_enabled_ = enabled; }
  void set_batch_records(uint8_t records) {
    batch_records_ = records == 0 || records > CAPTURE_BATCH_CAPACITY ? CAPTURE_BATCH_CAPACITY : records;
  }
  void configure_retry(uint8_t max_attempts, uint32_t initial_ms, uint32_t max_ms) {
    max_attempts_ = max_attempts;
    retry_initial_ms_ = initial_ms;
    retry_max_ms_ = max_ms;
  }
  void set_session_label(const std::string &label);
  void start(uint64_t device_id, uint64_t boot_id, uint64_t session_id);
  void stop();
  bool active() const { return session_.active; }
  bool paused() const { return upload_paused_; }

  void record(CaptureInitiator initiator, CaptureRole role, CaptureOrigin origin, ByteSpan data,
              uint64_t monotonic_us, uint32_t duration_us = 0, uint32_t exchange_sequence = 0,
              uint32_t transaction_sequence = 0);
  void loop(CaptureUploader &uploader, uint32_t now_ms);

  size_t queue_size() const { return ring_.size(); }
  const CaptureSession &session() const { return session_; }

 private:
  // 指数退避有 retry_max_ms_ 上限，避免网络故障时频繁抢占系统资源。
  uint32_t retry_delay_ms_(uint8_t attempt) const;

  CaptureSession session_{};
  CaptureRing ring_{};
  UploadBatch active_batch_{};
  // Diagnostics 由 UartProxy 持有；这里保存非拥有型指针，便于 host test 注入。
  Diagnostics *diagnostics_{nullptr};
  uint8_t batch_records_{CAPTURE_BATCH_CAPACITY};
  uint8_t max_attempts_{5};
  uint32_t retry_initial_ms_{1000};
  uint32_t retry_max_ms_{60000};
  uint32_t next_attempt_ms_{0};
  bool request_in_flight_{false};
  bool upload_paused_{false};
  bool log_enabled_{false};
  bool upload_enabled_{false};
};

}  // namespace esphome::uart_proxy
