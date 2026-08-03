#include <unity.h>

#include "interceptor.h"

using namespace esphome::uart_proxy;

namespace {

void test_first_matching_rule_drops() {
  HaierFrameCodec codec;
  const uint8_t payload_data[] = {0x4D, 0x01, 0x10};
  WireBuffer wire;
  codec.encode(0x01, {payload_data, sizeof(payload_data)}, true, wire);
  PayloadBuffer payload;
  ParsedFrame parsed;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), parsed, payload)));

  InterceptorRule later;
  later.id = 2;
  later.priority = 20;
  later.has_subcommand = true;
  later.subcommand = 0x4D01;
  later.action = FilterAction::PASS;
  InterceptorRule first = later;
  first.id = 1;
  first.priority = 10;
  first.action = FilterAction::DROP;
  Interceptor interceptor;
  TEST_ASSERT_TRUE(interceptor.add_rule(later));
  TEST_ASSERT_TRUE(interceptor.add_rule(first));
  const auto result = interceptor.evaluate(wire.span(), parsed);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FilterAction::DROP), static_cast<int>(result.action));
  TEST_ASSERT_EQUAL_UINT16(1, result.rule_id);
  TEST_ASSERT_TRUE(result.wire.empty());
}

void test_modify_reencodes_valid_frame() {
  HaierFrameCodec codec;
  const uint8_t payload_data[] = {0x4D, 0x01, 0x10};
  WireBuffer wire;
  codec.encode(0x01, {payload_data, sizeof(payload_data)}, true, wire);
  PayloadBuffer payload;
  ParsedFrame parsed;
  codec.decode(wire.span(), parsed, payload);

  InterceptorRule rule;
  rule.id = 3;
  rule.has_subcommand = true;
  rule.subcommand = 0x4D01;
  rule.action = FilterAction::MODIFY;
  rule.write_count = 1;
  rule.writes[0].offset = 2;
  rule.writes[0].size = 1;
  rule.writes[0].value[0] = 0x05;
  rule.writes[0].mask[0] = 0x0F;
  Interceptor interceptor;
  interceptor.add_rule(rule);
  const auto result = interceptor.evaluate(wire.span(), parsed);
  TEST_ASSERT_FALSE(result.error);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FilterAction::MODIFY), static_cast<int>(result.action));
  PayloadBuffer mutated_payload;
  ParsedFrame mutated;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(result.wire.span(), mutated, mutated_payload)));
  TEST_ASSERT_EQUAL_HEX8(0x15, mutated.payload[2]);
}

}  // namespace

void run_interceptor_tests() {
  RUN_TEST(test_first_matching_rule_drops);
  RUN_TEST(test_modify_reencodes_valid_frame);
}
