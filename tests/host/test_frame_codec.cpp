#include <unity.h>

#include "frame_codec.h"

using namespace esphome::uart_proxy;

namespace {

void test_frame_round_trip_with_crc_and_escape() {
  const uint8_t payload_data[] = {0x4D, 0x01, 0xFF, 0x00, 0x7F};
  HaierFrameCodec codec;
  WireBuffer wire;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.encode(0x01, {payload_data, sizeof(payload_data)}, true, wire)));
  TEST_ASSERT_GREATER_THAN(sizeof(payload_data), wire.size);

  ParsedFrame parsed;
  PayloadBuffer payload;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), parsed, payload)));
  TEST_ASSERT_EQUAL_HEX8(0x01, parsed.frame_type);
  TEST_ASSERT_TRUE(parsed.uses_crc);
  TEST_ASSERT_EQUAL_HEX16(0x4D01, parsed.subcommand);
  TEST_ASSERT_EQUAL_UINT16(sizeof(payload_data), parsed.payload_size);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(payload_data, parsed.payload, sizeof(payload_data));
}

void test_frame_round_trip_without_crc() {
  const uint8_t payload_data[] = {0x4D, 0x02};
  HaierFrameCodec codec;
  WireBuffer wire;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.encode(0x01, {payload_data, sizeof(payload_data)}, false, wire)));
  ParsedFrame parsed;
  PayloadBuffer payload;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.decode(wire.span(), parsed, payload)));
  TEST_ASSERT_FALSE(parsed.uses_crc);
}

void test_corrupt_frame_is_rejected() {
  const uint8_t payload_data[] = {0x4D, 0x01, 0x10};
  HaierFrameCodec codec;
  WireBuffer wire;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.encode(0x01, {payload_data, sizeof(payload_data)}, true, wire)));
  wire.bytes[wire.size - 1] ^= 0x01;
  ParsedFrame parsed;
  PayloadBuffer payload;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::INVALID_CRC),
                        static_cast<int>(codec.decode(wire.span(), parsed, payload)));
}

void test_frame_assembler_times_out_raw_data() {
  FrameAssembler assembler;
  assembler.set_inter_byte_timeout(5);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameAssembler::Event::NONE),
                        static_cast<int>(assembler.push(0x12, 1).event));
  const auto result = assembler.poll(7);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameAssembler::Event::RAW_TIMEOUT), static_cast<int>(result.event));
  TEST_ASSERT_EQUAL_UINT16(1, result.wire.size);
  TEST_ASSERT_EQUAL_HEX8(0x12, result.wire.bytes[0]);
}

void test_frame_assembler_ignores_stale_poll_timestamp() {
  FrameAssembler assembler;
  assembler.set_inter_byte_timeout(5);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameAssembler::Event::NONE),
                        static_cast<int>(assembler.push(0x12, 101).event));

  // 主循环可能在 UART 读取前取得 100，字节则在稍后的 101 到达；这不代表已经超时。
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameAssembler::Event::NONE),
                        static_cast<int>(assembler.poll(100).event));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameAssembler::Event::RAW_TIMEOUT),
                        static_cast<int>(assembler.poll(107).event));
}

}  // namespace

void run_frame_codec_tests() {
  RUN_TEST(test_frame_round_trip_with_crc_and_escape);
  RUN_TEST(test_frame_round_trip_without_crc);
  RUN_TEST(test_corrupt_frame_is_rejected);
  RUN_TEST(test_frame_assembler_times_out_raw_data);
  RUN_TEST(test_frame_assembler_ignores_stale_poll_timestamp);
}
