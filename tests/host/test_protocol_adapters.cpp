#include <unity.h>

#include <cmath>
#include <string>
#include <vector>

#include "adapter_registry.h"
#include "hon_adapter.h"
#include "smartair2_adapter.h"

using namespace esphome::uart_proxy;

namespace {

class FakeDomesticAdapter final : public ProtocolAdapter {
 public:
  AdapterKey key() const override { return AdapterKey::EXTERNAL; }
  const char *key_name() const override { return "domestic_test"; }
  void observe_wifi_frame(const ParsedFrame &) override {}
  void observe_ac_frame(const ParsedFrame &) override {}
  CommandResult build_climate_transaction(const ClimateCommand &, WireBuffer &,
                                           uint16_t &) const override {
    return CommandResult::UNSUPPORTED;
  }
  ClimateStateSnapshot climate_state() const override { return {}; }
};

std::vector<uint8_t> bytes_from_hex(const char *hex) {
  std::vector<uint8_t> result;
  for (size_t index = 0; hex[index] != '\0'; index += 2) {
    const auto nibble = [](char value) -> uint8_t {
      return value <= '9' ? static_cast<uint8_t>(value - '0')
                          : static_cast<uint8_t>(value - 'A' + 10);
    };
    result.push_back(static_cast<uint8_t>((nibble(hex[index]) << 4U) | nibble(hex[index + 1])));
  }
  return result;
}

ParsedFrame status_frame(const std::vector<uint8_t> &payload, uint16_t command = 0x7D01) {
  ParsedFrame frame;
  frame.frame_type = 0x02;
  frame.has_subcommand = true;
  frame.subcommand = command;
  frame.uses_crc = true;
  frame.payload = payload.data();
  frame.payload_size = static_cast<uint16_t>(payload.size());
  return frame;
}

void test_registry_accepts_fake_third_adapter_without_core_changes() {
  AdapterRegistry registry;
  HonAdapter hon;
  Smartair2Adapter smartair2;
  FakeDomesticAdapter domestic;
  TEST_ASSERT_TRUE(registry.add(&hon));
  TEST_ASSERT_TRUE(registry.add(&smartair2));
  TEST_ASSERT_TRUE(registry.add(&domestic));
  TEST_ASSERT_EQUAL_UINT32(3, registry.size());
  TEST_ASSERT_EQUAL_PTR(&domestic, registry.find("domestic_test"));
  TEST_ASSERT_FALSE(registry.add(&domestic));
  TEST_ASSERT_NULL(registry.find("unknown"));
}

void test_hon_observes_status_and_builds_control() {
  std::array<uint8_t, 13> payload{};
  payload[0] = 0x4D;
  payload[1] = 0x01;
  payload[2] = 8;      // 24 C
  payload[4] = 0x21;   // cool + high fan
  payload[7] = 0x01;   // power
  payload[12] = 48;    // 24 C room
  ParsedFrame frame;
  frame.frame_type = 0x02;
  frame.has_subcommand = true;
  frame.subcommand = 0x4D01;
  frame.uses_crc = true;
  frame.payload = payload.data();
  frame.payload_size = payload.size();
  HonAdapter adapter;
  adapter.observe_ac_frame(frame);
  TEST_ASSERT_TRUE(adapter.climate_state().ready);
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 24.0F, adapter.climate_state().target_temperature);

  ClimateCommand command;
  command.has_target_temperature = true;
  command.target_temperature = 25.5F;
  WireBuffer wire;
  uint16_t key = 0;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CommandResult::OK),
                        static_cast<int>(adapter.build_climate_transaction(command, wire, key)));
  TEST_ASSERT_EQUAL_HEX16(0x6001, key);
}

