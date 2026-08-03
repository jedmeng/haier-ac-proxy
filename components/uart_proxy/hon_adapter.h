#pragma once

#include "protocol_adapter.h"

namespace esphome::uart_proxy {

class HonAdapter final : public ProtocolAdapter {
 public:
  AdapterKey key() const override { return AdapterKey::HON; }
  const char *key_name() const override { return "hon"; }
  void observe_wifi_frame(const ParsedFrame &frame) override;
  void observe_air_frame(const ParsedFrame &frame) override;
  ResponseDisposition classify_air_frame(const ParsedFrame &air_frame,
                                          const ActiveTransactionView *active) const override;
  CommandResult build_climate_transaction(const ClimateCommand &command, WireBuffer &out,
                                           uint16_t &request_key) const override;
  ClimateStateSnapshot climate_state() const override { return state_; }

 private:
  void observe_status_(const ParsedFrame &frame);

  std::array<uint8_t, 10> control_template_{};
  bool has_control_template_{false};
  bool last_crc_{true};
  ClimateStateSnapshot state_{};
};

}  // namespace esphome::uart_proxy
