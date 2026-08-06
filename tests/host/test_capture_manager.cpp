#include <array>
#include <cstdio>
#include <cstring>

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
}

void test_capture_manager_keeps_probing_after_retry_limit_and_recovers() {
  Diagnostics diagnostics;
  CaptureManager manager;
  FakeUploader uploader;
  manager.set_diagnostics(&diagnostics);
  manager.set_upload_enabled(true);
  manager.configure_retry(2, 10, 100);
  manager.start(1, 2, 3);

  const std::array<uint8_t, 1> byte{0x42};
  manager.record(CaptureInitiator::WIFI_MODULE, CaptureRole::REQUEST, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 100, 0, 1);
  manager.loop(uploader, 0);
  TEST_ASSERT_EQUAL_INT(1, uploader.submit_count_);

  uploader.finish(HttpBatchResult::RETRYABLE, 0);
  manager.loop(uploader, 1);
  manager.record(CaptureInitiator::AIR_CONDITIONER, CaptureRole::RESPONSE, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 200, 0, 1);
  manager.loop(uploader, 11);
  TEST_ASSERT_EQUAL_INT(2, uploader.submit_count_);

  // 快速尝试次数耗尽后不暂停；改为按 retry_max 周期持续探测。
  uploader.finish(HttpBatchResult::RETRYABLE, 0);
  manager.loop(uploader, 12);
  manager.loop(uploader, 111);
  TEST_ASSERT_EQUAL_INT(2, uploader.submit_count_);
  manager.loop(uploader, 112);
  TEST_ASSERT_EQUAL_INT(3, uploader.submit_count_);
  TEST_ASSERT_EQUAL_UINT64(1, uploader.submitted_.first_sequence);

  // 服务器仍离线时继续保持同一批次；恢复后成功释放并继续消费队列。
  uploader.finish(HttpBatchResult::RETRYABLE, 503);
  manager.loop(uploader, 113);
  manager.loop(uploader, 213);
  TEST_ASSERT_EQUAL_INT(4, uploader.submit_count_);
  TEST_ASSERT_EQUAL_UINT64(1, uploader.submitted_.first_sequence);

  uploader.finish(HttpBatchResult::SUCCEEDED, 204);
  manager.loop(uploader, 214);
  TEST_ASSERT_EQUAL_INT(5, uploader.submit_count_);
  TEST_ASSERT_EQUAL_UINT64(2, uploader.submitted_.first_sequence);
  TEST_ASSERT_EQUAL_UINT64(1, diagnostics.upload_succeeded);
  TEST_ASSERT_EQUAL_UINT64(3, diagnostics.upload_retries);

  uploader.finish(HttpBatchResult::SUCCEEDED, 204);
  manager.loop(uploader, 215);
  TEST_ASSERT_EQUAL_UINT64(2, diagnostics.upload_succeeded);
  TEST_ASSERT_EQUAL_UINT32(0, manager.queue_size());
}

void test_capture_manager_recovers_when_server_goes_offline_after_success() {
  Diagnostics diagnostics;
  CaptureManager manager;
  FakeUploader uploader;
  manager.set_diagnostics(&diagnostics);
  manager.set_upload_enabled(true);
  manager.configure_retry(1, 10, 50);
  manager.start(1, 2, 3);

  const std::array<uint8_t, 1> byte{0x5A};
  manager.record(CaptureInitiator::WIFI_MODULE, CaptureRole::REQUEST, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 100, 0, 1);
  manager.loop(uploader, 0);
  uploader.finish(HttpBatchResult::SUCCEEDED, 204);
  manager.loop(uploader, 1);
  TEST_ASSERT_EQUAL_UINT64(1, diagnostics.upload_succeeded);

  manager.record(CaptureInitiator::WIFI_MODULE, CaptureRole::REQUEST, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 200, 0, 2);
  manager.loop(uploader, 2);
  TEST_ASSERT_EQUAL_INT(2, uploader.submit_count_);
  uploader.finish(HttpBatchResult::RETRYABLE, 0);
  manager.loop(uploader, 3);

  manager.loop(uploader, 52);
  TEST_ASSERT_EQUAL_INT(2, uploader.submit_count_);
  manager.loop(uploader, 53);
  TEST_ASSERT_EQUAL_INT(3, uploader.submit_count_);
  TEST_ASSERT_EQUAL_UINT64(2, uploader.submitted_.first_sequence);

  uploader.finish(HttpBatchResult::SUCCEEDED, 204);
  manager.loop(uploader, 54);
  TEST_ASSERT_EQUAL_UINT64(2, diagnostics.upload_succeeded);
}

