#include <array>

#include <unity.h>

#include "capture_manager.h"

using namespace esphome::uart_proxy;

namespace {

class FakeUploader final : public CaptureUploader {
 public:
  bool ready() const override { return ready_; }

  bool submit(const UploadBatch &batch) override {
    if (!ready_ || in_flight_)
      return false;
    submitted_ = batch;
    submit_count_++;
    in_flight_ = true;
    return true;
  }

  void poll() override {}

  bool take_result(HttpBatchResult &result, int &http_status) override {
    if (!result_ready_)
      return false;
    result = next_result_;
    http_status = next_status_;
    result_ready_ = false;
    in_flight_ = false;
    return true;
  }

  void cancel() override { in_flight_ = false; }

  void finish(HttpBatchResult result, int status) {
    next_result_ = result;
    next_status_ = status;
    result_ready_ = true;
  }

  bool ready_{true};
  bool in_flight_{false};
  bool result_ready_{false};
  int submit_count_{0};
  int next_status_{0};
  HttpBatchResult next_result_{HttpBatchResult::RETRYABLE};
  UploadBatch submitted_{};
};

void test_capture_manager_retries_identical_batch_then_releases_it() {
  Diagnostics diagnostics;
  CaptureManager manager;
  FakeUploader uploader;
  manager.set_diagnostics(&diagnostics);
  manager.set_upload_enabled(true);
  manager.configure_retry(3, 10, 100);
  manager.start(1, 2, 3);

  const std::array<uint8_t, 3> bytes{0x01, 0x02, 0x03};
  manager.record(CaptureInitiator::WIFI_MODULE, CaptureRole::REQUEST, CaptureOrigin::RELAY,
                 {bytes.data(), bytes.size()}, 100, 0, 1);
  manager.loop(uploader, 0);
  TEST_ASSERT_EQUAL_INT(1, uploader.submit_count_);
  TEST_ASSERT_EQUAL_UINT64(1, uploader.submitted_.first_sequence);

  uploader.finish(HttpBatchResult::RETRYABLE, 503);
  manager.loop(uploader, 1);
  manager.loop(uploader, 10);
  TEST_ASSERT_EQUAL_INT(1, uploader.submit_count_);
  manager.loop(uploader, 11);
  TEST_ASSERT_EQUAL_INT(2, uploader.submit_count_);
  TEST_ASSERT_EQUAL_UINT64(1, uploader.submitted_.first_sequence);

  uploader.finish(HttpBatchResult::SUCCEEDED, 204);
  manager.loop(uploader, 12);
  TEST_ASSERT_EQUAL_UINT64(1, diagnostics.upload_succeeded);
  TEST_ASSERT_EQUAL_UINT64(1, diagnostics.upload_retries);
  TEST_ASSERT_EQUAL_UINT32(0, manager.queue_size());
  TEST_ASSERT_FALSE(manager.paused());
}

void test_capture_manager_pauses_on_permanent_failure_without_blocking_capture() {
  Diagnostics diagnostics;
  CaptureManager manager;
  FakeUploader uploader;
  manager.set_diagnostics(&diagnostics);
  manager.set_upload_enabled(true);
  manager.start(7, 8, 9);

  const std::array<uint8_t, 1> byte{0xFF};
  manager.record(CaptureInitiator::WIFI_MODULE, CaptureRole::RESPONSE, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 10, 0, 1);
  manager.loop(uploader, 0);
  uploader.finish(HttpBatchResult::PERMANENT_FAILURE, 401);
  manager.loop(uploader, 1);

  TEST_ASSERT_TRUE(manager.paused());
  TEST_ASSERT_EQUAL_UINT64(1, diagnostics.upload_failed);
  manager.record(CaptureInitiator::AIR_CONDITIONER, CaptureRole::REQUEST, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 20, 0, 2);
  TEST_ASSERT_EQUAL_UINT32(1, manager.queue_size());
}

void test_capture_manager_always_records_and_splits_large_transmission() {
  Diagnostics diagnostics;
  CaptureManager manager;
  manager.set_diagnostics(&diagnostics);
  manager.set_upload_enabled(true);
  manager.start(1, 1, 1);

  std::array<uint8_t, CAPTURE_RECORD_PAYLOAD + 1> bytes{};
  manager.record(CaptureInitiator::AIR_CONDITIONER, CaptureRole::REQUEST, CaptureOrigin::RELAY,
                 {bytes.data(), bytes.size()}, 1, 0, 7);
  TEST_ASSERT_EQUAL_UINT32(2, manager.queue_size());
  TEST_ASSERT_EQUAL_UINT64(2, diagnostics.captured_records);
  TEST_ASSERT_EQUAL_UINT64(bytes.size(), diagnostics.captured_bytes);
}

void test_capture_manager_honors_configured_batch_size() {
  CaptureManager manager;
  FakeUploader uploader;
  manager.set_upload_enabled(true);
  manager.set_batch_records(2);
  manager.start(1, 2, 3);
  const std::array<uint8_t, 1> byte{0x42};
  manager.record(CaptureInitiator::WIFI_MODULE, CaptureRole::REQUEST, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 1, 0, 1);
  manager.record(CaptureInitiator::WIFI_MODULE, CaptureRole::RESPONSE, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 2, 0, 1);
  manager.record(CaptureInitiator::AIR_CONDITIONER, CaptureRole::REQUEST, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 3, 0, 2);
  manager.loop(uploader, 0);
  TEST_ASSERT_EQUAL_UINT8(2, uploader.submitted_.count);
  TEST_ASSERT_EQUAL_UINT32(1, manager.queue_size());
}

void test_log_only_capture_does_not_fill_upload_queue() {
  Diagnostics diagnostics;
  CaptureManager manager;
  manager.set_diagnostics(&diagnostics);
  manager.set_log_enabled(true);
  manager.set_upload_enabled(false);
  manager.start(1, 2, 3);

  const std::array<uint8_t, 2> bytes{0xA5, 0x5A};
  manager.record(CaptureInitiator::WIFI_MODULE, CaptureRole::REQUEST, CaptureOrigin::RELAY,
                 {bytes.data(), bytes.size()}, 1, 0, 1);

  TEST_ASSERT_EQUAL_UINT32(0, manager.queue_size());
  TEST_ASSERT_EQUAL_UINT64(1, diagnostics.captured_records);
  TEST_ASSERT_EQUAL_UINT64(2, diagnostics.captured_bytes);
  TEST_ASSERT_EQUAL_UINT64(0, diagnostics.capture_dropped_records);
}

}  // namespace

void run_capture_manager_tests() {
  RUN_TEST(test_capture_manager_retries_identical_batch_then_releases_it);
  RUN_TEST(test_capture_manager_pauses_on_permanent_failure_without_blocking_capture);
  RUN_TEST(test_capture_manager_always_records_and_splits_large_transmission);
  RUN_TEST(test_capture_manager_honors_configured_batch_size);
  RUN_TEST(test_log_only_capture_does_not_fill_upload_queue);
}
