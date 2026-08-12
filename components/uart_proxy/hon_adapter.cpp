#include "hon_adapter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace esphome::uart_proxy {

namespace {

constexpr uint16_t HON_USER_DATA_RESPONSE = 0x6D01;
constexpr uint16_t HON_BIG_DATA_RESPONSE = 0x7D01;
constexpr uint16_t HON_SET_SINGLE_POWER = 0x5D01;
constexpr uint16_t HON_SET_GROUP = 0x6001;
constexpr uint16_t HON_QUERY_REGULAR = 0x4D01;
constexpr uint16_t HON_QUERY_EXTENDED = 0x4DFE;

constexpr const char *HON_ALARM_NAMES[] = {
    "室外模块故障",
    "室外除霜传感器故障",
    "室外压缩机排气传感器故障",
    "室外 EEPROM 异常",
    "室内盘管传感器故障",
    "室内外通信故障",
    "电源过压保护",
    "面板与室内机通信故障",
    "室外压缩机过热保护",
    "室外环境传感器异常",
    "水满保护",
    "室内 EEPROM 故障",
    "室外出风传感器故障",
    "CBD 与模块通信故障",
    "室内直流风机故障",
    "室外直流风机故障",
    "门开关故障",
    "滤网清洁提醒",
    "缺水保护",
    "湿度传感器故障",
    "室内温度传感器故障",
    "机械手限位故障",
    "室内 PM2.5 传感器故障",
    "室外 PM2.5 传感器故障",
    "室内制热过载/高负荷告警",
    "室外交流电流保护",
    "室外压缩机运行异常",
    "室外直流电流保护",
    "室外空载故障",
    "CT 电流异常",
    "室内制冷防冻结保护",
    "高低压保护",
    "压缩机排气温度过高",
    "室外蒸发器传感器故障",
    "室外制冷过载",
    "水泵排水故障",
    "三相电源故障",
    "四通阀故障",
    "外部告警/刮板流量开关故障",
    "温度截止保护告警",
    "不同模式运行故障",
    "电子膨胀阀故障",
    "双热源 Tw 传感器故障",
    "与有线控制器通信故障",
    "室内机地址重复故障",
    "50Hz 过零检测故障",
    "室外机故障",
    "甲醛传感器故障",
    "VOC 传感器故障",
    "CO₂ 传感器故障",
    "防火墙故障",
};

uint16_t read_le16(const uint8_t *data) {
  return static_cast<uint16_t>(data[0]) | (static_cast<uint16_t>(data[1]) << 8U);
}

uint16_t read_be16(const uint8_t *data) {
  return (static_cast<uint16_t>(data[0]) << 8U) | static_cast<uint16_t>(data[1]);
}

std::string hex_bytes(const uint8_t *data, size_t size) {
  static constexpr char HEX[] = "0123456789ABCDEF";
  std::string result;
  result.reserve(size * 2);
  for (size_t index = 0; index < size; index++) {
    result.push_back(HEX[data[index] >> 4U]);
    result.push_back(HEX[data[index] & 0x0FU]);
  }
  return result;
}

std::string hex_value(uint8_t value) {
  char buffer[8];
  std::snprintf(buffer, sizeof(buffer), "0x%02X", value);
  return buffer;
}

bool is_status_subcommand(uint16_t subcommand) {
  return subcommand == 0x4D01U || subcommand == HON_USER_DATA_RESPONSE || subcommand == HON_BIG_DATA_RESPONSE ||
         subcommand == HON_SET_GROUP || (subcommand & 0xFF00U) == 0x5D00U;
}

bool valid_vertical_airflow(uint8_t value) {
  switch (value) {
    case 0x01:
    case 0x02:
    case 0x03:
    case 0x04:
    case 0x06:
    case 0x08:
    case 0x0A:
    case 0x0C:
    case 0x0E:
      return true;
    default:
      return false;
  }
}

bool valid_horizontal_airflow(uint8_t value) {
  return value == 0x00 || value == 0x03 || value == 0x04 || value == 0x05 || value == 0x06 || value == 0x07;
}

uint8_t hon_mode_from_common(uint8_t mode) {
  switch (mode) {
    case 0:
      return 0;
    case 1:
      return 1;
    case 2:
      return 4;
    case 3:
      return 6;
    case 4:
      return 2;
    default:
      return 0;
  }
}

uint8_t hon_fan_from_common(uint8_t fan) {
  static constexpr uint8_t FAN_MAP[] = {5, 3, 2, 1};
  return fan < sizeof(FAN_MAP) ? FAN_MAP[fan] : FAN_MAP[0];
}

uint8_t hon_mode_to_common(uint8_t mode) {
  switch (mode) {
    case 1:
      return 1;
    case 4:
      return 2;
    case 6:
      return 3;
    case 2:
      return 4;
    default:
      return 0;
  }
}

uint8_t hon_fan_to_common(uint8_t fan) {
  switch (fan) {
    case 3:
      return 1;
    case 2:
      return 2;
    case 1:
      return 3;
    default:
      return 0;
  }
}

const char *mode_name(uint8_t value) {
  static constexpr const char *NAMES[] = {"自动", "制冷", "除湿", "健康除湿", "制热", "节能", "送风"};
  return value < 7 ? NAMES[value] : "未定义";
}

const char *special_mode_name(uint8_t value) {
  static constexpr const char *NAMES[] = {"无", "老人", "儿童", "孕妇"};
  return NAMES[value & 0x03U];
}

const char *vertical_airflow_name(uint8_t value) {
  switch (value) {
    case 0x01:
      return "健康向上";
    case 0x02:
      return "最上";
    case 0x03:
      return "健康向下";
    case 0x04:
      return "向上";
    case 0x06:
      return "中间";
    case 0x08:
      return "向下";
    case 0x0A:
      return "最下";
    case 0x0C:
      return "自动";
    case 0x0E:
      return "特殊模式自动";
    default:
      return "未定义";
  }
}

const char *horizontal_airflow_name(uint8_t value) {
  switch (value) {
    case 0x00:
      return "中间";
    case 0x03:
      return "最左";
    case 0x04:
      return "左";
    case 0x05:
      return "右";
    case 0x06:
      return "最右";
    case 0x07:
      return "自动";
    default:
      return "未定义";
  }
}

const char *quality_name(uint8_t value) {
  static constexpr const char *NAMES[] = {"优", "良", "中", "差"};
  return NAMES[value & 0x03U];
}

const char *presence_name(uint8_t value) {
  static constexpr const char *NAMES[] = {"信息不可用", "未检测到人员", "检测到一人", "检测到多人"};
  return NAMES[value & 0x03U];
}

const char *component_status_name(uint8_t value) {
  static constexpr const char *NAMES[] = {"关闭", "运行", "信息不可用", "保留值"};
  return NAMES[value & 0x03U];
}

}  // namespace

