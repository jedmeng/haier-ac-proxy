#pragma once

#include "esphome/core/defines.h"

#ifdef USE_CLIMATE

#include "esphome/components/climate/climate.h"
#include "esphome/core/component.h"

#include "uart_proxy.h"

namespace esphome::uart_proxy {

class UartProxyClimate : public climate::Climate, public Component {
 public:
  void set_parent(UartProxy *parent) {
    parent_ = parent;
    update_interval_ms_ = parent->diagnostic_update_interval();
  }
  void set_update_interval(uint32_t value) { update_interval_ms_ = value; }

  void setup() override;
  void loop() override;
  void dump_config() override;

 protected:
  climate::ClimateTraits traits() override;
  void control(const climate::ClimateCall &call) override;
  void publish_snapshot_(const ClimateStateSnapshot &snapshot);

  UartProxy *parent_{nullptr};
  ClimateStateSnapshot last_snapshot_{};
  uint32_t last_update_ms_{0};
  uint32_t update_interval_ms_{1000};
  bool published_{false};
};

}  // namespace esphome::uart_proxy

#endif
