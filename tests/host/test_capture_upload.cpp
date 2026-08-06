#include <cstring>

#include <unity.h>

#include "capture_uploader.h"

using namespace esphome::uart_proxy;

namespace {

void test_capture_json_contains_contract_fields() {
  UploadBatch batch;
  batch.session.device_id = 1;
  batch.session.boot_id = 2;
  batch.session.session_id = 3;
  std::strcpy(batch.session.label.data(), "first-capture");
  batch.count = 1;
  batch.first_sequence = 4;
  batch.last_sequence = 4;
  batch.records[0].sequence = 4;
  batch.records[0].initiator = CaptureInitiator::WIFI_MODULE;
  batch.records[0].role = CaptureRole::REQUEST;
  batch.records[0].origin = CaptureOrigin::HOME_ASSISTANT;
  batch.records[0].exchange_sequence = 7;
  batch.records[0].size = 2;
  batch.records[0].data[0] = 0xFF;
  batch.records[0].data[1] = 0x00;

  CaptureJsonSerializer serializer;
  TEST_ASSERT_TRUE(serializer.serialize(batch));
  TEST_ASSERT_NOT_NULL(std::strstr(serializer.data(), "\"schema_version\":2"));
  TEST_ASSERT_NOT_NULL(std::strstr(serializer.data(), "\"session_label\":\"first-capture\""));
  TEST_ASSERT_NOT_NULL(std::strstr(serializer.data(), "\"initiator\":\"wifi_module\""));
  TEST_ASSERT_NOT_NULL(std::strstr(serializer.data(), "\"role\":\"request\""));
  TEST_ASSERT_NOT_NULL(std::strstr(serializer.data(), "\"direction\":\"wifi_to_ac\""));
  TEST_ASSERT_NOT_NULL(std::strstr(serializer.data(), "\"exchange_sequence\":7"));
  TEST_ASSERT_NOT_NULL(std::strstr(serializer.data(), "\"data_base64\":\"/wA=\""));
  TEST_ASSERT_NOT_NULL(std::strstr(serializer.data(), "\"payload_sha256\":\""));
  TEST_ASSERT_EQUAL_UINT32(64, std::strlen(serializer.digest_hex()));
}

void test_http_status_policy() {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(HttpBatchResult::SUCCEEDED),
                        static_cast<int>(CaptureJsonSerializer::classify_http_result(204, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(HttpBatchResult::RETRYABLE),
                        static_cast<int>(CaptureJsonSerializer::classify_http_result(429, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(HttpBatchResult::RETRYABLE),
                        static_cast<int>(CaptureJsonSerializer::classify_http_result(0, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(HttpBatchResult::SLOW_RETRY),
                        static_cast<int>(CaptureJsonSerializer::classify_http_result(401, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(HttpBatchResult::SLOW_RETRY),
                        static_cast<int>(CaptureJsonSerializer::classify_http_result(302, false)));
}

void test_poll_capture_origin_has_distinct_contract_value() {
  TEST_ASSERT_EQUAL_STRING("proxy_poll", capture_origin_name(CaptureOrigin::POLL));
}

}  // namespace

void run_capture_upload_tests() {
  RUN_TEST(test_capture_json_contains_contract_fields);
  RUN_TEST(test_http_status_policy);
  RUN_TEST(test_poll_capture_origin_has_distinct_contract_value);
}
