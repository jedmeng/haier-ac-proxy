#pragma once

#include "core_types.h"

namespace esphome::uart_proxy {

// 海尔 wire frame 编解码器。编码器统一负责转义、checksum 和可选 CRC，
// 拦截器修改 payload 后必须重新经过这里，不能复用旧完整性字段。
class HaierFrameCodec {
 public:
  static constexpr uint8_t SEPARATOR = 0xFF;
  static constexpr uint8_t ESCAPE_POST_BYTE = 0x55;
  static constexpr uint8_t LOGICAL_HEADER_SIZE = 10;
  static constexpr uint8_t PURE_HEADER_SIZE = 8;
  static constexpr uint8_t CRC_FLAG = 0x40;
  static constexpr uint8_t MAX_LENGTH_FIELD = 0xF1;

  DecodeResult decode(ByteSpan wire, ParsedFrame &out, PayloadBuffer &payload) const;
  DecodeResult encode(uint8_t frame_type, ByteSpan payload, bool use_crc, WireBuffer &out) const;
  DecodeResult encode(const ParsedFrame &frame, WireBuffer &out) const {
    return encode(frame.frame_type, {frame.payload, frame.payload_size}, frame.uses_crc, out);
  }

  static uint8_t checksum(ByteSpan logical);
  static uint16_t crc16_arc(ByteSpan logical);
};

// 增量组帧器只判断“候选帧边界”，最终合法性仍由 ProtocolAdapter::decode_wire() 决定。
// 当超时或溢出时返回原始 wire，调用方可选择保守透传。
class FrameAssembler {
 public:
  enum class Event : uint8_t { NONE, FRAME, RAW_TIMEOUT, BUFFER_OVERFLOW };

  struct Result {
    Event event{Event::NONE};
    WireBuffer wire{};
  };

  void set_inter_byte_timeout(uint32_t timeout_ms) { inter_byte_timeout_ms_ = timeout_ms; }
  void set_frame_timeout(uint32_t timeout_ms) { frame_timeout_ms_ = timeout_ms; }
  Result push(uint8_t byte, uint32_t now_ms);
  Result poll(uint32_t now_ms);
  void reset();

 private:
  bool likely_complete_() const;

  WireBuffer buffer_{};
  uint32_t first_byte_ms_{0};
  uint32_t last_byte_ms_{0};
  uint32_t inter_byte_timeout_ms_{20};
  uint32_t frame_timeout_ms_{500};
};

}  // namespace esphome::uart_proxy
