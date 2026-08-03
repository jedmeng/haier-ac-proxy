#pragma once

#include "protocol_adapter.h"

namespace esphome::uart_proxy {

class Smartair2Adapter final : public ProtocolAdapter {
 public:
  AdapterKey key() const override { return AdapterKey::SMARTAIR2; }
  const char *key_name() const override { return "smartair2"; }
  void observe_wifi_frame(const ParsedFrame &frame) override;
  void observe_air_frame(const ParsedFrame &frame) override;
  ResponseDisposition classify_air_frame(const ParsedFrame &air_frame,
                                          const ActiveTransactionView *active) const override;
  CommandResult build_climate_transaction(const ClimateCommand &command, WireBuffer &out,
                                           uint16_t &request_key) const override;
  ClimateStateSnapshot climate_state() const override { return state_; }

 private:
  void observe_status_(const ParsedFrame &frame);

  std::array<uint8_t, 24> control_template_{};
  bool has_control_template_{false};
  bool last_crc_{false};
  ClimateStateSnapshot state_{};
};

}  // namespace esphome::uart_proxy