void HonAdapter::observe_wifi_frame(const ParsedFrame &frame) {
  if (frame.frame_type == 0xF7 && frame.payload_size == 4) {
    std::copy_n(frame.payload, hon_state_.network.size(), hon_state_.network.begin());
    hon_state_.network_ready = true;
    return;
  }
  // 原 WiFi 的组合设置携带可复用的真实控制模板。
  if (frame.frame_type == 0x01 && frame.has_subcommand && frame.subcommand == HON_SET_GROUP)
    observe_status_(frame);
}

void HonAdapter::observe_ac_frame(const ParsedFrame &frame) {
  if (frame.frame_type == 0x74 && frame.payload_size >= 10) {
    std::copy_n(frame.payload + 2, hon_state_.alarms.size(), hon_state_.alarms.begin());
    hon_state_.alarm_ready = true;
    hon_state_.alarm_revision++;
    return;
  }
  if (frame.frame_type == 0xFD) {
    hon_state_.management_size =
        static_cast<uint8_t>(std::min<size_t>(frame.payload_size, hon_state_.management.size()));
    std::copy_n(frame.payload, hon_state_.management_size, hon_state_.management.begin());
    hon_state_.management_ready = true;
    return;
  }
  if ((frame.frame_type == 0x02 || frame.frame_type == 0x06) && frame.has_subcommand &&
      is_status_subcommand(frame.subcommand))
    observe_status_(frame);
}

