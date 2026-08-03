#include "hon_adapter.h"

#include <cmath>

namespace esphome::uart_proxy {

namespace {

// hOn 子命令值来自已知海外协议实现，只能在抓包确认兼容后启用本适配器。
constexpr uint16_t HON_GET_USER_DATA = 0x4D01;
constexpr uint16_t HON_SET_SINGLE_POWER = 0x5D01;
constexpr uint16_t HON_SET_GROUP = 0x6001;

uint8_t hon_mode_from_common(uint8_t mode) {
  switch (mode) {
    case 0:
      return 0;  // auto
    case 1:
      return 1;  // cool
    case 2:
      return 4;  // heat
    case 3:
      return 6;  // fan
    case 4:
      return 2;  // dry
    default:
      return 0;
  }
}

uint8_t hon_fan_from_common(uint8_t fan) {
  static constexpr uint8_t FAN_MAP[] = {5, 3, 2, 1};  // auto, low, medium, high
  return fan < sizeof(FAN_MAP) ? FAN_MAP[fan] : FAN_MAP[0];
}

uint8_t hon_mode_to_common(uint8_t mode) {
  switch (mode) {
    case 1:
      return 1;  // cool
    case 4:
      return 2;  // heat
    case 6:
      return 3;  // fan
    case 2:
      return 4;  // dry
    default:
      return 0;  // auto
  }
}

uint8_t hon_fan_to_common(uint8_t fan) {
  switch (fan) {
    case 3:
      return 1;  // low
    case 2:
      return 2;  // medium
    case 1:
      return 3;  // high
    default:
      return 0;  // auto
  }
}

}  // namespace

void HonAdapter::observe_wifi_frame(const ParsedFrame &frame) {
  // 原 WiFi 的组控制/状态请求也可能携带可复用控制模板。
  if (frame.frame_type == 0x01 && frame.has_subcommand &&
      (frame.subcommand == HON_SET_GROUP || frame.subcommand == HON_GET_USER_DATA))
    observe_status_(frame);
}

void HonAdapter::observe_air_frame(const ParsedFrame &frame) {
  if ((frame.frame_type == 0x02 || frame.frame_type == 0x06) && frame.has_subcommand)
    observe_status_(frame);
}

void HonAdapter::observe_status_(const ParsedFrame &frame) {
  if (frame.payload_size < 12)
    return;
  // 前两个 payload 字节是 subcommand，后续 10 字节为需要原样保留未知位的控制区。
  const uint8_t *control = frame.payload + 2;
  for (size_t i = 0; i < control_template_.size(); i++)
    control_template_[i] = control[i];
  has_control_template_ = true;
  last_crc_ = frame.uses_crc;

  state_.ready = true;
  // 统一状态只抽取已知字段；未解释的 bit 仍保存在 control_template_ 中供后续控制复用。
  state_.target_temperature = 16.0F + control[0] + ((control[4] & 0x04U) != 0U ? 0.5F : 0.0F);
  state_.power = (control[5] & 0x01U) != 0U;
  state_.mode = hon_mode_to_common(static_cast<uint8_t>((control[2] >> 5U) & 0x07U));
  state_.fan_mode = hon_fan_to_common(static_cast<uint8_t>(control[2] & 0x07U));
  state_.swing_mode = static_cast<uint8_t>(((control[1] & 0x0FU) == 0x0CU ? 1U : 0U) |
                                           ((control[7] & 0x07U) == 0x07U ? 2U : 0U));
  if (frame.payload_size >= 13)
    state_.current_temperature = static_cast<float>(frame.payload[12]) * 0.5F;
}

ResponseDisposition HonAdapter::classify_air_frame(const ParsedFrame &air_frame,
                                                    const ActiveTransactionView *active) const {
  if ((air_frame.frame_type != 0x02 && air_frame.frame_type != 0x06) || !air_frame.has_subcommand)
    return ResponseDisposition::UNRELATED;
  if (active == nullptr)
    return ResponseDisposition::UNSOLICITED_STATUS;
  const bool known_response = air_frame.subcommand == HON_GET_USER_DATA || air_frame.subcommand == HON_SET_GROUP ||
                              air_frame.subcommand == HON_SET_SINGLE_POWER;
  if (!known_response)
    return ResponseDisposition::UNRELATED;
  // 状态查询响应可以作为多类控制后的状态确认；其他不一致键只能标为歧义。
  if (active->request_key != air_frame.subcommand && air_frame.subcommand != HON_GET_USER_DATA)
    return ResponseDisposition::AMBIGUOUS;
  return active->origin == TransactionOrigin::HOME_ASSISTANT
             ? ResponseDisposition::MATCH_ACTIVE_HA_RESPONSE
             : ResponseDisposition::MATCH_ACTIVE_WIFI_RESPONSE;
}

CommandResult HonAdapter::build_climate_transaction(const ClimateCommand &command, WireBuffer &out,
                                                     uint16_t &request_key) const {
  // 纯开关拥有独立短命令，不依赖先前观察到的控制模板。
  if (command.has_power && !command.has_target_temperature && !command.has_mode && !command.has_fan_mode &&
      !command.has_swing_mode) {
    const uint8_t data[] = {static_cast<uint8_t>(HON_SET_SINGLE_POWER >> 8U),
                            static_cast<uint8_t>(HON_SET_SINGLE_POWER & 0xFFU), 0x00,
                            static_cast<uint8_t>(command.power ? 1 : 0)};
    request_key = HON_SET_SINGLE_POWER;
    return codec_.encode(0x01, {data, sizeof(data)}, last_crc_, out) == DecodeResult::VALID ? CommandResult::OK
                                                                                          : CommandResult::OUTPUT_TOO_SMALL;
  }
  // 组合控制必须以真实设备模板为基线，不能自行猜测未知控制位。
  if (!has_control_template_)
    return CommandResult::NOT_READY;

  std::array<uint8_t, 12> payload{};
  payload[0] = static_cast<uint8_t>(HON_SET_GROUP >> 8U);
  payload[1] = static_cast<uint8_t>(HON_SET_GROUP & 0xFFU);
  for (size_t i = 0; i < control_template_.size(); i++)
    payload[i + 2] = control_template_[i];
  uint8_t *control = payload.data() + 2;
  if (command.has_power) {
    control[5] = static_cast<uint8_t>((control[5] & ~0x01U) | (command.power ? 0x01U : 0U));
  }
  if (command.has_target_temperature) {
    // 协议使用相对 16°C 的整数值，并以独立 bit 表示 0.5°C。
    const float bounded = command.target_temperature < 16.0F ? 16.0F
                           : command.target_temperature > 30.0F ? 30.0F
                                                                : command.target_temperature;
    const float integral = std::floor(bounded);
    control[0] = static_cast<uint8_t>(integral - 16.0F);
    control[4] = static_cast<uint8_t>((control[4] & ~0x04U) | ((bounded - integral) >= 0.49F ? 0x04U : 0U));
  }
  if (command.has_mode) {
    control[2] = static_cast<uint8_t>((control[2] & 0x1FU) | (hon_mode_from_common(command.mode) << 5U));
    control[5] |= 0x01U;
  }
  if (command.has_fan_mode)
    control[2] = static_cast<uint8_t>((control[2] & 0xF8U) | hon_fan_from_common(command.fan_mode));
  if (command.has_swing_mode) {
    control[1] = static_cast<uint8_t>((control[1] & 0xF0U) |
                                      ((command.swing_mode == 1 || command.swing_mode == 3) ? 0x0CU : 0x06U));
    control[7] = static_cast<uint8_t>((control[7] & 0xF8U) |
                                      ((command.swing_mode == 2 || command.swing_mode == 3) ? 0x07U : 0x00U));
  }
  request_key = HON_SET_GROUP;
  // last_crc_ 保持与最近一次真实设备通信一致，兼容有 CRC/无 CRC 的变体。
  return codec_.encode(0x01, {payload.data(), payload.size()}, last_crc_, out) == DecodeResult::VALID
             ? CommandResult::OK
             : CommandResult::OUTPUT_TOO_SMALL;
}

}  // namespace esphome::uart_proxy
