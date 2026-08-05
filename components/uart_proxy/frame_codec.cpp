#include "frame_codec.h"

namespace esphome::uart_proxy {

namespace {

bool append_escaped(WireBuffer &out, uint8_t value) {
  // 线上每个 0xFF 后追加 0x55；调用方统一使用本函数，避免 checksum/CRC 字节漏转义。
  if (!out.append(value))
    return false;
  if (value == HaierFrameCodec::SEPARATOR && !out.append(HaierFrameCodec::ESCAPE_POST_BYTE))
    return false;
  return true;
}

bool elapsed_more_than(uint32_t now_ms, uint32_t then_ms, uint32_t timeout_ms) {
  // 有符号差值既支持 millis() 回绕，也避免同一主循环内较旧的 poll 时间戳触发无符号下溢。
  return static_cast<int32_t>(now_ms - then_ms) > static_cast<int32_t>(timeout_ms);
}

}  // namespace

uint8_t HaierFrameCodec::checksum(ByteSpan logical) {
  // 通用累加函数主要供测试和协议适配器使用；wire 特殊转义 checksum 在 encode/decode 中处理。
  uint8_t sum = 0;
  for (size_t i = 0; i < logical.size; i++)
    sum = static_cast<uint8_t>(sum + logical[i]);
  return sum;
}

uint16_t HaierFrameCodec::crc16_arc(ByteSpan logical) {
  uint16_t crc = 0;
  for (size_t i = 0; i < logical.size; i++) {
    crc ^= logical[i];
    for (uint8_t bit = 0; bit < 8; bit++)
      crc = (crc & 1U) != 0U ? static_cast<uint16_t>((crc >> 1U) ^ 0xA001U) : static_cast<uint16_t>(crc >> 1U);
  }
  return crc;
}

DecodeResult HaierFrameCodec::decode(ByteSpan wire, ParsedFrame &out, PayloadBuffer &payload) const {
  // 先验证双 0xFF 帧头，再从第三个字节开始去除 0xFF 0x55 转义。
  if (wire.size < LOGICAL_HEADER_SIZE)
    return DecodeResult::INCOMPLETE;
  if (wire[0] != SEPARATOR || wire[1] != SEPARATOR)
    return DecodeResult::INVALID_HEADER;

  FixedBytes<MAX_LOGICAL_FRAME_SIZE + 3> logical;
  for (size_t index = 2; index < wire.size; index++) {
    const uint8_t value = wire[index];
    if (!logical.append(value))
      return DecodeResult::INVALID_LENGTH;
    if (value == SEPARATOR) {
      // 0x55 只作为转义后缀存在，不写入 logical。
      if (++index >= wire.size)
        return DecodeResult::INCOMPLETE;
      if (wire[index] != ESCAPE_POST_BYTE)
        return DecodeResult::INVALID_ESCAPE;
    }
  }

  if (logical.size < PURE_HEADER_SIZE + 1)
    return DecodeResult::INCOMPLETE;
  const uint8_t length = logical.bytes[0];
  if (length < PURE_HEADER_SIZE || length > MAX_LENGTH_FIELD)
    return DecodeResult::INVALID_LENGTH;
  const bool use_crc = (logical.bytes[1] & CRC_FLAG) != 0;
  // expected 包含 length 字段覆盖的逻辑内容、checksum 以及可选的 2 字节 CRC。
  const size_t expected = static_cast<size_t>(length) + 1U + (use_crc ? 2U : 0U);
  if (logical.size < expected)
    return DecodeResult::INCOMPLETE;
  if (logical.size != expected)
    return DecodeResult::INVALID_LENGTH;

  const size_t payload_size = static_cast<size_t>(length) - PURE_HEADER_SIZE;
  if (payload_size > payload.capacity())
    return DecodeResult::OUTPUT_TOO_SMALL;
  const size_t checksum_index = static_cast<size_t>(length);

  // 海尔 checksum 对 length 到 payload 的线上表示求和，因此每个被转义的 0xFF 还要加 0x55。
  uint8_t calculated_checksum = 0;
  for (size_t i = 0; i < checksum_index; i++) {
    calculated_checksum = static_cast<uint8_t>(calculated_checksum + logical.bytes[i]);
    if (logical.bytes[i] == SEPARATOR)
      calculated_checksum = static_cast<uint8_t>(calculated_checksum + ESCAPE_POST_BYTE);
  }
  if (calculated_checksum != logical.bytes[checksum_index])
    return DecodeResult::INVALID_CHECKSUM;

  if (use_crc) {
    const uint16_t calculated_crc = crc16_arc({logical.bytes.data(), checksum_index});
    const uint16_t transmitted_crc =
        static_cast<uint16_t>((static_cast<uint16_t>(logical.bytes[checksum_index + 1]) << 8U) |
                              logical.bytes[checksum_index + 2]);
    if (calculated_crc != transmitted_crc)
      return DecodeResult::INVALID_CRC;
  }

  payload.size = static_cast<uint16_t>(payload_size);
  for (size_t i = 0; i < payload_size; i++)
    payload.bytes[i] = logical.bytes[PURE_HEADER_SIZE + i];
  out.frame_type = logical.bytes[PURE_HEADER_SIZE - 1];
  out.uses_crc = use_crc;
  out.payload = payload.bytes.data();
  out.payload_size = payload.size;
  out.has_subcommand = payload_size >= 2;
  out.subcommand =
      out.has_subcommand ? static_cast<uint16_t>((static_cast<uint16_t>(payload.bytes[0]) << 8U) | payload.bytes[1]) : 0;
  return DecodeResult::VALID;
}

DecodeResult HaierFrameCodec::encode(uint8_t frame_type, ByteSpan payload, bool use_crc, WireBuffer &out) const {
  if (payload.size > MAX_PAYLOAD_SIZE)
    return DecodeResult::INVALID_LENGTH;

  FixedBytes<MAX_LOGICAL_FRAME_SIZE> logical;
  // 先构造不含帧头、checksum 和 CRC 的逻辑区，再统一计算完整性字段。
  const uint8_t length = static_cast<uint8_t>(PURE_HEADER_SIZE + payload.size);
  logical.append(length);
  logical.append(use_crc ? CRC_FLAG : 0);
  for (uint8_t i = 0; i < 5; i++)
    logical.append(0);
  logical.append(frame_type);
  for (size_t i = 0; i < payload.size; i++)
    logical.append(payload[i]);

  uint8_t sum = 0;
  for (size_t i = 0; i < logical.size; i++) {
    sum = static_cast<uint8_t>(sum + logical.bytes[i]);
    if (logical.bytes[i] == SEPARATOR)
      sum = static_cast<uint8_t>(sum + ESCAPE_POST_BYTE);
  }
  const uint16_t crc = use_crc ? crc16_arc(logical.span()) : 0;

  out.clear();
  // wire 以两个未转义的 0xFF 开始，后续所有逻辑字节和完整性字节都执行转义。
  if (!out.append(SEPARATOR) || !out.append(SEPARATOR))
    return DecodeResult::OUTPUT_TOO_SMALL;
  for (size_t i = 0; i < logical.size; i++)
    if (!append_escaped(out, logical.bytes[i]))
      return DecodeResult::OUTPUT_TOO_SMALL;
  if (!append_escaped(out, sum))
    return DecodeResult::OUTPUT_TOO_SMALL;
  if (use_crc) {
    if (!append_escaped(out, static_cast<uint8_t>(crc >> 8U)) ||
        !append_escaped(out, static_cast<uint8_t>(crc & 0xFFU)))
      return DecodeResult::OUTPUT_TOO_SMALL;
  }
  return DecodeResult::VALID;
}

FrameAssembler::Result FrameAssembler::push(uint8_t byte, uint32_t now_ms) {
  Result result;
  if (buffer_.empty()) {
    first_byte_ms_ = now_ms;
  } else if (elapsed_more_than(now_ms, last_byte_ms_, inter_byte_timeout_ms_)) {
    // 缓冲数据超时时先作为 RAW 交出，当前字节用于开启下一数据单元。
    result.event = Event::RAW_TIMEOUT;
    result.wire = buffer_;
    reset();
    first_byte_ms_ = now_ms;
  }
  last_byte_ms_ = now_ms;
  if (!buffer_.append(byte)) {
    // 返回缓冲区可容纳的数据；触发溢出的字节无法安全保存，显式报告诊断。
    result.event = Event::BUFFER_OVERFLOW;
    result.wire = buffer_;
    reset();
    return result;
  }
  if (likely_complete_()) {
    result.event = Event::FRAME;
    result.wire = buffer_;
    reset();
  }
  return result;
}

FrameAssembler::Result FrameAssembler::poll(uint32_t now_ms) {
  Result result;
  if (!buffer_.empty() && (elapsed_more_than(now_ms, last_byte_ms_, inter_byte_timeout_ms_) ||
                           elapsed_more_than(now_ms, first_byte_ms_, frame_timeout_ms_))) {
    result.event = Event::RAW_TIMEOUT;
    result.wire = buffer_;
    reset();
  }
  return result;
}

void FrameAssembler::reset() {
  buffer_.clear();
  first_byte_ms_ = 0;
  last_byte_ms_ = 0;
}

bool FrameAssembler::likely_complete_() const {
  // 这里只按帧头、length、CRC 标志和转义长度估算边界，不做 checksum/CRC 验证。
  if (buffer_.size < HaierFrameCodec::LOGICAL_HEADER_SIZE || buffer_.bytes[0] != HaierFrameCodec::SEPARATOR ||
      buffer_.bytes[1] != HaierFrameCodec::SEPARATOR)
    return false;

  size_t logical_count = 0;
  uint8_t length = 0;
  bool use_crc = false;
  for (size_t index = 2; index < buffer_.size; index++) {
    const uint8_t value = buffer_.bytes[index];
    if (logical_count == 0)
      length = value;
    else if (logical_count == 1)
      use_crc = (value & HaierFrameCodec::CRC_FLAG) != 0;
    logical_count++;
    if (value == HaierFrameCodec::SEPARATOR) {
      if (++index >= buffer_.size || buffer_.bytes[index] != HaierFrameCodec::ESCAPE_POST_BYTE)
        return false;
    }
  }
  if (length < HaierFrameCodec::PURE_HEADER_SIZE || length > HaierFrameCodec::MAX_LENGTH_FIELD)
    return false;
  return logical_count == static_cast<size_t>(length) + 1U + (use_crc ? 2U : 0U);
}

}  // namespace esphome::uart_proxy