void HonAdapter::observe_status_(const ParsedFrame &frame) {
  if (frame.payload_size < 12)
    return;
  const uint8_t *control = frame.payload + 2;
  std::copy_n(control, control_template_.size(), control_template_.begin());
  std::copy_n(control, hon_state_.control.size(), hon_state_.control.begin());
  has_control_template_ = true;
  last_crc_ = frame.uses_crc;
  hon_state_.status_ready = true;
  hon_state_.status_revision++;

  if (frame.payload_size >= 30) {
    std::copy_n(frame.payload + 12, hon_state_.sensors.size(), hon_state_.sensors.begin());
    hon_state_.sensors_ready = true;
  }
  if (frame.payload_size >= 34)
    std::copy_n(frame.payload + 30, hon_state_.sensor_extension.size(), hon_state_.sensor_extension.begin());
  if (frame.subcommand == HON_BIG_DATA_RESPONSE && frame.payload_size >= 48) {
    std::copy_n(frame.payload + 34, hon_state_.big_data.size(), hon_state_.big_data.begin());
    hon_state_.big_data_ready = true;
  }

  state_.ready = true;
  state_.target_temperature = 16.0F + control[0] + ((control[4] & 0x04U) != 0U ? 0.5F : 0.0F);
  state_.power = (control[5] & 0x01U) != 0U;
  state_.mode = hon_mode_to_common(static_cast<uint8_t>((control[2] >> 5U) & 0x07U));
  state_.fan_mode = hon_fan_to_common(static_cast<uint8_t>(control[2] & 0x07U));
  state_.swing_mode = static_cast<uint8_t>(((control[1] & 0x0FU) == 0x0CU ? 1U : 0U) |
                                           ((control[7] & 0x07U) == 0x07U ? 2U : 0U));
  state_.preset = (control[5] & 0x08U) != 0U ? 1U
                  : (control[5] & 0x20U) != 0U
                      ? 2U
                  : (control[4] & 0x01U) != 0U ? 3U
                                               : 0U;
  if (frame.payload_size >= 30)
    state_.current_temperature = static_cast<float>(hon_state_.sensors[0]) * 0.5F;
}

ResponseDisposition HonAdapter::classify_ac_frame(const ParsedFrame &ac_frame,
                                                   const ActiveTransactionView *active) const {
  HonPollKind response_kind;
  const bool polling_response = poll_kind_for_response(ac_frame, response_kind);
  const bool control_response =
      (ac_frame.frame_type == 0x02 || ac_frame.frame_type == 0x06) && ac_frame.has_subcommand &&
      (ac_frame.subcommand == HON_SET_GROUP || (ac_frame.subcommand & 0xFF00U) == 0x5D00U);
  if (!polling_response && !control_response)
    return ResponseDisposition::UNRELATED;
  if (active == nullptr)
    return polling_response ? ResponseDisposition::UNSOLICITED_STATUS : ResponseDisposition::UNRELATED;

  bool expected = false;
  if (polling_response) {
    expected =
        (active->request_key == HON_QUERY_REGULAR && response_kind == HonPollKind::REGULAR_STATUS) ||
        (active->request_key == HON_QUERY_EXTENDED && response_kind == HonPollKind::EXTENDED_STATUS) ||
        (active->request_key == 0xFC && response_kind == HonPollKind::MANAGEMENT_INFO) ||
        (active->request_key == 0x73 && response_kind == HonPollKind::ALARM_STATUS) ||
        (active->request_key == HON_SET_GROUP || (active->request_key & 0xFF00U) == 0x5D00U);
  } else {
    expected = active->request_key == ac_frame.subcommand;
  }
  if (!expected)
    return ResponseDisposition::AMBIGUOUS;
  if (active->origin == TransactionOrigin::HOME_ASSISTANT)
    return ResponseDisposition::MATCH_ACTIVE_HA_RESPONSE;
  if (active->origin == TransactionOrigin::POLL)
    return ResponseDisposition::MATCH_ACTIVE_POLL_RESPONSE;
  return active->origin == TransactionOrigin::WIFI ? ResponseDisposition::MATCH_ACTIVE_WIFI_RESPONSE
                                                   : ResponseDisposition::UNRELATED;
}

CommandResult HonAdapter::build_poll_transaction(HonPollKind kind, WireBuffer &out, uint8_t &request_frame_type,
                                                 uint16_t &request_key) const {
  uint8_t payload[2]{};
  size_t payload_size = 0;
  switch (kind) {
    case HonPollKind::REGULAR_STATUS:
      request_frame_type = 0x01;
      request_key = HON_QUERY_REGULAR;
      payload[0] = 0x4D;
      payload[1] = 0x01;
      payload_size = 2;
      break;
    case HonPollKind::EXTENDED_STATUS:
      request_frame_type = 0x01;
      request_key = HON_QUERY_EXTENDED;
      payload[0] = 0x4D;
      payload[1] = 0xFE;
      payload_size = 2;
      break;
    case HonPollKind::MANAGEMENT_INFO:
      request_frame_type = 0xFC;
      request_key = 0xFC;
      break;
    case HonPollKind::ALARM_STATUS:
      request_frame_type = 0x73;
      request_key = 0x73;
      break;
    case HonPollKind::COUNT:
      return CommandResult::UNSUPPORTED;
  }
  return codec_.encode(request_frame_type, {payload, payload_size}, last_crc_, out) == DecodeResult::VALID
             ? CommandResult::OK
             : CommandResult::OUTPUT_TOO_SMALL;
}

