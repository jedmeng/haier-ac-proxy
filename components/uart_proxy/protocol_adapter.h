#pragma once

#include "core_types.h"
#include "frame_codec.h"

namespace esphome::uart_proxy {

enum class AdapterKey : uint8_t { NONE, HON, SMARTAIR2, EXTERNAL };

// 请求特征由适配器提取，公共代理仅用这些特征管理超时和响应关联。
struct RequestTraits {
  bool expects_response{true};
  uint8_t expected_frame_type{0x02};
  uint16_t request_key{0};
};

// 只向适配器暴露当前活动事务的最小只读信息，避免协议层依赖完整队列实现。
struct ActiveTransactionView {
  TransactionOrigin origin{TransactionOrigin::RAW};
  uint8_t request_frame_type{0};
  uint16_t request_key{0};
};

enum class CommandResult : uint8_t { OK, NOT_READY, UNSUPPORTED, OUTPUT_TOO_SMALL };

/**
 * 协议插件的稳定边界。
 *
 * 适配器只负责“理解字节”：解码、响应归属、被动状态维护和 HA 命令编码。
 * 它不得直接操作 UART、事务队列、HTTP 或 ESPHome 实体，这些职责由 UartProxy 统一承担。
 * 新协议若不采用当前 HaierFrameCodec 格式，可以覆盖 decode_wire()。
 */
class ProtocolAdapter {
 public:
  virtual ~ProtocolAdapter() = default;
  virtual AdapterKey key() const = 0;
  virtual const char *key_name() const = 0;

  virtual DecodeResult decode_wire(ByteSpan wire, ParsedFrame &out, PayloadBuffer &payload) const {
    return codec_.decode(wire, out, payload);
  }
  virtual RequestTraits classify_request(const ParsedFrame &request) const;
  virtual ResponseDisposition classify_ac_frame(const ParsedFrame &ac_frame,
                                                  const ActiveTransactionView *active) const;
  virtual void observe_wifi_frame(const ParsedFrame &frame) = 0;
  virtual void observe_ac_frame(const ParsedFrame &frame) = 0;
  virtual CommandResult transform_forwarded_request(const ParsedFrame &, WireBuffer &, bool &modified) const {
    modified = false;
    return CommandResult::OK;
  }
  virtual CommandResult build_climate_transaction(const ClimateCommand &command, WireBuffer &out,
                                                   uint16_t &request_key) const = 0;
  virtual ClimateStateSnapshot climate_state() const = 0;

 protected:
  // hOn/SmartAir2 共用现有海尔帧格式；第三方实现可忽略或替换该 codec。
  HaierFrameCodec codec_{};
};

inline RequestTraits ProtocolAdapter::classify_request(const ParsedFrame &request) const {
  // 默认规则对应现有两种协议的常见请求/响应类型；新协议可覆盖此函数。
  RequestTraits traits;
  traits.expects_response = request.frame_type != 0x05;
  traits.expected_frame_type = request.frame_type == 0x01 ? 0x02 : 0x05;
  traits.request_key = request.has_subcommand ? request.subcommand : request.frame_type;
  return traits;
}

inline ResponseDisposition ProtocolAdapter::classify_ac_frame(const ParsedFrame &ac_frame,
                                                               const ActiveTransactionView *active) const {
  // 默认实现刻意保守：无法证明是响应的帧只作为主动状态或无关帧处理。
  if (ac_frame.frame_type != 0x02 && ac_frame.frame_type != 0x05 && ac_frame.frame_type != 0x06)
    return ResponseDisposition::UNRELATED;
  if (active == nullptr)
    return ac_frame.frame_type == 0x02 || ac_frame.frame_type == 0x06
               ? ResponseDisposition::UNSOLICITED_STATUS
               : ResponseDisposition::UNRELATED;
  if (active->origin == TransactionOrigin::HOME_ASSISTANT)
    return ResponseDisposition::MATCH_ACTIVE_HA_RESPONSE;
  if (active->origin == TransactionOrigin::POLL)
    return ResponseDisposition::MATCH_ACTIVE_POLL_RESPONSE;
  if (active->origin == TransactionOrigin::WIFI)
    return ResponseDisposition::MATCH_ACTIVE_WIFI_RESPONSE;
  return ResponseDisposition::UNRELATED;
}

}  // namespace esphome::uart_proxy
