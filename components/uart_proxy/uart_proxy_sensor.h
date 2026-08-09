#pragma once

#include "esphome/core/defines.h"

#ifdef USE_SENSOR

#include "esphome/components/sensor/sensor.h"
#include "esphome/core/component.h"

#include "state_change.h"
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
    if (parent_ == nullptr)
      return;
    const float value = parent_->diagnostic_value(metric_);
    if (!should_publish_state(has_published_, last_value_, value))
      return;
    last_value_ = value;
    has_published_ = true;
    publish_state(value);
  }

 protected:
  UartProxy *parent_{nullptr};
  DiagnosticMetric metric_{DiagnosticMetric::QUEUE_DEPTH};
  float last_value_{NAN};
  bool has_published_{false};
};

}  // namespace esphome::uart_proxy

#endif