void test_hon_big_data_sample_exposes_all_protocol_blocks() {
  const auto payload = bytes_from_hex(
      "7D01"
      "08002500001100000000"
      "3B006300000300000000000000000000000000000000"
      "03E75A7B6800683E002C01050170");
  HonAdapter adapter;
  adapter.observe_ac_frame(status_frame(payload));

  TEST_ASSERT_TRUE(adapter.climate_state().ready);
  TEST_ASSERT_TRUE(adapter.climate_state().power);
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 24.0F, adapter.climate_state().target_temperature);
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 29.5F, adapter.climate_state().current_temperature);
  TEST_ASSERT_EQUAL_STRING("制冷", adapter.text_value(HonTextMetric::PROTOCOL_MODE).c_str());
  TEST_ASSERT_EQUAL_STRING("未定义", adapter.text_value(HonTextMetric::VERTICAL_AIRFLOW).c_str());
  TEST_ASSERT_EQUAL_STRING("中间", adapter.text_value(HonTextMetric::HORIZONTAL_AIRFLOW).c_str());
  TEST_ASSERT_EQUAL_STRING("优", adapter.text_value(HonTextMetric::AIR_QUALITY).c_str());
  TEST_ASSERT_EQUAL_STRING("ESP/Wi-Fi", adapter.text_value(HonTextMetric::OPERATION_SOURCE).c_str());
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 30.0F, adapter.numeric_value(HonNumericMetric::TARGET_HUMIDITY));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 35.0F, adapter.numeric_value(HonNumericMetric::OUTDOOR_TEMPERATURE));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 999.0F, adapter.numeric_value(HonNumericMetric::POWER));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 25.0F, adapter.numeric_value(HonNumericMetric::INDOOR_COIL_TEMPERATURE));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 59.0F, adapter.numeric_value(HonNumericMetric::OUTDOOR_OUT_AIR_TEMPERATURE));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 40.0F, adapter.numeric_value(HonNumericMetric::OUTDOOR_COIL_TEMPERATURE));
  TEST_ASSERT_TRUE(std::isnan(adapter.numeric_value(HonNumericMetric::OUTDOOR_IN_AIR_TEMPERATURE)));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 40.0F, adapter.numeric_value(HonNumericMetric::OUTDOOR_DEFROST_TEMPERATURE));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 62.0F, adapter.numeric_value(HonNumericMetric::COMPRESSOR_FREQUENCY));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 4.4F, adapter.numeric_value(HonNumericMetric::COMPRESSOR_CURRENT));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 368.0F, adapter.numeric_value(HonNumericMetric::EXPANSION_VALVE_RAW));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 36800.0F / 4095.0F,
                           adapter.numeric_value(HonNumericMetric::EXPANSION_VALVE_PERCENT));
  TEST_ASSERT_EQUAL_STRING("运行", adapter.text_value(HonTextMetric::OUTDOOR_FAN_STATUS).c_str());
  TEST_ASSERT_EQUAL_STRING("关闭", adapter.text_value(HonTextMetric::DEFROST_STATUS).c_str());
  TEST_ASSERT_EQUAL_STRING("运行", adapter.text_value(HonTextMetric::COMPRESSOR_STATUS).c_str());
  TEST_ASSERT_EQUAL_STRING("运行", adapter.text_value(HonTextMetric::INDOOR_FAN_STATUS).c_str());
}

void test_hon_alarm_bitmap_and_count_are_published() {
  const auto payload = bytes_from_hex("0F5A0000000000000001");
  HonAdapter adapter;
  auto frame = status_frame(payload, 0x0F5A);
  frame.frame_type = 0x74;
  adapter.observe_ac_frame(frame);

  TEST_ASSERT_FLOAT_WITHIN(0.01F, 1.0F, adapter.numeric_value(HonNumericMetric::ACTIVE_ALARM_COUNT));
  TEST_ASSERT_EQUAL_STRING("室外模块故障", adapter.text_value(HonTextMetric::ACTIVE_ALARMS).c_str());
  TEST_ASSERT_EQUAL_STRING("0000000000000001", adapter.text_value(HonTextMetric::ALARM_BITMAP).c_str());
}

void test_hon_network_frame_exposes_state_signal_and_reserved_bytes() {
  const auto payload = bytes_from_hex("12003437");
  auto frame = status_frame(payload);
  frame.frame_type = 0xF7;
  HonAdapter adapter;
  adapter.observe_wifi_frame(frame);

  TEST_ASSERT_EQUAL_STRING("已连接", adapter.text_value(HonTextMetric::NETWORK_STATE).c_str());
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 55.0F,
                           adapter.numeric_value(HonNumericMetric::NETWORK_SIGNAL_QUALITY));
  TEST_ASSERT_EQUAL_STRING("1234", adapter.text_value(HonTextMetric::NETWORK_RESERVED).c_str());
}

