#include "interceptor.h"

namespace esphome::uart_proxy {

bool Interceptor::add_rule(const InterceptorRule &rule) {
  if (count_ >= rules_.size())
    return false;
  size_t insert = count_;
  // 插入排序在配置阶段执行；运行期 evaluate() 可直接按优先级线性 first-match。
  while (insert > 0) {
    const InterceptorRule &previous = rules_[insert - 1];
    if (previous.priority < rule.priority ||
        (previous.priority == rule.priority && previous.declaration_order <= rule.declaration_order))
      break;
    rules_[insert] = previous;
    insert--;
  }
  rules_[insert] = rule;
  count_++;
  return true;
}

bool Interceptor::matches_(const InterceptorRule &rule, const ParsedFrame &frame) const {
  if (!rule.enabled)
    return false;
  if (rule.has_frame_type && rule.frame_type != frame.frame_type)
    return false;
  if (rule.has_subcommand && (!frame.has_subcommand || rule.subcommand != frame.subcommand))
    return false;
  if (rule.has_payload_match) {
    const MaskedBytes &match = rule.payload_match;
    if (match.size == 0 || static_cast<size_t>(match.offset) + match.size > frame.payload_size)
      return false;
    for (uint8_t i = 0; i < match.size; i++)
      // mask 为 0 的位不参与比较，允许只匹配一个字段中的部分 bit。
      if ((frame.payload[match.offset + i] & match.mask[i]) != (match.value[i] & match.mask[i]))
        return false;
  }
  // 空 match 永不命中，防止一条配置错误的规则变成“匹配全部”。
  return rule.has_frame_type || rule.has_subcommand || rule.has_payload_match;
}

bool Interceptor::apply_writes_(const InterceptorRule &rule, const ParsedFrame &frame, PayloadBuffer &payload) const {
  // 修改发生在独立 payload 副本上；任一写越界时整条规则失败，不产生部分修改帧。
  if (!payload.assign({frame.payload, frame.payload_size}))
    return false;
  for (uint8_t write_index = 0; write_index < rule.write_count; write_index++) {
    const PayloadWrite &write = rule.writes[write_index];
    if (write.size == 0 || static_cast<size_t>(write.offset) + write.size > payload.size)
      return false;
    for (uint8_t i = 0; i < write.size; i++) {
      const uint8_t old_value = payload.bytes[write.offset + i];
      payload.bytes[write.offset + i] =
          static_cast<uint8_t>((old_value & static_cast<uint8_t>(~write.mask[i])) | (write.value[i] & write.mask[i]));
    }
  }
  return true;
}

InterceptorResult Interceptor::evaluate(ByteSpan original_wire, const ParsedFrame &frame) const {
  InterceptorResult result;
  result.wire.assign(original_wire);
  for (size_t i = 0; i < count_; i++) {
    const InterceptorRule &rule = rules_[i];
    if (!matches_(rule, frame))
      continue;
    result.action = rule.action;
    result.rule_id = rule.id;
    if (rule.action == FilterAction::PASS)
      return result;
    if (rule.action == FilterAction::DROP) {
      result.wire.clear();
      return result;
    }
    PayloadBuffer mutated;
    // MODIFY 统一重编码，确保 length、转义、checksum 和 CRC 与新 payload 一致。
    if (!apply_writes_(rule, frame, mutated) ||
        codec_.encode(frame.frame_type, mutated.span(), frame.uses_crc, result.wire) != DecodeResult::VALID) {
      result.error = true;
      result.wire.clear();
    }
    return result;
  }
  return result;
}

}  // namespace esphome::uart_proxy
