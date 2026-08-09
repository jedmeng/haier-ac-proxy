#pragma once

#include "esphome/core/defines.h"

#ifdef USE_TEXT_SENSOR

#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/core/component.h"

#include "state_change.h"
#include "uart_proxy.h"

namespace esphome::uart_proxy {

class UartProxyTextSensor : public text_sensor::TextSensor, public PollingComponent {
 public:
  void set_parent(UartProxy *parent) {
    parent_ = parent;
    set_update_interval(parent->diagnostic_update_interval());
  }
  void set_metric(DiagnosticText metric) { metric_ = metric; }
  void update() override {
    if (parent_ == nullptr)
      return;
    const std::string value = parent_->diagnostic_text(metric_);
    if (!should_publish_state(has_published_, last_value_, value))
      return;
    last_value_ = value;
    has_published_ = true;
    publish_state(value);
  }

 protected:
  UartProxy *parent_{nullptr};
  DiagnosticText metric_{DiagnosticText::PROXY_STATE};
  std::string last_value_{};
  bool has_published_{false};
};

}  // namespace esphome::uart_proxy

#endif
