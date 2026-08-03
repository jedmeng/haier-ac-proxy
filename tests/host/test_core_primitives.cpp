#include <unity.h>

#include "capture_exchange.h"
#include "core_types.h"

using namespace esphome::uart_proxy;

namespace {

void test_fixed_bytes_rejects_overflow() {
  FixedBytes<2> bytes;
  TEST_ASSERT_TRUE(bytes.append(0x01));
  TEST_ASSERT_TRUE(bytes.append(0x02));
  TEST_ASSERT_FALSE(bytes.append(0x03));
  TEST_ASSERT_EQUAL_UINT16(2, bytes.size);
}

void test_capture_direction_mapping() {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Direction::WIFI_TO_AIR),
                        static_cast<int>(direction_for_capture(CaptureInitiator::WIFI_MODULE,
                                                               CaptureRole::REQUEST)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Direction::AIR_TO_WIFI),
                        static_cast<int>(direction_for_capture(CaptureInitiator::WIFI_MODULE,
                                                               CaptureRole::RESPONSE)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Direction::AIR_TO_WIFI),
                        static_cast<int>(direction_for_capture(CaptureInitiator::AIR_CONDITIONER,
                                                               CaptureRole::REQUEST)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Direction::WIFI_TO_AIR),
                        static_cast<int>(direction_for_capture(CaptureInitiator::AIR_CONDITIONER,
                                                               CaptureRole::RESPONSE)));
}

void test_capture_exchange_tracker_classifies_both_initiators() {
  CaptureExchangeTracker tracker;
  const auto wifi_request = tracker.classify(Direction::WIFI_TO_AIR, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureInitiator::WIFI_MODULE),
                        static_cast<int>(wifi_request.initiator));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureRole::REQUEST), static_cast<int>(wifi_request.role));

  const auto air_response = tracker.classify(Direction::AIR_TO_WIFI, 10);
  TEST_ASSERT_EQUAL_UINT32(wifi_request.exchange_sequence, air_response.exchange_sequence);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureRole::RESPONSE), static_cast<int>(air_response.role));

  const auto next_wifi_request = tracker.classify(Direction::WIFI_TO_AIR, 20);
  TEST_ASSERT_GREATER_THAN(wifi_request.exchange_sequence, next_wifi_request.exchange_sequence);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureRole::REQUEST), static_cast<int>(next_wifi_request.role));

  const auto air_request = tracker.classify(Direction::AIR_TO_WIFI, 300);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureInitiator::AIR_CONDITIONER),
                        static_cast<int>(air_request.initiator));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureRole::REQUEST), static_cast<int>(air_request.role));
}

}  // namespace

void run_core_primitive_tests() {
  RUN_TEST(test_fixed_bytes_rejects_overflow);
  RUN_TEST(test_capture_direction_mapping);
  RUN_TEST(test_capture_exchange_tracker_classifies_both_initiators);
}
