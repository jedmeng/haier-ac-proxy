#pragma once

#include <cstdint>

namespace esphome::uart_proxy {

struct Diagnostics {
  uint64_t wifi_rx_bytes{0};
  uint64_t wifi_tx_bytes{0};
  uint64_t air_rx_bytes{0};
  uint64_t air_tx_bytes{0};
  uint64_t valid_frames{0};
  uint64_t frame_errors{0};
  uint64_t frame_timeouts{0};
  uint64_t frame_overflows{0};
  uint64_t wifi_queue_overflows{0};
  uint64_t raw_queue_overflows{0};
  uint64_t filter_passes{0};
  uint64_t filter_drops{0};
  uint64_t filter_modifications{0};
  uint64_t filter_errors{0};
  uint64_t ha_successes{0};
  uint64_t ha_timeouts{0};
  uint64_t ha_busy{0};
  uint64_t ha_not_ready{0};
  uint64_t ambiguous_responses{0};
  uint64_t unmatched_responses{0};
  uint64_t captured_records{0};
  uint64_t captured_bytes{0};
  uint64_t capture_dropped_records{0};
  uint64_t upload_succeeded{0};
  uint64_t upload_retries{0};
  uint64_t upload_failed{0};
  uint16_t transaction_queue_high_water{0};
  uint16_t capture_queue_high_water{0};
  int32_t last_http_status{0};
  uint16_t last_error_code{0};
};

}  // namespace esphome::uart_proxy