void test_hon_feature_commands_preserve_template_and_change_target_bits() {
  const auto payload = bytes_from_hex(
      "7D01"
      "08002500001100000000"
      "3B006300000300000000000000000000000000000000"
      "03E75A7B6800683E002C01050170");
  HonAdapter adapter;
  adapter.observe_ac_frame(status_frame(payload));

  HonFeatureCommand command;
  command.kind = HonFeatureCommand::Kind::SWITCH;
  command.feature = static_cast<uint8_t>(HonSwitchFeature::DISPLAY);
  command.value = 1;
  WireBuffer wire;
  uint16_t key = 0;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CommandResult::OK),
                        static_cast<int>(adapter.build_feature_transaction(command, wire, key)));
  TEST_ASSERT_EQUAL_HEX16(0x6001, key);

  HaierFrameCodec codec;
  PayloadBuffer decoded_payload;
  ParsedFrame decoded;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), decoded, decoded_payload)));
  TEST_ASSERT_EQUAL_HEX16(0x6001, decoded.subcommand);
  TEST_ASSERT_BITS_HIGH(0x02, decoded.payload[2 + 4]);
  TEST_ASSERT_EQUAL_HEX8(0x08, decoded.payload[2]);
  TEST_ASSERT_EQUAL_HEX8(0x25, decoded.payload[2 + 2]);

  command.kind = HonFeatureCommand::Kind::SELECT;
  command.feature = static_cast<uint8_t>(HonSelectFeature::HORIZONTAL_AIRFLOW);
  command.value = 0x07;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CommandResult::OK),
                        static_cast<int>(adapter.build_feature_transaction(command, wire, key)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), decoded, decoded_payload)));
  TEST_ASSERT_EQUAL_HEX8(0x07, decoded.payload[2 + 7] & 0x07U);

  command.value = 0x02;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CommandResult::UNSUPPORTED),
                        static_cast<int>(adapter.build_feature_transaction(command, wire, key)));
}

void test_hon_beeper_preference_changes_packets_and_survives_status_updates() {
  const auto payload = bytes_from_hex(
      "7D01"
      "08002500001100000000"
      "3B006300000300000000000000000000000000000000"
      "03E75A7B6800683E002C01050170");
  HonAdapter adapter;
  adapter.observe_ac_frame(status_frame(payload));

  HonFeatureCommand command;
  command.kind = HonFeatureCommand::Kind::SWITCH;
  command.feature = static_cast<uint8_t>(HonSwitchFeature::BEEPER);
  command.value = 0;
  WireBuffer wire;
  uint16_t key = 0;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CommandResult::OK),
                        static_cast<int>(adapter.build_feature_transaction(command, wire, key)));
  const WireBuffer beeper_off_wire = wire;

  HaierFrameCodec codec;
  PayloadBuffer decoded_payload;
  ParsedFrame decoded;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), decoded, decoded_payload)));
  TEST_ASSERT_BITS_HIGH(0x80, decoded.payload[2 + 5]);

  command.value = 1;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CommandResult::OK),
                        static_cast<int>(adapter.build_feature_transaction(command, wire, key)));
  TEST_ASSERT_EQUAL_UINT16(beeper_off_wire.size, wire.size);
  TEST_ASSERT_NOT_EQUAL(0, std::memcmp(beeper_off_wire.bytes.data(), wire.bytes.data(), wire.size));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), decoded, decoded_payload)));
  TEST_ASSERT_BITS_LOW(0x80, decoded.payload[2 + 5]);

  adapter.set_beeper_enabled(false);
  adapter.observe_ac_frame(status_frame(payload));
  bool switch_state = true;
  TEST_ASSERT_TRUE(adapter.switch_value(HonSwitchFeature::BEEPER, switch_state));
  TEST_ASSERT_FALSE(switch_state);

  ClimateCommand power;
  power.has_power = true;
  power.power = true;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CommandResult::OK),
                        static_cast<int>(adapter.build_climate_transaction(power, wire, key)));
  TEST_ASSERT_EQUAL_HEX16(0x6001, key);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), decoded, decoded_payload)));
  TEST_ASSERT_BITS_HIGH(0x80, decoded.payload[2 + 5]);

  adapter.set_beeper_enabled(true);
  ClimateCommand temperature;
  temperature.has_target_temperature = true;
  temperature.target_temperature = 25.0F;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CommandResult::OK),
                        static_cast<int>(adapter.build_climate_transaction(temperature, wire, key)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), decoded, decoded_payload)));
  TEST_ASSERT_BITS_LOW(0x80, decoded.payload[2 + 5]);
}

