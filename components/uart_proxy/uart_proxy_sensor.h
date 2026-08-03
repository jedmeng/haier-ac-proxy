#pragma once

#include "esphome/core/defines.h"

#ifdef USE_SENSOR

#include "esphome/components/sensor/sensor.h"
#include "esphome/core/component.h"

#include "uart_proxy.h"

namespace esphome::uart_proxy {

class UartProxySensor : public sensor::Sensor, public PollingComponent {
 public:
  void set_parent(UartProxy *parent) {
    parent_ = parent;
    set_update_interval(parent->diagnostic_update_interval());
  }
  void set_metric(DiagnosticMetric metric) { metric_ = metric; }
  void update() override {
    if (parent_ != nullptr)
      publish_state(parent_->diagnostic_value(metric_));
  }

 protected:
  UartProxy *parent_{nullptr};
  DiagnosticMetric metric_{DiagnosticMetric::QUEUE_DEPTH};
};

}  // namespace esphome::uart_proxy

#endif
