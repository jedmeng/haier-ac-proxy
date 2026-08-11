#include "uart_proxy_hon_entities.h"

#include "esphome/core/log.h"

namespace esphome::uart_proxy {

#if defined(USE_SWITCH) || defined(USE_BUTTON) || defined(USE_SELECT)
static const char *const TAG = "uart_proxy.hon_entity";
#endif

#ifdef USE_SENSOR
void UartProxyHonSensor::set_parent(UartProxy *parent) {
  parent_ = parent;
  set_update_interval(parent->diagnostic_update_interval());
}

void UartProxyHonSensor::update() {
  if (parent_ == nullptr)
    return;
  const float value = parent_->hon_numeric_value(metric_);
  if (!should_publish_state(has_published_, last_value_, value))
    return;
  last_value_ = value;
  has_published_ = true;
  publish_state(value);
}
#endif

#ifdef USE_TEXT_SENSOR
void UartProxyHonTextSensor::set_parent(UartProxy *parent) {
  parent_ = parent;
  set_update_interval(parent->diagnostic_update_interval());
}

void UartProxyHonTextSensor::update() {
  if (parent_ == nullptr)
    return;
  const std::string value = parent_->hon_text_value(metric_);
  if (!should_publish_state(has_published_, last_value_, value))
    return;
  last_value_ = value;
  has_published_ = true;
  publish_state(value);
}
#endif

#ifdef USE_BINARY_SENSOR
void UartProxyHonBinarySensor::set_parent(UartProxy *parent) {
  parent_ = parent;
  set_update_interval(parent->diagnostic_update_interval());
}

void UartProxyHonBinarySensor::update() {
  bool value = false;
  if (parent_ == nullptr || !parent_->hon_binary_value(metric_, value) ||
      !should_publish_state(has_published_, last_value_, value))
    return;
  last_value_ = value;
  has_published_ = true;
  publish_state(value);
}
#endif

#ifdef USE_SWITCH
void UartProxyHonSwitch::set_parent(UartProxy *parent) {
  parent_ = parent;
  set_update_interval(parent->diagnostic_update_interval());
}

void UartProxyHonSwitch::update() {
  bool value = false;
  if (parent_ == nullptr || !parent_->hon_switch_value(feature_, value) ||
      !should_publish_state(has_published_, last_value_, value))
    return;
  last_value_ = value;
  has_published_ = true;
  publish_state(value);
}

void UartProxyHonSwitch::write_state(bool state) {
  if (parent_ == nullptr)
    return;
  HonFeatureCommand command;
  command.kind = HonFeatureCommand::Kind::SWITCH;
  command.feature = static_cast<uint8_t>(feature_);
  command.value = state ? 1 : 0;
  if (parent_->submit_hon_feature_command(command) != AdmissionResult::ACCEPTED)
    ESP_LOGW(TAG, "hOn switch command rejected");
}
#endif

#ifdef USE_BUTTON
void UartProxyHonButton::press_action() {
  if (parent_ == nullptr)
    return;
  HonFeatureCommand command;
  command.kind = HonFeatureCommand::Kind::BUTTON;
  command.feature = static_cast<uint8_t>(action_);
  if (parent_->submit_hon_feature_command(command) != AdmissionResult::ACCEPTED)
    ESP_LOGW(TAG, "hOn button command rejected");
}
#endif

#ifdef USE_SELECT
void UartProxyHonSelect::set_parent(UartProxy *parent) {
  parent_ = parent;
  set_update_interval(parent->diagnostic_update_interval());
}

void UartProxyHonSelect::control(size_t index) {
  static constexpr uint8_t VERTICAL_VALUES[] = {0x01, 0x02, 0x03, 0x04, 0x06, 0x08, 0x0A, 0x0C, 0x0E};
  static constexpr uint8_t HORIZONTAL_VALUES[] = {0x00, 0x03, 0x04, 0x05, 0x06, 0x07};
  if (parent_ == nullptr)
    return;
  uint8_t value = 0;
  if (feature_ == HonSelectFeature::VERTICAL_AIRFLOW) {
    if (index >= sizeof(VERTICAL_VALUES))
      return;
    value = VERTICAL_VALUES[index];
  } else {
    if (index >= sizeof(HORIZONTAL_VALUES))
      return;
    value = HORIZONTAL_VALUES[index];
  }
  HonFeatureCommand command;
  command.kind = HonFeatureCommand::Kind::SELECT;
  command.feature = static_cast<uint8_t>(feature_);
  command.value = value;
  if (parent_->submit_hon_feature_command(command) != AdmissionResult::ACCEPTED)
    ESP_LOGW(TAG, "hOn select command rejected");
}

void UartProxyHonSelect::update() {
  static constexpr uint8_t VERTICAL_VALUES[] = {0x01, 0x02, 0x03, 0x04, 0x06, 0x08, 0x0A, 0x0C, 0x0E};
  static constexpr uint8_t HORIZONTAL_VALUES[] = {0x00, 0x03, 0x04, 0x05, 0x06, 0x07};
  uint8_t value = 0;
  if (parent_ == nullptr || !parent_->hon_select_value(feature_, value))
    return;
  const uint8_t *values =
      feature_ == HonSelectFeature::VERTICAL_AIRFLOW ? VERTICAL_VALUES : HORIZONTAL_VALUES;
  const size_t count =
      feature_ == HonSelectFeature::VERTICAL_AIRFLOW ? sizeof(VERTICAL_VALUES) : sizeof(HORIZONTAL_VALUES);
  for (size_t index = 0; index < count; index++) {
    if (values[index] == value) {
      if (!should_publish_state(has_published_, last_index_, index))
        return;
      last_index_ = index;
      has_published_ = true;
      publish_state(index);
      return;
    }
  }
}
#endif

}  // namespace esphome::uart_proxy