void test_hon_beeper_off_rewrites_forwarded_group_control_request() {
  const auto request_payload = bytes_from_hex("600108002500001100000000");
  HaierFrameCodec codec;
  WireBuffer original_wire;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(DecodeResult::VALID),
      static_cast<int>(codec.encode(0x01, {request_payload.data(), request_payload.size()}, true, original_wire)));

  PayloadBuffer decoded_payload;
  ParsedFrame request;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(original_wire.span(), request, decoded_payload)));
  TEST_ASSERT_BITS_LOW(0x80, request.payload[2 + 5]);

  HonAdapter adapter;
  WireBuffer forwarded_wire;
  bool modified = true;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(CommandResult::OK),
      static_cast<int>(adapter.transform_forwarded_request(request, forwarded_wire, modified)));
  TEST_ASSERT_FALSE(modified);

  adapter.set_beeper_enabled(false);
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(CommandResult::OK),
      static_cast<int>(adapter.transform_forwarded_request(request, forwarded_wire, modified)));
  TEST_ASSERT_TRUE(modified);
  TEST_ASSERT_NOT_EQUAL(0, std::memcmp(original_wire.bytes.data(), forwarded_wire.bytes.data(), original_wire.size));

  PayloadBuffer forwarded_payload;
  ParsedFrame forwarded;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(forwarded_wire.span(), forwarded, forwarded_payload)));
  TEST_ASSERT_EQUAL_HEX16(0x6001, forwarded.subcommand);
  TEST_ASSERT_BITS_HIGH(0x80, forwarded.payload[2 + 5]);
  TEST_ASSERT_EQUAL_UINT16(request.payload_size, forwarded.payload_size);
  for (size_t index = 0; index < request.payload_size; index++) {
    if (index != 2 + 5)
      TEST_ASSERT_EQUAL_HEX8(request.payload[index], forwarded.payload[index]);
  }

  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(CommandResult::OK),
      static_cast<int>(adapter.transform_forwarded_request(forwarded, original_wire, modified)));
  TEST_ASSERT_FALSE(modified);
}

void test_hon_status_response_confirms_group_control_transaction() {
  const auto payload = bytes_from_hex(
      "6D01"
      "09000500000100000000"
      "35005F00000300000000000000000000000000000000");
  HonAdapter adapter;
  ActiveTransactionView active;
  active.origin = TransactionOrigin::HOME_ASSISTANT;
  active.request_frame_type = 0x01;
  active.request_key = 0x6001;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(ResponseDisposition::MATCH_ACTIVE_HA_RESPONSE),
      static_cast<int>(adapter.classify_ac_frame(status_frame(payload, 0x6D01), &active)));
}

void test_hon_builds_all_poll_queries() {
  HonAdapter adapter;
  HaierFrameCodec codec;
  WireBuffer wire;
  PayloadBuffer payload;
  ParsedFrame parsed;
  uint8_t frame_type = 0;
  uint16_t key = 0;

  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(CommandResult::OK),
      static_cast<int>(adapter.build_poll_transaction(HonPollKind::REGULAR_STATUS, wire, frame_type, key)));
  TEST_ASSERT_EQUAL_HEX8(0x01, frame_type);
  TEST_ASSERT_EQUAL_HEX16(0x4D01, key);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), parsed, payload)));
  TEST_ASSERT_EQUAL_HEX16(0x4D01, parsed.subcommand);

  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(CommandResult::OK),
      static_cast<int>(adapter.build_poll_transaction(HonPollKind::EXTENDED_STATUS, wire, frame_type, key)));
  TEST_ASSERT_EQUAL_HEX8(0x01, frame_type);
  TEST_ASSERT_EQUAL_HEX16(0x4DFE, key);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), parsed, payload)));
  TEST_ASSERT_EQUAL_HEX16(0x4DFE, parsed.subcommand);

  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(CommandResult::OK),
      static_cast<int>(adapter.build_poll_transaction(HonPollKind::MANAGEMENT_INFO, wire, frame_type, key)));
  TEST_ASSERT_EQUAL_HEX8(0xFC, frame_type);
  TEST_ASSERT_EQUAL_HEX16(0x00FC, key);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), parsed, payload)));
  TEST_ASSERT_EQUAL_HEX8(0xFC, parsed.frame_type);
  TEST_ASSERT_EQUAL_UINT16(0, parsed.payload_size);

  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(CommandResult::OK),
      static_cast<int>(adapter.build_poll_transaction(HonPollKind::ALARM_STATUS, wire, frame_type, key)));
  TEST_ASSERT_EQUAL_HEX8(0x73, frame_type);
  TEST_ASSERT_EQUAL_HEX16(0x0073, key);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), parsed, payload)));
  TEST_ASSERT_EQUAL_HEX8(0x73, parsed.frame_type);
  TEST_ASSERT_EQUAL_UINT16(0, parsed.payload_size);
}

