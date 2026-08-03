#pragma once

#include <array>
#include <cstdint>

#include "core_types.h"

namespace esphome::uart_proxy {

constexpr size_t CAPTURE_RECORD_PAYLOAD = 128;
constexpr size_t CAPTURE_QUEUE_CAPACITY = 32;
constexpr size_t CAPTURE_BATCH_CAPACITY = 8;
constexpr size_t CAPTURE_JSON_CAPACITY = 8192;

// flags 描述记录级元信息。SPLIT 表示一次实际传输因 128 字节上限被拆成多条。
enum CaptureFlags : uint8_t {
  CAPTURE_FLAG_NONE = 0,
  CAPTURE_FLAG_SESSION_START = 1U << 0U,
  CAPTURE_FLAG_SESSION_END = 1U << 1U,
  CAPTURE_FLAG_SPLIT = 1U << 2U,
  CAPTURE_FLAG_CLOCK_SYNCED = 1U << 3U,
};

// 单条抓包记录持有原始字节副本，不引用 UART 临时读取缓冲。
struct CaptureRecord {
  uint64_t sequence{0};
  CaptureInitiator initiator{CaptureInitiator::WIFI_MODULE};
  CaptureRole role{CaptureRole::REQUEST};
  CaptureOrigin origin{CaptureOrigin::RELAY};
  uint64_t monotonic_us{0};
  uint32_t duration_us{0};
  uint32_t dropped_before{0};
  uint32_t exchange_sequence{0};
  uint32_t transaction_sequence{0};
  uint8_t flags{CAPTURE_FLAG_NONE};
  uint8_t size{0};
  std::array<uint8_t, CAPTURE_RECORD_PAYLOAD> data{};
};

// device/boot/session 三级标识用于区分设备、重启和一次人为抓包观察。
struct CaptureSession {
  uint64_t device_id{0};
  uint64_t boot_id{0};
  uint64_t session_id{0};
  uint64_t next_sequence{1};
  std::array<char, 49> label{};
  bool active{false};
};

// 活动批次一旦交给 uploader，在成功或最终失败前保持内容和序号不变，支持幂等重试。
struct UploadBatch {
  CaptureSession session{};
  uint64_t first_sequence{0};
  uint64_t last_sequence{0};
  uint8_t count{0};
  uint8_t attempt{0};
  std::array<CaptureRecord, CAPTURE_BATCH_CAPACITY> records{};

  bool empty() const { return count == 0; }
  void clear() {
    first_sequence = 0;
    last_sequence = 0;
    count = 0;
    attempt = 0;
  }
};

}  // namespace esphome::uart_proxy
