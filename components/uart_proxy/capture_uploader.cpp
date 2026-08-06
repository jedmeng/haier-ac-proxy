#include "capture_uploader.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace esphome::uart_proxy {

namespace {

// 序列化器内置 Base64 和 SHA-256，避免在 UART 路径引入动态 JSON/加密对象。
constexpr char BASE64_TABLE[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr uint32_t SHA256_K[64] = {
    0x428A2F98U, 0x71374491U, 0xB5C0FBCFU, 0xE9B5DBA5U, 0x3956C25BU, 0x59F111F1U, 0x923F82A4U, 0xAB1C5ED5U,
    0xD807AA98U, 0x12835B01U, 0x243185BEU, 0x550C7DC3U, 0x72BE5D74U, 0x80DEB1FEU, 0x9BDC06A7U, 0xC19BF174U,
    0xE49B69C1U, 0xEFBE4786U, 0x0FC19DC6U, 0x240CA1CCU, 0x2DE92C6FU, 0x4A7484AAU, 0x5CB0A9DCU, 0x76F988DAU,
    0x983E5152U, 0xA831C66DU, 0xB00327C8U, 0xBF597FC7U, 0xC6E00BF3U, 0xD5A79147U, 0x06CA6351U, 0x14292967U,
    0x27B70A85U, 0x2E1B2138U, 0x4D2C6DFCU, 0x53380D13U, 0x650A7354U, 0x766A0ABBU, 0x81C2C92EU, 0x92722C85U,
    0xA2BFE8A1U, 0xA81A664BU, 0xC24B8B70U, 0xC76C51A3U, 0xD192E819U, 0xD6990624U, 0xF40E3585U, 0x106AA070U,
    0x19A4C116U, 0x1E376C08U, 0x2748774CU, 0x34B0BCB5U, 0x391C0CB3U, 0x4ED8AA4AU, 0x5B9CCA4FU, 0x682E6FF3U,
    0x748F82EEU, 0x78A5636FU, 0x84C87814U, 0x8CC70208U, 0x90BEFFFAU, 0xA4506CEBU, 0xBEF9A3F7U, 0xC67178F2U,
};

constexpr uint32_t rotate_right(uint32_t value, uint8_t bits) {
  return (value >> bits) | (value << (32U - bits));
}

void sha256_transform(uint32_t state[8], const uint8_t block[64]) {
  // 标准 SHA-256 压缩函数；只作用于固定数组，不进行堆分配。
  uint32_t words[64]{};
  for (size_t i = 0; i < 16; i++)
    words[i] = (static_cast<uint32_t>(block[i * 4]) << 24U) |
               (static_cast<uint32_t>(block[i * 4 + 1]) << 16U) |
               (static_cast<uint32_t>(block[i * 4 + 2]) << 8U) | block[i * 4 + 3];
  for (size_t i = 16; i < 64; i++) {
    const uint32_t s0 = rotate_right(words[i - 15], 7) ^ rotate_right(words[i - 15], 18) ^ (words[i - 15] >> 3U);
    const uint32_t s1 = rotate_right(words[i - 2], 17) ^ rotate_right(words[i - 2], 19) ^ (words[i - 2] >> 10U);
    words[i] = words[i - 16] + s0 + words[i - 7] + s1;
  }
  uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
  uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
  for (size_t i = 0; i < 64; i++) {
    const uint32_t s1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
    const uint32_t choice = (e & f) ^ (~e & g);
    const uint32_t t1 = h + s1 + choice + SHA256_K[i] + words[i];
    const uint32_t s0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
    const uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
    const uint32_t t2 = s0 + majority;
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }
  state[0] += a;
  state[1] += b;
  state[2] += c;
  state[3] += d;
  state[4] += e;
  state[5] += f;
  state[6] += g;
  state[7] += h;
}

}  // namespace

const char *capture_initiator_name(CaptureInitiator initiator) {
  switch (initiator) {
    case CaptureInitiator::WIFI_MODULE:
      return "wifi_module";
    case CaptureInitiator::AIR_CONDITIONER:
      return "air_conditioner";
  }
  return "unknown";
}

const char *capture_role_name(CaptureRole role) {
  return role == CaptureRole::REQUEST ? "request" : "response";
}

const char *capture_direction_name(CaptureInitiator initiator, CaptureRole role) {
  return direction_for_capture(initiator, role) == Direction::WIFI_TO_AC ? "wifi_to_ac" : "ac_to_wifi";
}

const char *capture_origin_name(CaptureOrigin origin) {
  switch (origin) {
    case CaptureOrigin::RELAY:
      return "relay";
    case CaptureOrigin::FILTER_MODIFIED:
      return "filter_modified";
    case CaptureOrigin::HOME_ASSISTANT:
      return "ha_bypass";
    case CaptureOrigin::POLL:
      return "proxy_poll";
  }
  return "relay";
}

bool CaptureJsonSerializer::append_(const char *text) {
  // 所有 append 都保留一个 NUL 位置，任一越界直接失败，不生成截断 JSON。
  const size_t length = std::strlen(text);
  if (size_ + length >= buffer_.size())
    return false;
  std::memcpy(buffer_.data() + size_, text, length);
  size_ += length;
  buffer_[size_] = '\0';
  return true;
}

bool CaptureJsonSerializer::append_format_(const char *format, ...) {
  if (size_ >= buffer_.size())
    return false;
  va_list args;
  va_start(args, format);
  const int written = std::vsnprintf(buffer_.data() + size_, buffer_.size() - size_, format, args);
  va_end(args);
  if (written < 0 || static_cast<size_t>(written) >= buffer_.size() - size_)
    return false;
  size_ += static_cast<size_t>(written);
  return true;
}

bool CaptureJsonSerializer::append_json_string_(const char *text) {
  // session label 来自用户配置，必须执行 JSON 转义后才能写入 payload。
  if (!append_("\""))
    return false;
  for (; *text != '\0'; text++) {
    if (*text == '"' || *text == '\\') {
      const char escaped[] = {'\\', *text, '\0'};
      if (!append_(escaped))
        return false;
    } else if (static_cast<unsigned char>(*text) < 0x20U) {
      if (!append_format_("\\u%04x", static_cast<unsigned int>(static_cast<unsigned char>(*text))))
        return false;
    } else {
      const char value[] = {*text, '\0'};
      if (!append_(value))
        return false;
    }
  }
  return append_("\"");
}

bool CaptureJsonSerializer::append_base64_(const uint8_t *data, size_t size) {
  for (size_t index = 0; index < size; index += 3) {
    const uint32_t a = data[index];
    const uint32_t b = index + 1 < size ? data[index + 1] : 0;
    const uint32_t c = index + 2 < size ? data[index + 2] : 0;
    const uint32_t value = (a << 16U) | (b << 8U) | c;
    char encoded[5] = {
        BASE64_TABLE[(value >> 18U) & 0x3FU],
        BASE64_TABLE[(value >> 12U) & 0x3FU],
        index + 1 < size ? BASE64_TABLE[(value >> 6U) & 0x3FU] : '=',
        index + 2 < size ? BASE64_TABLE[value & 0x3FU] : '=',
        '\0',
    };
    if (!append_(encoded))
      return false;
  }
  return true;
}

void CaptureJsonSerializer::compute_digest_() {
  // digest 覆盖尚未带 payload_sha256 字段的规范化 JSON，服务端可重算验证。
  uint32_t state[8] = {0x6A09E667U, 0xBB67AE85U, 0x3C6EF372U, 0xA54FF53AU,
                       0x510E527FU, 0x9B05688CU, 0x1F83D9ABU, 0x5BE0CD19U};
  size_t offset = 0;
  while (size_ - offset >= 64) {
    sha256_transform(state, reinterpret_cast<const uint8_t *>(buffer_.data() + offset));
    offset += 64;
  }
  uint8_t final_blocks[128]{};
  const size_t remaining = size_ - offset;
  std::memcpy(final_blocks, buffer_.data() + offset, remaining);
  final_blocks[remaining] = 0x80;
  const size_t padded_size = remaining < 56 ? 64 : 128;
  const uint64_t bit_length = static_cast<uint64_t>(size_) * 8U;
  for (size_t i = 0; i < 8; i++)
    final_blocks[padded_size - 1 - i] = static_cast<uint8_t>(bit_length >> (i * 8U));
  sha256_transform(state, final_blocks);
  if (padded_size == 128)
    sha256_transform(state, final_blocks + 64);
  for (size_t i = 0; i < 8; i++)
    std::snprintf(digest_hex_.data() + i * 8, 9, "%08x", static_cast<unsigned int>(state[i]));
}

bool CaptureJsonSerializer::serialize(const UploadBatch &batch) {
  size_ = 0;
  buffer_[0] = '\0';
  if (batch.empty())
    return false;
  if (!append_format_(
          "{\"schema_version\":2,\"device_id\":\"%016llx\",\"boot_id\":\"%016llx\","
          "\"session_id\":\"%016llx\",\"session_label\":",
          static_cast<unsigned long long>(batch.session.device_id),
          static_cast<unsigned long long>(batch.session.boot_id),
          static_cast<unsigned long long>(batch.session.session_id)) ||
      !append_json_string_(batch.session.label.data()) ||
      !append_format_(
          ",\"batch_id\":\"%016llx:%llu-%llu\","
          "\"first_sequence\":%llu,\"last_sequence\":%llu,\"records\":[",
          static_cast<unsigned long long>(batch.session.session_id),
          static_cast<unsigned long long>(batch.first_sequence),
          static_cast<unsigned long long>(batch.last_sequence),
          static_cast<unsigned long long>(batch.first_sequence),
          static_cast<unsigned long long>(batch.last_sequence)))
    return false;

  for (uint8_t i = 0; i < batch.count; i++) {
    const CaptureRecord &record = batch.records[i];
    if (i != 0 && !append_(","))
      return false;
    if (!append_format_(
            "{\"sequence\":%llu,\"initiator\":\"%s\",\"role\":\"%s\",\"direction\":\"%s\","
            "\"monotonic_us\":%llu,\"duration_us\":%u,\"data_base64\":\"",
            static_cast<unsigned long long>(record.sequence), capture_initiator_name(record.initiator),
            capture_role_name(record.role), capture_direction_name(record.initiator, record.role),
            static_cast<unsigned long long>(record.monotonic_us),
            static_cast<unsigned int>(record.duration_us)))
      return false;
    if (!append_base64_(record.data.data(), record.size))
      return false;
    if (!append_format_(
            "\",\"dropped_before\":%u,\"flags\":%u,\"origin\":\"%s\","
            "\"exchange_sequence\":%u,\"transaction_sequence\":%u}",
            static_cast<unsigned int>(record.dropped_before), static_cast<unsigned int>(record.flags),
            capture_origin_name(record.origin), static_cast<unsigned int>(record.exchange_sequence),
            static_cast<unsigned int>(record.transaction_sequence)))
      return false;
  }
  if (!append_("]}"))
    return false;
  compute_digest_();
  // digest 是顶层最后一个字段；先覆盖末尾 }，再追加 digest 和新的结束符。
  if (size_ == 0 || buffer_[size_ - 1] != '}')
    return false;
  size_--;
  buffer_[size_] = '\0';
  return append_format_(",\"payload_sha256\":\"%s\"}", digest_hex_.data());
}

HttpBatchResult CaptureJsonSerializer::classify_http_result(int status_code, bool transport_error) {
  // 所有失败都会重试；通常可恢复的状态使用指数退避，其他 3xx/4xx 降为最低频率探测。
  if (transport_error || status_code <= 0)
    return HttpBatchResult::RETRYABLE;
  if (status_code >= 200 && status_code <= 299)
    return HttpBatchResult::SUCCEEDED;
  if (status_code == 408 || status_code == 425 || status_code == 429 ||
      (status_code >= 500 && status_code <= 599))
    return HttpBatchResult::RETRYABLE;
  return HttpBatchResult::SLOW_RETRY;
}

}  // namespace esphome::uart_proxy