bool HonAdapter::poll_kind_for_response(const ParsedFrame &frame, HonPollKind &kind) const {
  if ((frame.frame_type == 0x02 || frame.frame_type == 0x06) && frame.has_subcommand) {
    if (frame.subcommand == HON_USER_DATA_RESPONSE) {
      kind = HonPollKind::REGULAR_STATUS;
      return true;
    }
    if (frame.subcommand == HON_BIG_DATA_RESPONSE) {
      kind = HonPollKind::EXTENDED_STATUS;
      return true;
    }
  } else if (frame.frame_type == 0xFD) {
    kind = HonPollKind::MANAGEMENT_INFO;
    return true;
  } else if (frame.frame_type == 0x74) {
    kind = HonPollKind::ALARM_STATUS;
    return true;
  }
  return false;
}

CommandResult HonAdapter::encode_group_control_(const std::array<uint8_t, 10> &control, WireBuffer &out,
                                                 uint16_t &request_key) const {
  std::array<uint8_t, 12> payload{};
  payload[0] = static_cast<uint8_t>(HON_SET_GROUP >> 8U);
  payload[1] = static_cast<uint8_t>(HON_SET_GROUP & 0xFFU);
  std::copy(control.begin(), control.end(), payload.begin() + 2);
  request_key = HON_SET_GROUP;
  return codec_.encode(0x01, {payload.data(), payload.size()}, last_crc_, out) == DecodeResult::VALID
             ? CommandResult::OK
             : CommandResult::OUTPUT_TOO_SMALL;
}

void HonAdapter::apply_beeper_preference_(std::array<uint8_t, 10> &control, bool enabled) {
  // hOn control byte 6 bit 7: 1 suppresses command feedback, 0 enables it.
  control[5] = static_cast<uint8_t>((control[5] & ~0x80U) | (enabled ? 0U : 0x80U));
}

CommandResult HonAdapter::transform_forwarded_request(const ParsedFrame &request, WireBuffer &out,
                                                       bool &modified) const {
  modified = false;
  if (beeper_enabled_ || request.frame_type != 0x01 || !request.has_subcommand ||
      request.subcommand != HON_SET_GROUP || request.payload_size < 12 ||
      (request.payload[2 + 5] & 0x80U) != 0U)
    return CommandResult::OK;

  PayloadBuffer payload;
  if (!payload.assign({request.payload, request.payload_size}))
    return CommandResult::OUTPUT_TOO_SMALL;
  payload.bytes[2 + 5] |= 0x80U;
  if (codec_.encode(request.frame_type, payload.span(), request.uses_crc, out) != DecodeResult::VALID)
    return CommandResult::OUTPUT_TOO_SMALL;
  modified = true;
  return CommandResult::OK;
}

