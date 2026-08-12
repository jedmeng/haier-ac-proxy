#pragma once

#include <string>

#include "protocol_adapter.h"

namespace esphome::uart_proxy {

class HonAdapter final : public ProtocolAdapter {
 public:
  AdapterKey key() const override { return AdapterKey::HON; }
  const char *key_name() const override { return "hon"; }
  void observe_wifi_frame(const ParsedFrame &frame) override;
  void observe_ac_frame(const ParsedFrame &frame) override;
  CommandResult transform_forwarded_request(const ParsedFrame &request, WireBuffer &out,
                                            bool &modified) const override;
  ResponseDisposition classify_ac_frame(const ParsedFrame &ac_frame,
                                          const ActiveTransactionView *active) const override;
  CommandResult build_climate_transaction(const ClimateCommand &command, WireBuffer &out,
                                           uint16_t &request_key) const override;
  ClimateStateSnapshot climate_state() const override { return state_; }
  const HonStateSnapshot &hon_state() const { return hon_state_; }
  float numeric_value(HonNumericMetric metric) const;
  std::string text_value(HonTextMetric metric) const;
  bool binary_value(HonBinaryMetric metric, bool &value) const;
  bool switch_value(HonSwitchFeature feature, bool &value) const;
  bool select_value(HonSelectFeature feature, uint8_t &value) const;
  void set_beeper_enabled(bool enabled) { beeper_enabled_ = enabled; }
  bool beeper_enabled() const { return beeper_enabled_; }
  CommandResult build_feature_transaction(const HonFeatureCommand &command, WireBuffer &out,
                                          uint16_t &request_key) const;
  CommandResult build_poll_transaction(HonPollKind kind, WireBuffer &out, uint8_t &request_frame_type,
                                       uint16_t &request_key) const;
  bool poll_kind_for_response(const ParsedFrame &frame, HonPollKind &kind) const;

 private:
  void observe_status_(const ParsedFrame &frame);
  static void apply_beeper_preference_(std::array<uint8_t, 10> &control, bool enabled);
  CommandResult encode_group_control_(const std::array<uint8_t, 10> &control, WireBuffer &out,
                                      uint16_t &request_key) const;

  std::array<uint8_t, 10> control_template_{};
  bool has_control_template_{false};
  bool last_crc_{true};
  // This is a per-command "suppress beep" option, not persistent AC status.
  bool beeper_enabled_{true};
  ClimateStateSnapshot state_{};
  HonStateSnapshot hon_state_{};
};

}  // namespace esphome::uart_proxy
