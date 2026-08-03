#include <array>

#include <unity.h>

#include "support/proxy_harness.h"

using test_support::ProxyHarness;

namespace {

std::array<uint8_t, 1024> test_stream() {
  std::array<uint8_t, 1024> result{};
  for (size_t i = 0; i < result.size(); i++)
    result[i] = static_cast<uint8_t>((i * 73U) & 0xFFU);
  result[3] = 0;
  result[4] = 0xFF;
  return result;
}

void run_stream(ProxyHarness &proxy, const std::array<uint8_t, 1024> &stream) {
  for (uint8_t value : stream)
    TEST_ASSERT_TRUE(proxy.wifi().inject(value));
  while (proxy.wifi().rx_size() != 0)
    proxy.loop(17);
}

void test_transparent_relay_preserves_fragmented_binary_stream() {
  ProxyHarness proxy;
  const auto stream = test_stream();
  run_stream(proxy, stream);
  TEST_ASSERT_EQUAL_UINT32(stream.size(), proxy.air().tx_size());
  for (size_t i = 0; i < stream.size(); i++)
    TEST_ASSERT_EQUAL_HEX8(stream[i], proxy.air().tx_at(i));
}

void test_capture_on_and_off_have_identical_relay_output() {
  const auto stream = test_stream();
  ProxyHarness without_capture;
  run_stream(without_capture, stream);
  ProxyHarness with_capture;
  with_capture.set_capture(true);
  run_stream(with_capture, stream);
  TEST_ASSERT_EQUAL_UINT32(stream.size(), with_capture.wifi_capture_size());
  TEST_ASSERT_EQUAL_UINT32(without_capture.air().tx_size(), with_capture.air().tx_size());
  for (size_t i = 0; i < stream.size(); i++)
    TEST_ASSERT_EQUAL_HEX8(without_capture.air().tx_at(i), with_capture.air().tx_at(i));
}

void test_bidirectional_relay_and_reset_recover() {
  ProxyHarness proxy;
  const std::array<uint8_t, 5> response{0xFF, 0xFF, 0x00, 0x55, 0x10};
  for (uint8_t value : response)
    TEST_ASSERT_TRUE(proxy.air().inject(value));
  proxy.loop();
  TEST_ASSERT_EQUAL_UINT32(response.size(), proxy.wifi().tx_size());
  proxy.reset();
  TEST_ASSERT_EQUAL_UINT32(0, proxy.wifi().tx_size());
  TEST_ASSERT_TRUE(proxy.air().inject(0x42));
  proxy.loop();
  TEST_ASSERT_EQUAL_HEX8(0x42, proxy.wifi().tx_at(0));
}

}  // namespace

void run_uart_proxy_tests() {
  RUN_TEST(test_transparent_relay_preserves_fragmented_binary_stream);
  RUN_TEST(test_capture_on_and_off_have_identical_relay_output);
  RUN_TEST(test_bidirectional_relay_and_reset_recover);
}
