#include "capture_manager.h"

#include <cstdio>
#include <cstring>

#ifndef UNIT_TEST
#include "esphome/core/log.h"
#endif

namespace esphome::uart_proxy {

#ifndef UNIT_TEST
static const char *const TAG = "uart_proxy.capture";
#endif

void CaptureManager::set_session_label(const std::string &label) {
  // 设备端使用固定 49 字节数组，最长保存 48 字节并始终保留末尾 NUL。
  const size_t copy_size = label.size() < session_.label.size() - 1 ? label.size() : session_.label.size() - 1;
  std::memset(session_.label.data(), 0, session_.label.size());
  if (copy_size != 0)
    std::memcpy(session_.label.data(), label.data(), copy_size);
}

void CaptureManager::start(uint64_t device_id, uint64_t boot_id, uint64_t session_id) {
  // 会话启动时重置记录队列和活动批次，并保留 codegen 配置的 label。
  const auto label = session_.label;
  ring_.clear();
  active_batch_.clear();
  session_.device_id = device_id;
  session_.boot_id = boot_id;
  session_.session_id = session_id;
  session_.next_sequence = 1;
  session_.label = label;
  session_.active = true;
  next_attempt_ms_ = 0;
  request_in_flight_ = false;
  upload_paused_ = false;
}

void CaptureManager::stop() {
  session_.active = false;
}

void CaptureManager::record(CaptureInitiator initiator, CaptureRole role, CaptureOrigin origin, ByteSpan data,
                            uint64_t monotonic_us, uint32_t duration_us, uint32_t exchange_sequence,
                            uint32_t transaction_sequence) {
  // 关闭会话或空数据时立即返回，抓包关闭的热路径开销保持最小。
  if (!session_.active || data.empty())
    return;
  size_t offset = 0;
  while (offset < data.size) {
    // 单次 UART 读取可能超过记录 payload 上限，拆分后使用连续 sequence 表示顺序。
    const size_t remaining = data.size - offset;
    const size_t take = remaining > CAPTURE_RECORD_PAYLOAD ? CAPTURE_RECORD_PAYLOAD : remaining;
    CaptureRecord record;
    record.sequence = session_.next_sequence++;
    record.initiator = initiator;
    record.role = role;
    record.origin = origin;
    record.monotonic_us = monotonic_us;
    record.duration_us = duration_us;
    record.exchange_sequence = exchange_sequence;
    record.transaction_sequence = transaction_sequence;
    record.flags = data.size > CAPTURE_RECORD_PAYLOAD ? CAPTURE_FLAG_SPLIT : CAPTURE_FLAG_NONE;
    record.size = static_cast<uint8_t>(take);
    std::memcpy(record.data.data(), data.data + offset, take);
    if (log_enabled_) {
#ifndef UNIT_TEST
      // 无空格十六进制保证 128-byte payload 加元数据仍能放进常见 logger 缓冲。
      char hex[CAPTURE_RECORD_PAYLOAD * 2 + 1];
      for (size_t i = 0; i < take; i++)
        std::snprintf(hex + i * 2, sizeof(hex) - i * 2, "%02X", record.data[i]);
      ESP_LOGI(TAG,
               "seq=%llu exchange=%u transaction=%u initiator=%s role=%s direction=%s "
               "origin=%s size=%u data=%s",
               static_cast<unsigned long long>(record.sequence),
               static_cast<unsigned int>(record.exchange_sequence),
               static_cast<unsigned int>(record.transaction_sequence),
               capture_initiator_name(record.initiator), capture_role_name(record.role),
               capture_direction_name(record.initiator, record.role),
               capture_origin_name(record.origin), static_cast<unsigned int>(record.size), hex);
#endif
    }
    const bool no_drop = !upload_enabled_ || ring_.push(record);
    if (diagnostics_ != nullptr) {
      diagnostics_->captured_records++;
      diagnostics_->captured_bytes += take;
      if (upload_enabled_ && !no_drop)
        diagnostics_->capture_dropped_records++;
      if (upload_enabled_ && ring_.high_water_mark() > diagnostics_->capture_queue_high_water)
        diagnostics_->capture_queue_high_water = static_cast<uint16_t>(ring_.high_water_mark());
    }
    offset += take;
  }
}

uint32_t CaptureManager::retry_delay_ms_(uint8_t attempt) const {
  // attempt 从 1 开始；第一次失败等待 initial，之后倍增到 max。
  uint32_t delay = retry_initial_ms_;
  for (uint8_t i = 1; i < attempt && delay < retry_max_ms_; i++) {
    if (delay > retry_max_ms_ / 2U)
      return retry_max_ms_;
    delay *= 2U;
  }
  return delay > retry_max_ms_ ? retry_max_ms_ : delay;
}

void CaptureManager::loop(CaptureUploader &uploader, uint32_t now_ms) {
  if (!upload_enabled_)
    return;
  // poll/take_result 都是非阻塞调用，真正的网络等待发生在 uploader worker。
  uploader.poll();
  if (request_in_flight_) {
    HttpBatchResult result;
    int http_status = 0;
    if (uploader.take_result(result, http_status)) {
      request_in_flight_ = false;
      if (diagnostics_ != nullptr)
        diagnostics_->last_http_status = http_status;
      if (result == HttpBatchResult::SUCCEEDED) {
        if (diagnostics_ != nullptr)
          diagnostics_->upload_succeeded++;
        // 只有 2xx 成功才释放稳定批次；重试必须复用相同 batch_id 和 payload。
        active_batch_.clear();
        next_attempt_ms_ = 0;
      } else if (result == HttpBatchResult::PERMANENT_FAILURE ||
                 active_batch_.attempt >= max_attempts_) {
        if (diagnostics_ != nullptr)
          diagnostics_->upload_failed++;
        // 暂停上传而不是阻塞/重启设备，UART 和新抓包记录仍可继续运行直至环溢出。
        upload_paused_ = true;
      } else {
        if (diagnostics_ != nullptr)
          diagnostics_->upload_retries++;
        next_attempt_ms_ = now_ms + retry_delay_ms_(active_batch_.attempt);
      }
    }
  }

  if (!session_.active || upload_paused_ || request_in_flight_)
    return;
  if (active_batch_.empty() && !ring_.move_to_batch(session_, active_batch_, batch_records_))
    return;
  if (next_attempt_ms_ != 0 && static_cast<int32_t>(now_ms - next_attempt_ms_) < 0)
    return;
  if (!uploader.ready())
    return;
  active_batch_.attempt++;
  // submit 失败通常表示 uploader 状态变化，本次不计为实际尝试。
  if (uploader.submit(active_batch_))
    request_in_flight_ = true;
  else
    active_batch_.attempt--;
}

}  // namespace esphome::uart_proxy
