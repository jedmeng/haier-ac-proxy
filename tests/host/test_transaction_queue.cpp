#include <unity.h>

#include "transaction_queue.h"

using namespace esphome::uart_proxy;

namespace {

Transaction make_transaction(TransactionOrigin origin, uint8_t value) {
  Transaction transaction;
  transaction.origin = origin;
  transaction.wire.append(value);
  return transaction;
}

void test_reserved_slots_reject_ha() {
  TransactionQueue queue;
  queue.configure(4, 2);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AdmissionResult::ACCEPTED),
                        static_cast<int>(queue.enqueue(make_transaction(TransactionOrigin::WIFI, 1))));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AdmissionResult::ACCEPTED),
                        static_cast<int>(queue.enqueue(make_transaction(TransactionOrigin::HOME_ASSISTANT, 2))));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AdmissionResult::BUSY),
                        static_cast<int>(queue.enqueue(make_transaction(TransactionOrigin::HOME_ASSISTANT, 3))));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AdmissionResult::ACCEPTED),
                        static_cast<int>(queue.enqueue(make_transaction(TransactionOrigin::WIFI, 4))));
}

void test_reserved_slots_also_reject_active_polling() {
  TransactionQueue queue;
  queue.configure(4, 2);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AdmissionResult::ACCEPTED),
                        static_cast<int>(queue.enqueue(make_transaction(TransactionOrigin::WIFI, 1))));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AdmissionResult::ACCEPTED),
                        static_cast<int>(queue.enqueue(make_transaction(TransactionOrigin::POLL, 2))));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AdmissionResult::BUSY),
                        static_cast<int>(queue.enqueue(make_transaction(TransactionOrigin::POLL, 3))));
}

void test_queue_is_fifo() {
  TransactionQueue queue;
  queue.configure(4, 1);
  queue.enqueue(make_transaction(TransactionOrigin::WIFI, 0x11));
  queue.enqueue(make_transaction(TransactionOrigin::HOME_ASSISTANT, 0x22));
  Transaction out;
  TEST_ASSERT_TRUE(queue.pop(out));
  TEST_ASSERT_EQUAL_HEX8(0x11, out.wire.bytes[0]);
  TEST_ASSERT_TRUE(queue.pop(out));
  TEST_ASSERT_EQUAL_HEX8(0x22, out.wire.bytes[0]);
}

void test_deadline_wrap_safe() {
  TEST_ASSERT_TRUE(deadline_reached(5, UINT32_MAX - 2));
  TEST_ASSERT_FALSE(deadline_reached(UINT32_MAX - 5, 10));
}

}  // namespace

void run_transaction_queue_tests() {
  RUN_TEST(test_reserved_slots_reject_ha);
  RUN_TEST(test_reserved_slots_also_reject_active_polling);
  RUN_TEST(test_queue_is_fifo);
  RUN_TEST(test_deadline_wrap_safe);
}
