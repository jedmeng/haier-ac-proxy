#include <unity.h>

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
  void observe_air_frame(const ParsedFrame &) override {}
  CommandResult build_climate_transaction(const ClimateCommand &, WireBuffer &,
                                           uint16_t &) const override {
    return CommandResult::UNSUPPORTED;
  }
  ClimateStateSnapshot climate_state() const override { return {}; }
};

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
  adapter.observe_air_frame(frame);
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
  RUN_TEST(test_smartair2_power_command_does_not_need_template);
}
