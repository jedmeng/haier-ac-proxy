#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core_types.h"
#include "frame_codec.h"

namespace esphome::uart_proxy {

constexpr size_t MAX_INTERCEPTOR_RULES = 32;
constexpr size_t MAX_RULE_MATCH_BYTES = 32;
constexpr size_t MAX_RULE_WRITES = 8;

// 掩码匹配语义：(payload & mask) == (value & mask)。
struct MaskedBytes {
  uint16_t offset{0};
  uint8_t size{0};
  std::array<uint8_t, MAX_RULE_MATCH_BYTES> value{};
  std::array<uint8_t, MAX_RULE_MATCH_BYTES> mask{};
};

// 定长掩码写入不会改变 payload 长度，避免破坏未知字段的相对偏移。
struct PayloadWrite {
  uint16_t offset{0};
  uint8_t size{0};
  std::array<uint8_t, MAX_RULE_MATCH_BYTES> value{};
  std::array<uint8_t, MAX_RULE_MATCH_BYTES> mask{};
};

// 规则在加入 Interceptor 时按 priority、declaration_order 排序。
struct InterceptorRule {
  uint16_t id{0};
  uint16_t priority{100};
  uint8_t declaration_order{0};
  bool enabled{true};
  bool has_frame_type{false};
  uint8_t frame_type{0};
  bool has_subcommand{false};
  uint16_t subcommand{0};
  bool has_payload_match{false};
  MaskedBytes payload_match{};
  FilterAction action{FilterAction::PASS};
  uint8_t write_count{0};
  std::array<PayloadWrite, MAX_RULE_WRITES> writes{};
};

// evaluate() 始终返回独立 wire 副本；DROP 时为空，MODIFY 时已重算完整性字段。
struct InterceptorResult {
  FilterAction action{FilterAction::PASS};
  uint16_t rule_id{0};
  bool error{false};
  WireBuffer wire{};
};

// WiFi→空调方向的 first-match 拦截器；不处理空调→WiFi 数据。
class Interceptor {
 public:
  bool add_rule(const InterceptorRule &rule);
  void clear() { count_ = 0; }
  size_t size() const { return count_; }
  InterceptorResult evaluate(ByteSpan original_wire, const ParsedFrame &frame) const;

 private:
  bool matches_(const InterceptorRule &rule, const ParsedFrame &frame) const;
  bool apply_writes_(const InterceptorRule &rule, const ParsedFrame &frame, PayloadBuffer &payload) const;

  std::array<InterceptorRule, MAX_INTERCEPTOR_RULES> rules_{};
  size_t count_{0};
  HaierFrameCodec codec_{};
};

}  // namespace esphome::uart_proxy
