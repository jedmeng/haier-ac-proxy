#include <unity.h>

void run_core_primitive_tests();
void run_frame_codec_tests();
void run_capture_ring_tests();
void run_capture_upload_tests();
void run_capture_manager_tests();
void run_transaction_queue_tests();
void run_interceptor_tests();
void run_protocol_adapter_tests();
void run_hon_poll_scheduler_tests();
void run_uart_proxy_tests();

int main(int, char **) {
  UNITY_BEGIN();
  run_core_primitive_tests();
  run_frame_codec_tests();
  run_capture_ring_tests();
  run_capture_upload_tests();
  run_capture_manager_tests();
  run_transaction_queue_tests();
  run_interceptor_tests();
  run_protocol_adapter_tests();
  run_hon_poll_scheduler_tests();
  run_uart_proxy_tests();
  return UNITY_END();
}
