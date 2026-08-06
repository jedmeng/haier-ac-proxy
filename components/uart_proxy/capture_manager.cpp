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

const char *capture_log_direction_name(Direction direction, CaptureOrigin origin) {
  if (origin == CaptureOrigin::HOME_ASSISTANT || origin == CaptureOrigin::POLL)
    return direction == Direction::WIFI_TO_AC ? "proxy>ac" : "ac>proxy";
  return direction == Direction::WIFI_TO_AC ? "wifi>ac" : "ac>wifi";
}

const char *capture_log_mode_name(CaptureLogMode mode) {
  return mode == CaptureLogMode::COMPACT ? "compact" : "full";
}

size_t format_capture_log_event(const CaptureLogEvent &event, CaptureLogMode mode, char *output,
                                size_t output_size) {
  if (output == nullptr || output_size == 0)
    return 0;

  constexpr size_t LOGGED_DATA_BYTES = CAPTURE_RECORD_PAYLOAD;
  const size_t shown = event.wire.size < LOGGED_DATA_BYTES ? event.wire.size : LOGGED_DATA_BYTES;
  char wire_hex[LOGGED_DATA_BYTES * 2 + 1];
  for (size_t index = 0; index < shown; index++)
    std::snprintf(wire_hex + index * 2, sizeof(wire_hex) - index * 2, "%02X", event.wire.bytes[index]);
  wire_hex[shown * 2] = '\0';
  const char *truncated = shown < event.wire.size ? "..." : "";
  const Direction direction = direction_for_capture(event.metadata.initiator, event.metadata.role);
  const char *direction_name = capture_log_direction_name(direction, event.metadata.origin);
  const char *role_name = event.metadata.role == CaptureRole::REQUEST ? "req" : "rsp";

  HaierFrameCodec codec;
  ParsedFrame frame;
  PayloadBuffer payload;
  const DecodeResult decoded = codec.decode(event.wire.span(), frame, payload);
  int written = 0;
  if (decoded == DecodeResult::VALID) {
    char payload_hex[MAX_PAYLOAD_SIZE * 2 + 1];
    for (size_t index = 0; index < payload.size; index++)
      std::snprintf(payload_hex + index * 2, sizeof(payload_hex) - index * 2, "%02X", payload.bytes[index]);
    payload_hex[payload.size * 2] = '\0';
    if (mode == CaptureLogMode::COMPACT) {
      if (payload.empty()) {
        written = std::snprintf(output, output_size, "ex=%u %s frame len=%u type=0x%02X",
                                static_cast<unsigned int>(event.metadata.exchange_sequence), direction_name,
                                static_cast<unsigned int>(event.wire.size),
                                static_cast<unsigned int>(frame.frame_type));
      } else {
        written = std::snprintf(output, output_size, "ex=%u %s frame len=%u type=0x%02X payload=%s",
                                static_cast<unsigned int>(event.metadata.exchange_sequence), direction_name,
                                static_cast<unsigned int>(event.wire.size),
                                static_cast<unsigned int>(frame.frame_type), payload_hex);
      }
    } else {
      char command[7] = "-";
      if (frame.has_subcommand)
        std::snprintf(command, sizeof(command), "0x%04X", static_cast<unsigned int>(frame.subcommand));
      written = std::snprintf(
          output, output_size,
          "seq=%llu ex=%u tx=%u %s %s frame type=0x%02X cmd=%s len=%u plen=%u payload=%s data=%s%s",
          static_cast<unsigned long long>(event.metadata.sequence),
          static_cast<unsigned int>(event.metadata.exchange_sequence),
          static_cast<unsigned int>(event.metadata.transaction_sequence), role_name, direction_name,
          static_cast<unsigned int>(frame.frame_type), command, static_cast<unsigned int>(event.wire.size),
          static_cast<unsigned int>(frame.payload_size), payload_hex, wire_hex, truncated);
    }
  } else {
    const char *reason = "invalid";
    switch (decoded) {
      case DecodeResult::INCOMPLETE:
        reason = "incomplete";
        break;
      case DecodeResult::INVALID_HEADER:
        reason = "invalid_header";
        break;
      case DecodeResult::INVALID_LENGTH:
        reason = "invalid_length";
        break;
      case DecodeResult::INVALID_ESCAPE:
        reason = "invalid_escape";
        break;
      case DecodeResult::INVALID_CHECKSUM:
        reason = "invalid_checksum";
        break;
      case DecodeResult::INVALID_CRC:
        reason = "invalid_crc";
        break;
      default:
        break;
    }
    if (mode == CaptureLogMode::COMPACT) {
      written = std::snprintf(output, output_size, "ex=%u %s raw %s len=%u data=%s%s",
                              static_cast<unsigned int>(event.metadata.exchange_sequence), direction_name, reason,
                              static_cast<unsigned int>(event.wire.size), wire_hex, truncated);
    } else {
      written = std::snprintf(
          output, output_size, "seq=%llu ex=%u tx=%u %s %s raw %s len=%u data=%s%s",
          static_cast<unsigned long long>(event.metadata.sequence),
          static_cast<unsigned int>(event.metadata.exchange_sequence),
          static_cast<unsigned int>(event.metadata.transaction_sequence), role_name, direction_name, reason,
          static_cast<unsigned int>(event.wire.size), wire_hex, truncated);
    }
  }
  if (written < 0) {
    output[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(written);
}

void CaptureLogAssembler::start_metadata_(const CaptureRecord &record) {
  metadata_ = record;
  active_ = true;
}

CaptureLogEvent CaptureLogAssembler::push_byte(const CaptureRecord &record, uint8_t byte, uint32_t now_ms) {
  if (!active_)
    start_metadata_(record);
  metadata_.duration_us = record.duration_us;

  const auto result = assembler_.push(byte, now_ms);
  CaptureLogEvent event;
  event.event = result.event;
  event.wire = result.wire;
  if (result.event == FrameAssembler::Event::NONE)
    return event;

  event.metadata = metadata_;
  if (result.event == FrameAssembler::Event::RAW_TIMEOUT) {
    // push() 已把当前 byte 放进下一候选帧，因此它需要当前记录的元数据。
    start_metadata_(record);
  } else {
    active_ = false;
  }
  return event;
}

CaptureLogEvent CaptureLogAssembler::poll(uint32_t now_ms) {
  CaptureLogEvent event;
  const auto result = assembler_.poll(now_ms);
  event.event = result.event;
  event.wire = result.wire;
  if (result.event != FrameAssembler::Event::NONE) {
    event.metadata = metadata_;
    active_ = false;
  }
  return event;
}

void CaptureLogAssembler::reset() {
  assembler_.reset();
  active_ = false;
}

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
  wifi_to_ac_log_.reset();
  ac_to_wifi_log_.reset();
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
    if (log_enabled_)
      log_record_(record, static_cast<uint32_t>(monotonic_us / 1000U));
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

void CaptureManager::log_record_(const CaptureRecord &record, uint32_t now_ms) {
  auto &assembler = direction_for_capture(record.initiator, record.role) == Direction::WIFI_TO_AC
                        ? wifi_to_ac_log_
                        : ac_to_wifi_log_;
  for (uint8_t index = 0; index < record.size; index++) {
    const auto event = assembler.push_byte(record, record.data[index], now_ms);
    if (event.event != FrameAssembler::Event::NONE)
      log_event_(event);
  }
}

void CaptureManager::poll_log_(uint32_t now_ms) {
  const auto wifi_event = wifi_to_ac_log_.poll(now_ms);
  if (wifi_event.event != FrameAssembler::Event::NONE)
    log_event_(wifi_event);
  const auto ac_event = ac_to_wifi_log_.poll(now_ms);
  if (ac_event.event != FrameAssembler::Event::NONE)
    log_event_(ac_event);
}

void CaptureManager::log_event_(const CaptureLogEvent &event) {
#ifndef UNIT_TEST
  char line[1024];
  format_capture_log_event(event, log_mode_, line, sizeof(line));
  ESP_LOGI(TAG, "%s", line);
#else
  (void) event;
#endif
}

uint32_t CaptureManager::retry_delay_ms_(uint8_t attempt) const {
  // attempt 从 1 开始；达到配置的快速尝试次数后仍持续恢复，但固定使用最大退避，
  // 避免服务器长期离线时频繁唤醒网络栈。
  if (attempt >= max_attempts_)
    return retry_max_ms_;
  uint32_t delay = retry_initial_ms_;
  for (uint8_t i = 1; i < attempt && delay < retry_max_ms_; i++) {
    if (delay > retry_max_ms_ / 2U)
      return retry_max_ms_;
    delay *= 2U;
  }
  return delay > retry_max_ms_ ? retry_max_ms_ : delay;
}

void CaptureManager::loop(CaptureUploader &uploader, uint32_t now_ms) {
  if (log_enabled_)
    poll_log_(now_ms);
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
      } else {
        if (diagnostics_ != nullptr) {
          diagnostics_->upload_retries++;
          if (result == HttpBatchResult::SLOW_RETRY)
            diagnostics_->upload_failed++;
        }
        if (result == HttpBatchResult::SLOW_RETRY) {
          // 配置错误和其他 3xx/4xx 也不能永久停止上报。直接降到最低探测频率，
          // 允许服务端配置、认证或路由修复后无需重启设备即可恢复。
          active_batch_.attempt = max_attempts_;
          next_attempt_ms_ = now_ms + retry_max_ms_;
        } else {
          // 连接失败和可恢复 HTTP 状态永不永久暂停。达到 max_attempts 后 attempt
          // 保持饱和，后续按 retry_max 周期探测，服务器恢复即可继续发送相同批次。
          next_attempt_ms_ = now_ms + retry_delay_ms_(active_batch_.attempt);
        }
      }
    }
  }

  if (!session_.active || request_in_flight_)
    return;
  if (active_batch_.empty() && !ring_.move_to_batch(session_, active_batch_, batch_records_))
    return;
  if (next_attempt_ms_ != 0 && static_cast<int32_t>(now_ms - next_attempt_ms_) < 0)
    return;
  if (!uploader.ready())
    return;
  const uint8_t previous_attempt = active_batch_.attempt;
  if (active_batch_.attempt < max_attempts_)
    active_batch_.attempt++;
  // submit 失败通常表示 uploader 状态变化，本次不计为实际尝试。
  if (uploader.submit(active_batch_))
    request_in_flight_ = true;
  else
    active_batch_.attempt = previous_attempt;
}

}  // namespace esphome::uart_proxy