void test_hon_matches_each_poll_response_to_its_request() {
  HonAdapter adapter;
  ActiveTransactionView active;
  active.origin = TransactionOrigin::POLL;
  active.request_frame_type = 0x01;

  const auto regular_payload = bytes_from_hex("6D0100000000000000000000");
  active.request_key = 0x4D01;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(ResponseDisposition::MATCH_ACTIVE_POLL_RESPONSE),
      static_cast<int>(adapter.classify_ac_frame(status_frame(regular_payload, 0x6D01), &active)));

  const auto extended_payload = bytes_from_hex("7D0100000000000000000000");
  active.request_key = 0x4DFE;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(ResponseDisposition::MATCH_ACTIVE_POLL_RESPONSE),
      static_cast<int>(adapter.classify_ac_frame(status_frame(extended_payload, 0x7D01), &active)));

  ParsedFrame management;
  management.frame_type = 0xFD;
  active.request_frame_type = 0xFC;
  active.request_key = 0xFC;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(ResponseDisposition::MATCH_ACTIVE_POLL_RESPONSE),
      static_cast<int>(adapter.classify_ac_frame(management, &active)));

  ParsedFrame alarm;
  alarm.frame_type = 0x74;
  active.request_frame_type = 0x73;
  active.request_key = 0x73;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(ResponseDisposition::MATCH_ACTIVE_POLL_RESPONSE),
      static_cast<int>(adapter.classify_ac_frame(alarm, &active)));

  active.request_key = 0x4D01;
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(ResponseDisposition::AMBIGUOUS),
      static_cast<int>(adapter.classify_ac_frame(status_frame(extended_payload, 0x7D01), &active)));
}

void test_smartair2_power_command_does_not_need_template() {
  Smartair2Adapter adapter;
  ClimateCommand command;
  command.has_power = true;
  command.power = true;
  WireBuffer wire;
  uint16_t key = 0;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CommandResult::OK),
                        static_cast<int>(adapter.build_climate_transaction(command, wire, key)));
  TEST_ASSERT_EQUAL_HEX16(0x4D02, key);
  HaierFrameCodec codec;
  PayloadBuffer payload;
  ParsedFrame parsed;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), parsed, payload)));
  TEST_ASSERT_EQUAL_HEX16(0x4D02, parsed.subcommand);
}

}  // namespace

void run_protocol_adapter_tests() {
  RUN_TEST(test_registry_accepts_fake_third_adapter_without_core_changes);
  RUN_TEST(test_hon_observes_status_and_builds_control);
  RUN_TEST(test_hon_big_data_sample_exposes_all_protocol_blocks);
  RUN_TEST(test_hon_alarm_bitmap_and_count_are_published);
  RUN_TEST(test_hon_network_frame_exposes_state_signal_and_reserved_bytes);
  RUN_TEST(test_hon_feature_commands_preserve_template_and_change_target_bits);
  RUN_TEST(test_hon_beeper_preference_changes_packets_and_survives_status_updates);
  RUN_TEST(test_hon_beeper_off_rewrites_forwarded_group_control_request);
  RUN_TEST(test_hon_status_response_confirms_group_control_transaction);
  RUN_TEST(test_hon_builds_all_poll_queries);
  RUN_TEST(test_hon_matches_each_poll_response_to_its_request);
  RUN_TEST(test_smartair2_power_command_does_not_need_template);
}
