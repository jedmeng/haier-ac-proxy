#include <cstdint>

#include <unity.h>

#include "hon_poll_scheduler.h"

using namespace esphome::uart_proxy;

namespace {

HonPollScheduler regular_only_scheduler() {
  HonPollScheduler scheduler;
  scheduler.set_interval(HonPollKind::EXTENDED_STATUS, 0);
  scheduler.set_interval(HonPollKind::MANAGEMENT_INFO, 0);
  scheduler.set_interval(HonPollKind::ALARM_STATUS, 0);
  return scheduler;
}

void test_hon_poll_defaults_and_round_robin_due_order() {
  HonPollScheduler scheduler;
  scheduler.start(100);
  HonPollKind kind = HonPollKind::COUNT;
  TEST_ASSERT_FALSE(scheduler.next_due(10099, kind));
  TEST_ASSERT_TRUE(scheduler.next_due(10100, kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(HonPollKind::REGULAR_STATUS), static_cast<int>(kind));
  scheduler.note_request(kind, 10100);
  TEST_ASSERT_TRUE(scheduler.next_due(10100, kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(HonPollKind::MANAGEMENT_INFO), static_cast<int>(kind));
  scheduler.note_request(kind, 10100);
  TEST_ASSERT_TRUE(scheduler.next_due(10100, kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(HonPollKind::ALARM_STATUS), static_cast<int>(kind));
  scheduler.set_interval(HonPollKind::REGULAR_STATUS, 0);
  scheduler.set_interval(HonPollKind::MANAGEMENT_INFO, 0);
  scheduler.set_interval(HonPollKind::ALARM_STATUS, 0);
  TEST_ASSERT_FALSE(scheduler.next_due(120099, kind));
  TEST_ASSERT_TRUE(scheduler.next_due(120100, kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(HonPollKind::EXTENDED_STATUS), static_cast<int>(kind));
}

void test_hon_poll_recent_factory_response_refreshes_freshness() {
  HonPollScheduler scheduler = regular_only_scheduler();
  scheduler.start(0);
  scheduler.note_response(HonPollKind::REGULAR_STATUS, 7000);
  HonPollKind kind = HonPollKind::COUNT;
  TEST_ASSERT_FALSE(scheduler.next_due(10000, kind));
  TEST_ASSERT_FALSE(scheduler.next_due(16999, kind));
  TEST_ASSERT_TRUE(scheduler.next_due(17000, kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(HonPollKind::REGULAR_STATUS), static_cast<int>(kind));
}

void test_hon_poll_request_waits_full_period_before_retry() {
  HonPollScheduler scheduler = regular_only_scheduler();
  scheduler.start(0);
  HonPollKind kind = HonPollKind::COUNT;
  TEST_ASSERT_TRUE(scheduler.next_due(10000, kind));
  scheduler.note_request(kind, 10000);
  TEST_ASSERT_FALSE(scheduler.next_due(10500, kind));
  TEST_ASSERT_FALSE(scheduler.next_due(19999, kind));
  TEST_ASSERT_TRUE(scheduler.next_due(20000, kind));
}

void test_hon_poll_zero_interval_and_global_disable() {
  HonPollScheduler scheduler = regular_only_scheduler();
  scheduler.set_interval(HonPollKind::REGULAR_STATUS, 0);
  scheduler.start(0);
  HonPollKind kind = HonPollKind::COUNT;
  TEST_ASSERT_FALSE(scheduler.next_due(UINT32_MAX, kind));
  scheduler.set_interval(HonPollKind::REGULAR_STATUS, 1);
  scheduler.start(0);
  scheduler.set_enabled(false);
  TEST_ASSERT_FALSE(scheduler.next_due(1, kind));
}

void test_hon_poll_deadline_is_millis_wrap_safe() {
  HonPollScheduler scheduler = regular_only_scheduler();
  scheduler.start(UINT32_MAX - 4999U);
  const uint32_t due = scheduler.next_due_time(HonPollKind::REGULAR_STATUS);
  HonPollKind kind = HonPollKind::COUNT;
  TEST_ASSERT_FALSE(scheduler.next_due(due - 1U, kind));
  TEST_ASSERT_TRUE(scheduler.next_due(due, kind));
}

}  // namespace

void run_hon_poll_scheduler_tests() {
  RUN_TEST(test_hon_poll_defaults_and_round_robin_due_order);
  RUN_TEST(test_hon_poll_recent_factory_response_refreshes_freshness);
  RUN_TEST(test_hon_poll_request_waits_full_period_before_retry);
  RUN_TEST(test_hon_poll_zero_interval_and_global_disable);
  RUN_TEST(test_hon_poll_deadline_is_millis_wrap_safe);
}