void test_capture_manager_slow_probes_after_3xx_4xx_and_recovers() {
  Diagnostics diagnostics;
  CaptureManager manager;
  FakeUploader uploader;
  manager.set_diagnostics(&diagnostics);
  manager.set_upload_enabled(true);
  manager.configure_retry(2, 10, 100);
  manager.start(7, 8, 9);

  const std::array<uint8_t, 1> byte{0xFF};
  manager.record(CaptureInitiator::WIFI_MODULE, CaptureRole::RESPONSE, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 10, 0, 1);
  manager.loop(uploader, 0);
  uploader.finish(HttpBatchResult::SLOW_RETRY, 401);
  manager.loop(uploader, 1);

  TEST_ASSERT_EQUAL_UINT64(1, diagnostics.upload_failed);
  TEST_ASSERT_EQUAL_UINT64(1, diagnostics.upload_retries);
  manager.record(CaptureInitiator::AIR_CONDITIONER, CaptureRole::REQUEST, CaptureOrigin::RELAY,
                 {byte.data(), byte.size()}, 20, 0, 2);
  TEST_ASSERT_EQUAL_UINT32(1, manager.queue_size());

  manager.loop(uploader, 100);
  TEST_ASSERT_EQUAL_INT(1, uploader.submit_count_);
  manager.loop(uploader, 101);
  TEST_ASSERT_EQUAL_INT(2, uploader.submit_count_);
  TEST_ASSERT_EQUAL_UINT64(1, uploader.submitted_.first_sequence);

  uploader.finish(HttpBatchResult::SLOW_RETRY, 404);
  manager.loop(uploader, 102);
  manager.loop(uploader, 202);
  TEST_ASSERT_EQUAL_INT(3, uploader.submit_count_);

  uploader.finish(HttpBatchResult::SUCCEEDED, 204);
  manager.loop(uploader, 203);
  TEST_ASSERT_EQUAL_INT(4, uploader.submit_count_);
  TEST_ASSERT_EQUAL_UINT64(2, uploader.submitted_.first_sequence);

  uploader.finish(HttpBatchResult::SUCCEEDED, 204);
  manager.loop(uploader, 204);
  TEST_ASSERT_EQUAL_UINT64(2, diagnostics.upload_succeeded);
  TEST_ASSERT_EQUAL_UINT64(2, diagnostics.upload_failed);
  TEST_ASSERT_EQUAL_UINT64(2, diagnostics.upload_retries);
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

void test_capture_log_assembler_combines_uart_chunks_into_one_frame() {
  const uint8_t payload[] = {0x4D, 0x01};
  HaierFrameCodec codec;
  WireBuffer wire;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.encode(0x01, {payload, sizeof(payload)}, true, wire)));

  CaptureLogAssembler assembler;
  CaptureRecord first;
  first.sequence = 10;
  first.exchange_sequence = 4;
  first.initiator = CaptureInitiator::WIFI_MODULE;
  first.role = CaptureRole::REQUEST;
  CaptureRecord second = first;
  second.sequence = 11;

  size_t event_count = 0;
  CaptureLogEvent completed;
  for (size_t index = 0; index < wire.size; index++) {
    const CaptureRecord &metadata = index < 8 ? first : second;
    const auto event = assembler.push_byte(metadata, wire.bytes[index], static_cast<uint32_t>(index));
    if (event.event != FrameAssembler::Event::NONE) {
      event_count++;
      completed = event;
    }
  }

  TEST_ASSERT_EQUAL_UINT32(1, event_count);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameAssembler::Event::FRAME), static_cast<int>(completed.event));
  TEST_ASSERT_EQUAL_UINT16(wire.size, completed.wire.size);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(wire.bytes.data(), completed.wire.bytes.data(), wire.size);
  TEST_ASSERT_EQUAL_UINT64(10, completed.metadata.sequence);
  TEST_ASSERT_EQUAL_UINT32(4, completed.metadata.exchange_sequence);
}

void test_capture_log_assembler_flushes_incomplete_data_after_timeout() {
  CaptureLogAssembler assembler;
  assembler.set_timeouts(5, 100);
  CaptureRecord metadata;
  metadata.sequence = 3;
  metadata.exchange_sequence = 2;

  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameAssembler::Event::NONE),
                        static_cast<int>(assembler.push_byte(metadata, 0xFF, 1).event));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameAssembler::Event::NONE),
                        static_cast<int>(assembler.push_byte(metadata, 0x00, 2).event));
  const auto event = assembler.poll(8);

  TEST_ASSERT_EQUAL_INT(static_cast<int>(FrameAssembler::Event::RAW_TIMEOUT), static_cast<int>(event.event));
  TEST_ASSERT_EQUAL_UINT16(2, event.wire.size);
  TEST_ASSERT_EQUAL_HEX8(0xFF, event.wire.bytes[0]);
  TEST_ASSERT_EQUAL_HEX8(0x00, event.wire.bytes[1]);
}

