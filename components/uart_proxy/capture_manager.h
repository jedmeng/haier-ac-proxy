#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "capture_ring.h"
#include "capture_uploader.h"
#include "diagnostics.h"
#include "frame_codec.h"

namespace esphome::uart_proxy {

enum class CaptureLogMode : uint8_t { FULL, COMPACT };

struct CaptureLogEvent {
  FrameAssembler::Event event{FrameAssembler::Event::NONE};
  WireBuffer wire{};
  CaptureRecord metadata{};
};

// 透明中继/过滤后的帧仍属于 WiFi 模块与空调的交互；只有代理主动事务以 proxy 为端点。
const char *capture_log_direction_name(Direction direction, CaptureOrigin origin);
const char *capture_log_mode_name(CaptureLogMode mode);
size_t format_capture_log_event(const CaptureLogEvent &event, CaptureLogMode mode, char *output, size_t output_size);

// 日志专用增量组帧器。上传记录仍保留 UART 原始分块；这里只把同一 wire frame 合并显示。
class CaptureLogAssembler {
 public:
  void set_timeouts(uint32_t inter_byte_ms, uint32_t frame_ms) {
    assembler_.set_inter_byte_timeout(inter_byte_ms);
    assembler_.set_frame_timeout(frame_ms);
  }
  CaptureLogEvent push_byte(const CaptureRecord &record, uint8_t byte, uint32_t now_ms);
  CaptureLogEvent poll(uint32_t now_ms);
  void reset();

 private:
  void start_metadata_(const CaptureRecord &record);

  FrameAssembler assembler_{};
  CaptureRecord metadata_{};
  bool active_{false};
};

// 抓包生产、固定批次和重试状态机。record() 位于 UART 热路径；loop() 只做非阻塞状态推进。
class CaptureManager {
 public:
  void set_diagnostics(Diagnostics *diagnostics) { diagnostics_ = diagnostics; }
  void set_log_enabled(bool enabled) { log_enabled_ = enabled; }
  void set_log_mode(CaptureLogMode mode) { log_mode_ = mode; }
  void set_upload_enabled(bool enabled) { upload_enabled_ = enabled; }
  void set_batch_records(uint8_t records) {
    batch_records_ = records == 0 || records > CAPTURE_BATCH_CAPACITY ? CAPTURE_BATCH_CAPACITY : records;
  }
  void configure_retry(uint8_t max_attempts, uint32_t initial_ms, uint32_t max_ms) {
    max_attempts_ = max_attempts;
    retry_initial_ms_ = initial_ms;
    retry_max_ms_ = max_ms;
  }
  void set_log_frame_timeouts(uint32_t inter_byte_ms, uint32_t frame_ms) {
    wifi_to_ac_log_.set_timeouts(inter_byte_ms, frame_ms);
    ac_to_wifi_log_.set_timeouts(inter_byte_ms, frame_ms);
  }
  void set_session_label(const std::string &label);
  void start(uint64_t device_id, uint64_t boot_id, uint64_t session_id);
  void stop();
  bool active() const { return session_.active; }

  void record(CaptureInitiator initiator, CaptureRole role, CaptureOrigin origin, ByteSpan data,
              uint64_t monotonic_us, uint32_t duration_us = 0, uint32_t exchange_sequence = 0,
              uint32_t transaction_sequence = 0);
  void loop(CaptureUploader &uploader, uint32_t now_ms);

  size_t queue_size() const { return ring_.size(); }
  bool upload_pending() const {
    return request_in_flight_ || !active_batch_.empty() || !ring_.empty();
  }
  const CaptureSession &session() const { return session_; }

 private:
  // 指数退避有 retry_max_ms_ 上限；达到 max_attempts_ 后按上限周期持续探测。
  uint32_t retry_delay_ms_(uint8_t attempt) const;
  void log_record_(const CaptureRecord &record, uint32_t now_ms);
  void log_event_(const CaptureLogEvent &event);
  void poll_log_(uint32_t now_ms);

  CaptureSession session_{};
  CaptureRing ring_{};
  UploadBatch active_batch_{};
  CaptureLogAssembler wifi_to_ac_log_{};
  CaptureLogAssembler ac_to_wifi_log_{};
  // Diagnostics 由 UartProxy 持有；这里保存非拥有型指针，便于 host test 注入。
  Diagnostics *diagnostics_{nullptr};
  uint8_t batch_records_{CAPTURE_BATCH_CAPACITY};
  uint8_t max_attempts_{5};
  uint32_t retry_initial_ms_{1000};
  uint32_t retry_max_ms_{60000};
  uint32_t next_attempt_ms_{0};
  bool request_in_flight_{false};
  bool log_enabled_{false};
  bool upload_enabled_{false};
  CaptureLogMode log_mode_{CaptureLogMode::FULL};
};

}  // namespace esphome::uart_proxy