CommandResult HonAdapter::build_climate_transaction(const ClimateCommand &command, WireBuffer &out,
                                                    uint16_t &request_key) const {
  if (beeper_enabled_ && command.has_power && !command.has_target_temperature && !command.has_mode &&
      !command.has_fan_mode && !command.has_swing_mode && !command.has_preset) {
    const uint8_t data[] = {static_cast<uint8_t>(HON_SET_SINGLE_POWER >> 8U),
                            static_cast<uint8_t>(HON_SET_SINGLE_POWER & 0xFFU), 0x00,
                            static_cast<uint8_t>(command.power ? 1 : 0)};
    request_key = HON_SET_SINGLE_POWER;
    return codec_.encode(0x01, {data, sizeof(data)}, last_crc_, out) == DecodeResult::VALID
               ? CommandResult::OK
               : CommandResult::OUTPUT_TOO_SMALL;
  }
  if (!has_control_template_)
    return CommandResult::NOT_READY;

  std::array<uint8_t, 10> control = control_template_;
  if (command.has_power)
    control[5] = static_cast<uint8_t>((control[5] & ~0x01U) | (command.power ? 0x01U : 0U));
  if (command.has_target_temperature) {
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
  if (command.has_preset) {
    control[5] &= static_cast<uint8_t>(~(0x08U | 0x20U));
    control[4] &= static_cast<uint8_t>(~0x01U);
    if (command.preset == 1)
      control[5] |= 0x08U;
    else if (command.preset == 2)
      control[5] |= 0x20U;
    else if (command.preset == 3)
      control[4] |= 0x01U;
    if (command.preset != 0)
      control[5] |= 0x01U;
  }
  apply_beeper_preference_(control, beeper_enabled_);
  return encode_group_control_(control, out, request_key);
}

CommandResult HonAdapter::build_feature_transaction(const HonFeatureCommand &command, WireBuffer &out,
                                                    uint16_t &request_key) const {
  if (!has_control_template_)
    return CommandResult::NOT_READY;
  std::array<uint8_t, 10> control = control_template_;
  bool effective_beeper_enabled = beeper_enabled_;

  if (command.kind == HonFeatureCommand::Kind::SWITCH) {
    const bool enabled = command.value != 0;
    switch (static_cast<HonSwitchFeature>(command.feature)) {
      case HonSwitchFeature::DISPLAY:
        control[4] = static_cast<uint8_t>((control[4] & ~0x02U) | (enabled ? 0x02U : 0U));
        break;
      case HonSwitchFeature::HEALTH_MODE:
        control[5] = static_cast<uint8_t>((control[5] & ~0x02U) | (enabled ? 0x02U : 0U));
        break;
      case HonSwitchFeature::QUIET_MODE:
        control[5] = static_cast<uint8_t>((control[5] & ~0x10U) | (enabled ? 0x10U : 0U));
        break;
      case HonSwitchFeature::BEEPER:
        effective_beeper_enabled = enabled;
        break;
    }
  } else if (command.kind == HonFeatureCommand::Kind::SELECT) {
    const auto feature = static_cast<HonSelectFeature>(command.feature);
    if (feature == HonSelectFeature::VERTICAL_AIRFLOW) {
      if (!valid_vertical_airflow(command.value))
        return CommandResult::UNSUPPORTED;
      control[1] = static_cast<uint8_t>((control[1] & 0xF0U) | command.value);
    } else {
      if (!valid_horizontal_airflow(command.value))
        return CommandResult::UNSUPPORTED;
      control[7] = static_cast<uint8_t>((control[7] & 0xF8U) | command.value);
    }
  } else {
    switch (static_cast<HonButtonAction>(command.feature)) {
      case HonButtonAction::SELF_CLEANING:
      case HonButtonAction::STERI_CLEANING: {
        const bool steri = static_cast<HonButtonAction>(command.feature) == HonButtonAction::STERI_CLEANING;
        control[9] = static_cast<uint8_t>((control[9] & ~0x10U) | (steri ? 0U : 0x10U));
        control[4] = static_cast<uint8_t>((control[4] & ~0x80U) | (steri ? 0x80U : 0U));
        control[0] = 0x06;
        control[1] = static_cast<uint8_t>((control[1] & 0xF0U) | 0x06U);
        control[7] &= 0xF8U;
        control[5] |= 0x01U;
        control[2] = static_cast<uint8_t>((control[2] & 0x1FU) | (0x02U << 5U));
        control[9] &= static_cast<uint8_t>(~0x20U);
        break;
      }
      case HonButtonAction::RESET_CLEANING_TIME:
        control[9] |= 0x80U;
        break;
    }
  }
  apply_beeper_preference_(control, effective_beeper_enabled);
  return encode_group_control_(control, out, request_key);
}

float HonAdapter::numeric_value(HonNumericMetric metric) const {
  const auto &control = hon_state_.control;
  const auto &sensors = hon_state_.sensors;
  const auto &data = hon_state_.big_data;
  switch (metric) {
    case HonNumericMetric::TARGET_HUMIDITY:
      return hon_state_.status_ready ? 30.0F + control[6] : NAN;
    case HonNumericMetric::ROOM_TEMPERATURE:
      return hon_state_.sensors_ready ? sensors[0] * 0.5F : NAN;
    case HonNumericMetric::ROOM_HUMIDITY:
      return hon_state_.sensors_ready && sensors[1] <= 100 ? sensors[1] : NAN;
    case HonNumericMetric::OUTDOOR_TEMPERATURE:
      return hon_state_.sensors_ready && sensors[2] != 0 ? static_cast<float>(sensors[2]) - 64.0F : NAN;
    case HonNumericMetric::TOTAL_CLEANING_TIME:
      return hon_state_.sensors_ready ? read_le16(sensors.data() + 6) : NAN;
    case HonNumericMetric::INDOOR_PM25:
      return hon_state_.sensors_ready ? read_le16(sensors.data() + 8) : NAN;
    case HonNumericMetric::OUTDOOR_PM25:
      return hon_state_.sensors_ready ? read_le16(sensors.data() + 10) : NAN;
    case HonNumericMetric::FORMALDEHYDE:
      return hon_state_.sensors_ready ? read_le16(sensors.data() + 12) : NAN;
    case HonNumericMetric::VOC:
      return hon_state_.sensors_ready ? read_le16(sensors.data() + 14) : NAN;
    case HonNumericMetric::CO2:
      return hon_state_.sensors_ready ? read_le16(sensors.data() + 16) : NAN;
    case HonNumericMetric::POWER:
      return hon_state_.big_data_ready ? read_be16(data.data()) : NAN;
    case HonNumericMetric::INDOOR_COIL_TEMPERATURE:
      return hon_state_.big_data_ready && data[2] != 0 ? data[2] * 0.5F - 20.0F : NAN;
    case HonNumericMetric::OUTDOOR_OUT_AIR_TEMPERATURE:
      return hon_state_.big_data_ready && data[3] != 0 ? static_cast<float>(data[3]) - 64.0F : NAN;
    case HonNumericMetric::OUTDOOR_COIL_TEMPERATURE:
      return hon_state_.big_data_ready && data[4] != 0 ? static_cast<float>(data[4]) - 64.0F : NAN;
    case HonNumericMetric::OUTDOOR_IN_AIR_TEMPERATURE:
      return hon_state_.big_data_ready && data[5] != 0 ? static_cast<float>(data[5]) - 64.0F : NAN;
    case HonNumericMetric::OUTDOOR_DEFROST_TEMPERATURE:
      return hon_state_.big_data_ready && data[6] != 0 ? static_cast<float>(data[6]) - 64.0F : NAN;
    case HonNumericMetric::COMPRESSOR_FREQUENCY:
      return hon_state_.big_data_ready && data[7] <= 127 ? data[7] : NAN;
    case HonNumericMetric::COMPRESSOR_CURRENT: {
      const uint16_t current = read_be16(data.data() + 8);
      return hon_state_.big_data_ready && current <= 0x01FFU ? current / 10.0F : NAN;
    }
    case HonNumericMetric::EXPANSION_VALVE_RAW: {
      const uint16_t expansion = read_be16(data.data() + 12);
      return hon_state_.big_data_ready && expansion <= 4095 ? expansion : NAN;
    }
    case HonNumericMetric::EXPANSION_VALVE_PERCENT: {
      const uint16_t expansion = read_be16(data.data() + 12);
      return hon_state_.big_data_ready && expansion <= 4095 ? expansion * 100.0F / 4095.0F : NAN;
    }
    case HonNumericMetric::ACTIVE_ALARM_COUNT: {
      if (!hon_state_.alarm_ready)
        return NAN;
      uint8_t count = 0;
      for (uint8_t value : hon_state_.alarms)
        for (; value != 0; value &= static_cast<uint8_t>(value - 1U))
          count++;
      return count;
    }
    case HonNumericMetric::NETWORK_SIGNAL_QUALITY:
      return hon_state_.network_ready ? hon_state_.network[3] : NAN;
  }
  return NAN;
}

std::string HonAdapter::text_value(HonTextMetric metric) const {
  const auto &control = hon_state_.control;
  const auto &sensors = hon_state_.sensors;
  const auto &data = hon_state_.big_data;
  if (metric <= HonTextMetric::CLEANING_STATUS && !hon_state_.status_ready)
    return "不可用";
  if (metric >= HonTextMetric::PM25_LEVEL && metric <= HonTextMetric::HOMEKIT_MODE && !hon_state_.sensors_ready)
    return "不可用";
  if (metric >= HonTextMetric::OUTDOOR_FAN_STATUS && metric <= HonTextMetric::INDOOR_ELECTRIC_HEATING_STATUS &&
      !hon_state_.big_data_ready)
    return "不可用";

  switch (metric) {
    case HonTextMetric::PROTOCOL_MODE:
      return mode_name((control[2] >> 5U) & 0x07U);
    case HonTextMetric::SPECIAL_MODE:
      return special_mode_name((control[2] >> 3U) & 0x03U);
    case HonTextMetric::VERTICAL_AIRFLOW:
      return vertical_airflow_name(control[1] & 0x0FU);
    case HonTextMetric::HORIZONTAL_AIRFLOW:
      return horizontal_airflow_name(control[7] & 0x07U);
    case HonTextMetric::HUMAN_SENSING_MODE:
      return std::to_string((control[7] >> 6U) & 0x03U);
    case HonTextMetric::TEMPERATURE_SCALE:
      return (control[4] & 0x20U) != 0U ? "华氏" : "摄氏";
    case HonTextMetric::PM25_LEVEL:
      return quality_name(sensors[3] & 0x03U);
    case HonTextMetric::AIR_QUALITY:
      return quality_name((sensors[3] >> 2U) & 0x03U);
    case HonTextMetric::HUMAN_PRESENCE:
      return presence_name((sensors[3] >> 4U) & 0x03U);
    case HonTextMetric::AC_TYPE:
      return (sensors[3] & 0x80U) != 0U ? "单冷" : "冷暖";
    case HonTextMetric::ERROR_STATUS:
      return sensors[4] == 0 ? "无" : hex_value(sensors[4]);
    case HonTextMetric::OPERATION_SOURCE: {
      static constexpr const char *NAMES[] = {"其他", "遥控器", "按键", "ESP/Wi-Fi"};
      return NAMES[sensors[5] & 0x03U];
    }
    case HonTextMetric::HOMEKIT_MODE: {
      static constexpr const char *NAMES[] = {"制冷", "除湿", "制热", "送风"};
      return NAMES[(sensors[5] >> 2U) & 0x03U];
    }
    case HonTextMetric::CLEANING_STATUS:
      return (control[4] & 0x80U) != 0U ? "杀菌清洁中"
             : (control[9] & 0x10U) != 0U ? "自清洁中"
                                          : "无清洁";
    case HonTextMetric::OUTDOOR_FAN_STATUS:
      return component_status_name(data[10] & 0x03U);
    case HonTextMetric::DEFROST_STATUS:
      return component_status_name((data[10] >> 2U) & 0x03U);
    case HonTextMetric::COMPRESSOR_STATUS:
      return component_status_name(data[11] & 0x03U);
    case HonTextMetric::INDOOR_FAN_STATUS:
      return component_status_name((data[11] >> 2U) & 0x03U);
    case HonTextMetric::FOUR_WAY_VALVE_STATUS:
      return component_status_name((data[11] >> 4U) & 0x03U);
    case HonTextMetric::INDOOR_ELECTRIC_HEATING_STATUS:
      return component_status_name((data[11] >> 6U) & 0x03U);
    case HonTextMetric::ACTIVE_ALARMS: {
      if (!hon_state_.alarm_ready)
        return "不可用";
      std::string result;
      for (int byte_index = 7; byte_index >= 0; byte_index--) {
        for (uint8_t bit = 0; bit < 8; bit++) {
          if ((hon_state_.alarms[byte_index] & (1U << bit)) == 0)
            continue;
          const uint8_t code = static_cast<uint8_t>((7 - byte_index) * 8 + bit);
          if (!result.empty())
            result += "；";
          if (code < sizeof(HON_ALARM_NAMES) / sizeof(HON_ALARM_NAMES[0]))
            result += HON_ALARM_NAMES[code];
          else
            result += "未知告警 " + std::to_string(code);
        }
      }
      return result.empty() ? "无" : result;
    }
    case HonTextMetric::ALARM_BITMAP:
      return hon_state_.alarm_ready ? hex_bytes(hon_state_.alarms.data(), hon_state_.alarms.size()) : "不可用";
    case HonTextMetric::CONTROL_RESERVED: {
      const uint8_t reserved[] = {
          static_cast<uint8_t>(control[1] & 0xF0U), control[3], static_cast<uint8_t>(control[4] & 0x40U),
          static_cast<uint8_t>(control[7] & 0x38U), static_cast<uint8_t>(control[8] & 0xFEU)};
      return hon_state_.status_ready ? hex_bytes(reserved, sizeof(reserved)) : "不可用";
    }
    case HonTextMetric::SENSOR_RESERVED: {
      const uint8_t reserved[] = {static_cast<uint8_t>((sensors[3] >> 6U) & 0x01U),
                                  static_cast<uint8_t>((sensors[5] >> 4U) & 0x07U)};
      return hon_state_.sensors_ready ? hex_bytes(reserved, sizeof(reserved)) : "不可用";
    }
    case HonTextMetric::SENSOR_EXTENSION:
      return hon_state_.sensors_ready
                 ? hex_bytes(hon_state_.sensor_extension.data(), hon_state_.sensor_extension.size())
                 : "不可用";
    case HonTextMetric::BIG_DATA_RESERVED:
      return hon_state_.big_data_ready ? hex_value(static_cast<uint8_t>(data[10] >> 4U)) : "不可用";
    case HonTextMetric::MANAGEMENT_DATA:
      return hon_state_.management_ready
                 ? hex_bytes(hon_state_.management.data(), hon_state_.management_size)
                 : "不可用";
    case HonTextMetric::NETWORK_STATE:
      if (!hon_state_.network_ready)
        return "不可用";
      return hon_state_.network[1] == 0 ? "已连接" : "状态码 " + hex_value(hon_state_.network[1]);
    case HonTextMetric::NETWORK_RESERVED: {
      const uint8_t reserved[] = {hon_state_.network[0], hon_state_.network[2]};
      return hon_state_.network_ready ? hex_bytes(reserved, sizeof(reserved)) : "不可用";
    }
  }
  return "不可用";
}

bool HonAdapter::binary_value(HonBinaryMetric metric, bool &value) const {
  if (!hon_state_.status_ready)
    return false;
  const auto &control = hon_state_.control;
  const auto &sensors = hon_state_.sensors;
  switch (metric) {
    case HonBinaryMetric::INTELLIGENCE:
      value = (control[4] & 0x08U) != 0U;
      break;
    case HonBinaryMetric::PMV:
      value = (control[4] & 0x10U) != 0U;
      break;
    case HonBinaryMetric::ELECTRIC_HEATING:
      value = (control[5] & 0x04U) != 0U;
      break;
    case HonBinaryMetric::REMOTE_LOCK:
      value = (control[5] & 0x40U) != 0U;
      break;
    case HonBinaryMetric::FILTER_REPLACEMENT:
      value = (control[8] & 0x01U) != 0U;
      break;
    case HonBinaryMetric::FRESH_AIR:
      value = (control[9] & 0x01U) != 0U;
      break;
    case HonBinaryMetric::HUMIDIFICATION:
      value = (control[9] & 0x02U) != 0U;
      break;
    case HonBinaryMetric::PM25_CLEANING:
      value = (control[9] & 0x04U) != 0U;
      break;
    case HonBinaryMetric::FORMALDEHYDE_CLEANING:
      value = (control[9] & 0x08U) != 0U;
      break;
    case HonBinaryMetric::LIGHT:
      value = (control[9] & 0x20U) != 0U;
      break;
    case HonBinaryMetric::ENERGY_SAVING:
      value = (control[9] & 0x40U) != 0U;
      break;
    case HonBinaryMetric::ERROR_CONFIRMATION:
      if (!hon_state_.sensors_ready)
        return false;
      value = (sensors[5] & 0x80U) != 0U;
      break;
  }
  return true;
}

bool HonAdapter::switch_value(HonSwitchFeature feature, bool &value) const {
  if (feature == HonSwitchFeature::BEEPER) {
    value = beeper_enabled_;
    return true;
  }
  if (!hon_state_.status_ready)
    return false;
  switch (feature) {
    case HonSwitchFeature::DISPLAY:
      value = (hon_state_.control[4] & 0x02U) != 0U;
      break;
    case HonSwitchFeature::HEALTH_MODE:
      value = (hon_state_.control[5] & 0x02U) != 0U;
      break;
    case HonSwitchFeature::QUIET_MODE:
      value = (hon_state_.control[5] & 0x10U) != 0U;
      break;
    case HonSwitchFeature::BEEPER:
      break;
  }
  return true;
}

bool HonAdapter::select_value(HonSelectFeature feature, uint8_t &value) const {
  if (!hon_state_.status_ready)
    return false;
  value = feature == HonSelectFeature::VERTICAL_AIRFLOW ? hon_state_.control[1] & 0x0FU
                                                        : hon_state_.control[7] & 0x07U;
  return true;
}

}  // namespace esphome::uart_proxy
