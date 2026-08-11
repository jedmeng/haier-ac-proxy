#include "uart_proxy_climate.h"

#ifdef USE_CLIMATE

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include "state_change.h"

namespace esphome::uart_proxy {

static const char *const TAG = "uart_proxy.climate";

namespace {

// 适配器层使用紧凑的统一枚举值，以下函数只负责映射 ESPHome Climate 枚举。
uint8_t mode_to_common(climate::ClimateMode mode) {
  switch (mode) {
    case climate::CLIMATE_MODE_COOL:
      return 1;
    case climate::CLIMATE_MODE_HEAT:
      return 2;
    case climate::CLIMATE_MODE_FAN_ONLY:
      return 3;
    case climate::CLIMATE_MODE_DRY:
      return 4;
    default:
      return 0;
  }
}

climate::ClimateMode mode_from_common(uint8_t mode) {
  switch (mode) {
    case 1:
      return climate::CLIMATE_MODE_COOL;
    case 2:
      return climate::CLIMATE_MODE_HEAT;
    case 3:
      return climate::CLIMATE_MODE_FAN_ONLY;
    case 4:
      return climate::CLIMATE_MODE_DRY;
    default:
      return climate::CLIMATE_MODE_AUTO;
  }
}

uint8_t fan_to_common(climate::ClimateFanMode fan) {
  switch (fan) {
    case climate::CLIMATE_FAN_LOW:
      return 1;
    case climate::CLIMATE_FAN_MEDIUM:
      return 2;
    case climate::CLIMATE_FAN_HIGH:
      return 3;
    default:
      return 0;
  }
}

climate::ClimateFanMode fan_from_common(uint8_t fan) {
  switch (fan) {
    case 1:
      return climate::CLIMATE_FAN_LOW;
    case 2:
      return climate::CLIMATE_FAN_MEDIUM;
    case 3:
      return climate::CLIMATE_FAN_HIGH;
    default:
      return climate::CLIMATE_FAN_AUTO;
  }
}

uint8_t swing_to_common(climate::ClimateSwingMode swing) {
  switch (swing) {
    case climate::CLIMATE_SWING_VERTICAL:
      return 1;
    case climate::CLIMATE_SWING_HORIZONTAL:
      return 2;
    case climate::CLIMATE_SWING_BOTH:
      return 3;
    default:
      return 0;
  }
}

climate::ClimateSwingMode swing_from_common(uint8_t swing) {
  switch (swing) {
    case 1:
      return climate::CLIMATE_SWING_VERTICAL;
    case 2:
      return climate::CLIMATE_SWING_HORIZONTAL;
    case 3:
      return climate::CLIMATE_SWING_BOTH;
    default:
      return climate::CLIMATE_SWING_OFF;
  }
}

uint8_t preset_to_common(climate::ClimatePreset preset) {
  switch (preset) {
    case climate::CLIMATE_PRESET_BOOST:
      return 1;
    case climate::CLIMATE_PRESET_SLEEP:
      return 2;
    case climate::CLIMATE_PRESET_AWAY:
      return 3;
    default:
      return 0;
  }
}

climate::ClimatePreset preset_from_common(uint8_t preset) {
  switch (preset) {
    case 1:
      return climate::CLIMATE_PRESET_BOOST;
    case 2:
      return climate::CLIMATE_PRESET_SLEEP;
    case 3:
      return climate::CLIMATE_PRESET_AWAY;
    default:
      return climate::CLIMATE_PRESET_NONE;
  }
}

bool same_snapshot(const ClimateStateSnapshot &left, const ClimateStateSnapshot &right) {
  // 温度使用小容差比较，避免浮点表示差异导致 Home Assistant 重复发布。
  return left.ready == right.ready && left.power == right.power &&
         same_float_state(left.target_temperature, right.target_temperature, 0.01F) &&
         same_float_state(left.current_temperature, right.current_temperature, 0.01F) && left.mode == right.mode &&
         left.fan_mode == right.fan_mode && left.swing_mode == right.swing_mode && left.preset == right.preset;
}

}  // namespace

void UartProxyClimate::setup() {
  last_update_ms_ = millis();
}

void UartProxyClimate::loop() {
  const uint32_t now = millis();
  if (static_cast<uint32_t>(now - last_update_ms_) < update_interval_ms_ || parent_ == nullptr)
    return;
  last_update_ms_ = now;
  const ClimateStateSnapshot snapshot = parent_->climate_state();
  // ready=false 时不发布猜测状态；状态未变化时也不制造 HA 事件。
  if (!snapshot.ready || (published_ && same_snapshot(snapshot, last_snapshot_)))
    return;
  publish_snapshot_(snapshot);
}

void UartProxyClimate::publish_snapshot_(const ClimateStateSnapshot &snapshot) {
  mode = snapshot.power ? mode_from_common(snapshot.mode) : climate::CLIMATE_MODE_OFF;
  target_temperature = snapshot.target_temperature;
  current_temperature = snapshot.current_temperature;
  fan_mode = fan_from_common(snapshot.fan_mode);
  swing_mode = swing_from_common(snapshot.swing_mode);
  if (parent_ != nullptr && parent_->is_hon())
    preset = preset_from_common(snapshot.preset);
  last_snapshot_ = snapshot;
  published_ = true;
  publish_state();
}

climate::ClimateTraits UartProxyClimate::traits() {
  auto traits = climate::ClimateTraits();
  traits.add_supported_mode(climate::CLIMATE_MODE_OFF);
  traits.add_supported_mode(climate::CLIMATE_MODE_AUTO);
  traits.add_supported_mode(climate::CLIMATE_MODE_COOL);
  traits.add_supported_mode(climate::CLIMATE_MODE_HEAT);
  traits.add_supported_mode(climate::CLIMATE_MODE_DRY);
  traits.add_supported_mode(climate::CLIMATE_MODE_FAN_ONLY);
  traits.add_supported_fan_mode(climate::CLIMATE_FAN_AUTO);
  traits.add_supported_fan_mode(climate::CLIMATE_FAN_LOW);
  traits.add_supported_fan_mode(climate::CLIMATE_FAN_MEDIUM);
  traits.add_supported_fan_mode(climate::CLIMATE_FAN_HIGH);
  traits.add_supported_swing_mode(climate::CLIMATE_SWING_OFF);
  traits.add_supported_swing_mode(climate::CLIMATE_SWING_VERTICAL);
  traits.add_supported_swing_mode(climate::CLIMATE_SWING_HORIZONTAL);
  traits.add_supported_swing_mode(climate::CLIMATE_SWING_BOTH);
  if (parent_ != nullptr && parent_->is_hon()) {
    traits.add_supported_preset(climate::CLIMATE_PRESET_BOOST);
    traits.add_supported_preset(climate::CLIMATE_PRESET_SLEEP);
    traits.add_supported_preset(climate::CLIMATE_PRESET_AWAY);
  }
  traits.set_visual_min_temperature(16.0F);
  traits.set_visual_max_temperature(30.0F);
  traits.set_visual_target_temperature_step(0.5F);
  traits.set_visual_current_temperature_step(0.5F);
  return traits;
}

void UartProxyClimate::control(const climate::ClimateCall &call) {
  if (parent_ == nullptr)
    return;
  ClimateCommand command;
  // ClimateCall 只包含本次用户修改的字段，has_* 可保持其他设备状态不变。
  if (call.get_mode().has_value()) {
    const auto requested = *call.get_mode();
    command.has_power = true;
    command.power = requested != climate::CLIMATE_MODE_OFF;
    if (requested != climate::CLIMATE_MODE_OFF) {
      command.has_mode = true;
      command.mode = mode_to_common(requested);
    }
  }
  if (call.get_target_temperature().has_value()) {
    command.has_target_temperature = true;
    command.target_temperature = *call.get_target_temperature();
  }
  if (call.get_fan_mode().has_value()) {
    command.has_fan_mode = true;
    command.fan_mode = fan_to_common(*call.get_fan_mode());
  }
  if (call.get_swing_mode().has_value()) {
    command.has_swing_mode = true;
    command.swing_mode = swing_to_common(*call.get_swing_mode());
  }
  if (call.get_preset().has_value() && parent_->is_hon()) {
    command.has_preset = true;
    command.preset = preset_to_common(*call.get_preset());
  }
  const AdmissionResult result = parent_->submit_climate_command(command);
  // 控制调用不阻塞等待空调响应；队列拒绝只通过日志和诊断计数暴露。
  if (result != AdmissionResult::ACCEPTED)
    ESP_LOGW(TAG, "Climate command rejected (%u)", static_cast<unsigned int>(result));
}

void UartProxyClimate::dump_config() {
  LOG_CLIMATE("", "UART proxy climate", this);
}

}  // namespace esphome::uart_proxy

#endif
