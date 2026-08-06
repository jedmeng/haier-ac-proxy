#include "smartair2_adapter.h"

#include <cmath>

namespace esphome::uart_proxy {

namespace {

// SmartAir2 子命令仅代表当前静态适配器的已知协议族，国内机型需先抓包验证。
constexpr uint16_t SMART_STATUS = 0x4D01;
constexpr uint16_t SMART_POWER_ON = 0x4D02;
constexpr uint16_t SMART_POWER_OFF = 0x4D03;
constexpr uint16_t SMART_CONTROL = 0x4D5F;

uint8_t smart_mode_from_common(uint8_t mode) {
  switch (mode) {
    case 0:
      return 0;
    case 1:
      return 1;
    case 2:
      return 2;
    case 3:
      return 3;
    case 4:
      return 4;
    default:
      return 0;
  }
}

uint8_t smart_fan_from_common(uint8_t fan) {
  static constexpr uint8_t FAN_MAP[] = {3, 2, 1, 0};
  return fan < sizeof(FAN_MAP) ? FAN_MAP[fan] : FAN_MAP[0];
}

uint8_t smart_fan_to_common(uint8_t fan) {
  switch (fan) {
    case 2:
      return 1;
    case 1:
      return 2;
    case 0:
      return 3;
    default:
      return 0;
  }
}

}  // namespace

void Smartair2Adapter::observe_wifi_frame(const ParsedFrame &frame) {
  // 同时观察查询和控制，尽快获得包含设备未知位的完整模板。
  if (frame.frame_type == 0x01 && frame.has_subcommand &&
      (frame.subcommand == SMART_STATUS || frame.subcommand == SMART_CONTROL))
    observe_status_(frame);
}

void Smartair2Adapter::observe_ac_frame(const ParsedFrame &frame) {
  if ((frame.frame_type == 0x02 || frame.frame_type == 0x06) && frame.has_subcommand)
    observe_status_(frame);
}

ResponseDisposition Smartair2Adapter::classify_ac_frame(const ParsedFrame &ac_frame,
                                                         const ActiveTransactionView *active) const {
  if ((ac_frame.frame_type != 0x02 && ac_frame.frame_type != 0x06) || !ac_frame.has_subcommand)
    return ResponseDisposition::UNRELATED;
  if (active == nullptr)
    return ResponseDisposition::UNSOLICITED_STATUS;
  const bool known_response = ac_frame.subcommand == SMART_STATUS || ac_frame.subcommand == SMART_POWER_ON ||
                              ac_frame.subcommand == SMART_POWER_OFF || ac_frame.subcommand == SMART_CONTROL;
  if (!known_response)
    return ResponseDisposition::UNRELATED;
  // SMART_STATUS 可作为控制后的状态确认；其他键不一致时不武断归属。
  if (active->request_key != ac_frame.subcommand && ac_frame.subcommand != SMART_STATUS)
    return ResponseDisposition::AMBIGUOUS;
  if (active->origin == TransactionOrigin::HOME_ASSISTANT)
    return ResponseDisposition::MATCH_ACTIVE_HA_RESPONSE;
  if (active->origin == TransactionOrigin::POLL)
    return ResponseDisposition::MATCH_ACTIVE_POLL_RESPONSE;
  return active->origin == TransactionOrigin::WIFI ? ResponseDisposition::MATCH_ACTIVE_WIFI_RESPONSE
                                                   : ResponseDisposition::UNRELATED;
}

void Smartair2Adapter::observe_status_(const ParsedFrame &frame) {
  if (frame.payload_size < control_template_.size() + 2)
    return;
  const uint8_t *control = frame.payload + 2;
  // 保存全部 24 字节控制区，后续只覆盖用户明确修改的字段。
  for (size_t i = 0; i < control_template_.size(); i++)
    control_template_[i] = control[i];
  has_control_template_ = true;
  last_crc_ = frame.uses_crc;

  state_.ready = true;
  // 这里完成协议字段到公共 climate 模型的单向映射。
  state_.current_temperature = control[1];
  state_.mode = control[11];
  state_.fan_mode = smart_fan_to_common(control[13]);
  state_.power = (control[17] & 0x01U) != 0U;
  state_.target_temperature = 16.0F + control[23] + ((control[17] & 0x20U) != 0U ? 0.5F : 0.0F);
  state_.swing_mode = control[15] != 0 ? 3 : static_cast<uint8_t>(((control[19] & 0x10U) != 0U ? 1U : 0U) |
                                                                  ((control[19] & 0x08U) != 0U ? 2U : 0U));
}

CommandResult Smartair2Adapter::build_climate_transaction(const ClimateCommand &command, WireBuffer &out,
                                                           uint16_t &request_key) const {
  if (command.has_preset)
    return CommandResult::UNSUPPORTED;
  // SmartAir2 开/关有独立命令，可以在尚未拿到状态模板时使用。
  if (command.has_power && !command.has_target_temperature && !command.has_mode && !command.has_fan_mode &&
      !command.has_swing_mode && !command.has_preset) {
    request_key = command.power ? SMART_POWER_ON : SMART_POWER_OFF;
    const uint8_t payload[] = {static_cast<uint8_t>(request_key >> 8U), static_cast<uint8_t>(request_key & 0xFFU)};
    return codec_.encode(0x01, {payload, sizeof(payload)}, last_crc_, out) == DecodeResult::VALID
               ? CommandResult::OK
               : CommandResult::OUTPUT_TOO_SMALL;
  }
  // 温度、模式、风速和摆风会携带整块控制区，因此必须先观察真实模板。
  if (!has_control_template_)
    return CommandResult::NOT_READY;

  std::array<uint8_t, 26> payload{};
  payload[0] = static_cast<uint8_t>(SMART_CONTROL >> 8U);
  payload[1] = static_cast<uint8_t>(SMART_CONTROL & 0xFFU);
  for (size_t i = 0; i < control_template_.size(); i++)
    payload[i + 2] = control_template_[i];
  uint8_t *control = payload.data() + 2;
  // control[5] 是控制报文中的一次性字段，不能直接沿用状态模板值。
  control[5] = 0;
  if (command.has_power)
    control[17] = static_cast<uint8_t>((control[17] & ~0x01U) | (command.power ? 1U : 0U));
  if (command.has_target_temperature) {
    // 与 hOn 类似，SmartAir2 以相对 16°C 的值和独立半度 bit 编码目标温度。
    const float bounded = command.target_temperature < 16.0F ? 16.0F
                           : command.target_temperature > 30.0F ? 30.0F
                                                                : command.target_temperature;
    const float integral = std::floor(bounded);
    control[23] = static_cast<uint8_t>(integral - 16.0F);
    control[17] = static_cast<uint8_t>((control[17] & ~0x20U) | ((bounded - integral) >= 0.49F ? 0x20U : 0U));
  }
  if (command.has_mode) {
    control[11] = smart_mode_from_common(command.mode);
    control[17] |= 0x01U;
  }
  if (command.has_fan_mode)
    control[13] = smart_fan_from_common(command.fan_mode);
  if (command.has_swing_mode) {
    control[15] = command.swing_mode == 3 ? 1 : 0;
    control[19] = static_cast<uint8_t>((control[19] & ~0x18U) |
                                       ((command.swing_mode == 1 ? 0x10U : 0U) |
                                        (command.swing_mode == 2 ? 0x08U : 0U)));
  }
  request_key = SMART_CONTROL;
  // 维持当前设备使用的 CRC 风格，避免把协议族差异写死在公共代理中。
  return codec_.encode(0x01, {payload.data(), payload.size()}, last_crc_, out) == DecodeResult::VALID
             ? CommandResult::OK
             : CommandResult::OUTPUT_TOO_SMALL;
}

}  // namespace esphome::uart_proxy
