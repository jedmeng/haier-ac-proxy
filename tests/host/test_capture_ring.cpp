#include <unity.h>

#include "capture_ring.h"

using namespace esphome::uart_proxy;

namespace {

CaptureRecord make_record(uint64_t sequence, uint8_t value) {
  CaptureRecord record;
  record.sequence = sequence;
  record.size = 1;
  record.data[0] = value;
  return record;
}

void test_capture_ring_preserves_order() {
  CaptureRing ring;
  TEST_ASSERT_TRUE(ring.push(make_record(1, 0x11)));
  TEST_ASSERT_TRUE(ring.push(make_record(2, 0x22)));
  CaptureSession session;
  session.session_id = 7;
  UploadBatch batch;
  TEST_ASSERT_TRUE(ring.move_to_batch(session, batch));
  TEST_ASSERT_EQUAL_UINT8(2, batch.count);
  TEST_ASSERT_EQUAL_UINT64(1, batch.first_sequence);
  TEST_ASSERT_EQUAL_UINT64(2, batch.last_sequence);
  TEST_ASSERT_EQUAL_HEX8(0x11, batch.records[0].data[0]);
  TEST_ASSERT_TRUE(ring.empty());
}

void test_capture_ring_marks_actual_gap() {
  CaptureRing ring;
  for (uint64_t i = 1; i <= CAPTURE_QUEUE_CAPACITY; i++)
    TEST_ASSERT_TRUE(ring.push(make_record(i, static_cast<uint8_t>(i))));
  TEST_ASSERT_FALSE(ring.push(make_record(CAPTURE_QUEUE_CAPACITY + 1, 0xEE)));
  UploadBatch batch;
  CaptureSession session;
  TEST_ASSERT_TRUE(ring.move_to_batch(session, batch, 1));
  TEST_ASSERT_EQUAL_UINT64(2, batch.records[0].sequence);
  TEST_ASSERT_EQUAL_UINT32(1, batch.records[0].dropped_before);
  TEST_ASSERT_EQUAL_UINT64(1, ring.dropped_total());
}

}  // namespace

void run_capture_ring_tests() {
  RUN_TEST(test_capture_ring_preserves_order);
  RUN_TEST(test_capture_ring_marks_actual_gap);
}