void test_capture_log_direction_distinguishes_relay_and_proxy_transactions() {
  TEST_ASSERT_EQUAL_STRING("wifi>ac",
                           capture_log_direction_name(Direction::WIFI_TO_AC, CaptureOrigin::RELAY));
  TEST_ASSERT_EQUAL_STRING("ac>wifi",
                           capture_log_direction_name(Direction::AC_TO_WIFI, CaptureOrigin::FILTER_MODIFIED));
  TEST_ASSERT_EQUAL_STRING("proxy>ac",
                           capture_log_direction_name(Direction::WIFI_TO_AC, CaptureOrigin::HOME_ASSISTANT));
  TEST_ASSERT_EQUAL_STRING("ac>proxy",
                           capture_log_direction_name(Direction::AC_TO_WIFI, CaptureOrigin::HOME_ASSISTANT));
  TEST_ASSERT_EQUAL_STRING("proxy>ac",
                           capture_log_direction_name(Direction::WIFI_TO_AC, CaptureOrigin::POLL));
  TEST_ASSERT_EQUAL_STRING("ac>proxy",
                           capture_log_direction_name(Direction::AC_TO_WIFI, CaptureOrigin::POLL));
}

void test_capture_log_full_and_compact_formats() {
  const uint8_t payload[] = {0x4D, 0x01};
  HaierFrameCodec codec;
  CaptureLogEvent event;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.encode(0x01, {payload, sizeof(payload)}, true, event.wire)));
  event.event = FrameAssembler::Event::FRAME;
  event.metadata.sequence = 123;
  event.metadata.exchange_sequence = 10;
  event.metadata.transaction_sequence = 7;
  event.metadata.initiator = CaptureInitiator::WIFI_MODULE;
  event.metadata.role = CaptureRole::REQUEST;
  event.metadata.origin = CaptureOrigin::RELAY;

  char full[1024];
  format_capture_log_event(event, CaptureLogMode::FULL, full, sizeof(full));
  TEST_ASSERT_NOT_NULL(std::strstr(
      full, "seq=123 ex=10 tx=7 req wifi>ac frame type=0x01 cmd=0x4D01 len="));
  TEST_ASSERT_NOT_NULL(std::strstr(full, " plen=2 payload=4D01 data="));

  char compact[128];
  char expected[128];
  format_capture_log_event(event, CaptureLogMode::COMPACT, compact, sizeof(compact));
  std::snprintf(expected, sizeof(expected), "ex=10 wifi>ac frame len=%u type=0x01 payload=4D01",
                static_cast<unsigned int>(event.wire.size));
  TEST_ASSERT_EQUAL_STRING(expected, compact);

  CaptureLogEvent empty_event = event;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(DecodeResult::VALID),
                        static_cast<int>(codec.encode(0x73, {nullptr, 0}, true, empty_event.wire)));
  format_capture_log_event(empty_event, CaptureLogMode::COMPACT, compact, sizeof(compact));
  std::snprintf(expected, sizeof(expected), "ex=10 wifi>ac frame len=%u type=0x73",
                static_cast<unsigned int>(empty_event.wire.size));
  TEST_ASSERT_EQUAL_STRING(expected, compact);
}

}  // namespace

void run_capture_manager_tests() {
  RUN_TEST(test_capture_manager_retries_identical_batch_then_releases_it);
  RUN_TEST(test_capture_manager_keeps_probing_after_retry_limit_and_recovers);
  RUN_TEST(test_capture_manager_recovers_when_server_goes_offline_after_success);
  RUN_TEST(test_capture_manager_slow_probes_after_3xx_4xx_and_recovers);
  RUN_TEST(test_capture_manager_always_records_and_splits_large_transmission);
  RUN_TEST(test_capture_manager_honors_configured_batch_size);
  RUN_TEST(test_log_only_capture_does_not_fill_upload_queue);
  RUN_TEST(test_capture_log_assembler_combines_uart_chunks_into_one_frame);
  RUN_TEST(test_capture_log_assembler_flushes_incomplete_data_after_timeout);
  RUN_TEST(test_capture_log_direction_distinguishes_relay_and_proxy_transactions);
  RUN_TEST(test_capture_log_full_and_compact_formats);
}
