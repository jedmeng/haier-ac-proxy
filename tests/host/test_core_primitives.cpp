#include <unity.h>

#include <limits>
#include <string>

#include "capture_exchange.h"
#include "core_types.h"
#include "state_change.h"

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
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Direction::WIFI_TO_AC),
                        static_cast<int>(direction_for_capture(CaptureInitiator::WIFI_MODULE,
                                                               CaptureRole::REQUEST)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Direction::AC_TO_WIFI),
                        static_cast<int>(direction_for_capture(CaptureInitiator::WIFI_MODULE,
                                                               CaptureRole::RESPONSE)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Direction::AC_TO_WIFI),
                        static_cast<int>(direction_for_capture(CaptureInitiator::AIR_CONDITIONER,
                                                               CaptureRole::REQUEST)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Direction::WIFI_TO_AC),
                        static_cast<int>(direction_for_capture(CaptureInitiator::AIR_CONDITIONER,
                                                               CaptureRole::RESPONSE)));
}

void test_capture_exchange_tracker_classifies_both_initiators() {
  CaptureExchangeTracker tracker;
  const auto wifi_request = tracker.classify(Direction::WIFI_TO_AC, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureInitiator::WIFI_MODULE),
                        static_cast<int>(wifi_request.initiator));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureRole::REQUEST), static_cast<int>(wifi_request.role));

  const auto ac_response = tracker.classify(Direction::AC_TO_WIFI, 10);
  TEST_ASSERT_EQUAL_UINT32(wifi_request.exchange_sequence, ac_response.exchange_sequence);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureRole::RESPONSE), static_cast<int>(ac_response.role));

  const auto next_wifi_request = tracker.classify(Direction::WIFI_TO_AC, 20);
  TEST_ASSERT_GREATER_THAN(wifi_request.exchange_sequence, next_wifi_request.exchange_sequence);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureRole::REQUEST), static_cast<int>(next_wifi_request.role));

  const auto ac_request = tracker.classify(Direction::AC_TO_WIFI, 300);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureInitiator::AIR_CONDITIONER),
                        static_cast<int>(ac_request.initiator));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(CaptureRole::REQUEST), static_cast<int>(ac_request.role));
}

void test_state_change_publishes_initial_and_changed_values_only() {
  TEST_ASSERT_TRUE(should_publish_state(false, 0.0F, 0.0F));
  TEST_ASSERT_FALSE(should_publish_state(true, 29.0F, 29.0F));
  TEST_ASSERT_TRUE(should_publish_state(true, 29.0F, 30.0F));

  TEST_ASSERT_TRUE(should_publish_state(false, std::string{}, std::string{}));
  TEST_ASSERT_FALSE(should_publish_state(true, std::string{"ready"}, std::string{"ready"}));
  TEST_ASSERT_TRUE(should_publish_state(true, std::string{"ready"}, std::string{"queued"}));
}

void test_state_change_treats_consecutive_nan_as_unchanged() {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  TEST_ASSERT_TRUE(should_publish_state(false, nan, nan));
  TEST_ASSERT_FALSE(should_publish_state(true, nan, nan));
  TEST_ASSERT_TRUE(should_publish_state(true, nan, 29.0F));
  TEST_ASSERT_TRUE(should_publish_state(true, 29.0F, nan));
}

void test_float_state_comparison_supports_tolerance_and_infinity() {
  const float infinity = std::numeric_limits<float>::infinity();
  TEST_ASSERT_TRUE(same_float_state(26.500F, 26.505F, 0.01F));
  TEST_ASSERT_FALSE(same_float_state(26.500F, 26.520F, 0.01F));
  TEST_ASSERT_TRUE(same_float_state(infinity, infinity, 0.01F));
  TEST_ASSERT_FALSE(same_float_state(infinity, -infinity, 0.01F));
}

}  // namespace

void run_core_primitive_tests() {
  RUN_TEST(test_fixed_bytes_rejects_overflow);
  RUN_TEST(test_capture_direction_mapping);
  RUN_TEST(test_capture_exchange_tracker_classifies_both_initiators);
  RUN_TEST(test_state_change_publishes_initial_and_changed_values_only);
  RUN_TEST(test_state_change_treats_consecutive_nan_as_unchanged);
  RUN_TEST(test_float_state_comparison_supports_tolerance_and_infinity);
}
