#pragma once

#include "esphome/core/defines.h"

#ifdef USE_TEXT_SENSOR

#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/core/component.h"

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
    if (parent_ != nullptr)
      publish_state(parent_->diagnostic_text(metric_));
  }

 protected:
  UartProxy *parent_{nullptr};
  DiagnosticText metric_{DiagnosticText::PROXY_STATE};
};

}  // namespace esphome::uart_proxy

#endif
