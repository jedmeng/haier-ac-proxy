#pragma once

#include "esphome/core/defines.h"

#include "state_change.h"
#include "uart_proxy.h"

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif
#ifdef USE_BUTTON
#include "esphome/components/button/button.h"
#endif
#ifdef USE_SELECT
#include "esphome/components/select/select.h"
#endif

namespace esphome::uart_proxy {

#ifdef USE_SENSOR
class UartProxyHonSensor : public sensor::Sensor, public PollingComponent {
 public:
  void set_parent(UartProxy *parent);
  void set_metric(HonNumericMetric metric) { metric_ = metric; }
  void update() override;

 protected:
  UartProxy *parent_{nullptr};
  HonNumericMetric metric_{HonNumericMetric::ROOM_TEMPERATURE};
  float last_value_{NAN};
  bool has_published_{false};
};
#endif

#ifdef USE_TEXT_SENSOR
class UartProxyHonTextSensor : public text_sensor::TextSensor, public PollingComponent {
 public:
  void set_parent(UartProxy *parent);
  void set_metric(HonTextMetric metric) { metric_ = metric; }
  void update() override;

 protected:
  UartProxy *parent_{nullptr};
  HonTextMetric metric_{HonTextMetric::PROTOCOL_MODE};
  std::string last_value_{};
  bool has_published_{false};
};
#endif

#ifdef USE_BINARY_SENSOR
class UartProxyHonBinarySensor : public binary_sensor::BinarySensor, public PollingComponent {
 public:
  void set_parent(UartProxy *parent);
  void set_metric(HonBinaryMetric metric) { metric_ = metric; }
  void update() override;

 protected:
  UartProxy *parent_{nullptr};
  HonBinaryMetric metric_{HonBinaryMetric::INTELLIGENCE};
  bool last_value_{false};
  bool has_published_{false};
};
#endif

#ifdef USE_SWITCH
class UartProxyHonSwitch : public switch_::Switch, public PollingComponent {
 public:
  void set_parent(UartProxy *parent);
  void set_feature(HonSwitchFeature feature) { feature_ = feature; }
  void update() override;

 protected:
  void write_state(bool state) override;
  UartProxy *parent_{nullptr};
  HonSwitchFeature feature_{HonSwitchFeature::DISPLAY};
  bool last_value_{false};
  bool has_published_{false};
};
#endif

#ifdef USE_BUTTON
class UartProxyHonButton : public button::Button, public Component {
 public:
  void set_parent(UartProxy *parent) { parent_ = parent; }
  void set_action(HonButtonAction action) { action_ = action; }

 protected:
  void press_action() override;
  UartProxy *parent_{nullptr};
  HonButtonAction action_{HonButtonAction::SELF_CLEANING};
};
#endif

#ifdef USE_SELECT
class UartProxyHonSelect : public select::Select, public PollingComponent {
 public:
  void set_parent(UartProxy *parent);
  void set_feature(HonSelectFeature feature) { feature_ = feature; }
  void update() override;

 protected:
  void control(size_t index) override;
  UartProxy *parent_{nullptr};
  HonSelectFeature feature_{HonSelectFeature::VERTICAL_AIRFLOW};
  size_t last_index_{0};
  bool has_published_{false};
};
#endif

}  // namespace esphome::uart_proxy
