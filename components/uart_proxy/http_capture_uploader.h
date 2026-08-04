#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>

#include "capture_uploader.h"

#ifdef USE_ESP32
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

namespace esphome::uart_proxy {

// CaptureUploader 的 ESP32 HTTP(S) 实现。公共方法由主循环调用，task_loop_ 仅在网络任务运行。
class HttpCaptureUploader final : public CaptureUploader {
 public:
  static constexpr size_t MAX_HEADERS = 8;

  void set_url(const std::string &url) { url_ = url; }
  bool add_header(const std::string &name, const std::string &value);
  void set_verify_ssl(bool verify) { verify_ssl_ = verify; }
  void set_connect_timeout(uint32_t timeout_ms) { connect_timeout_ms_ = timeout_ms; }
  void set_request_timeout(uint32_t timeout_ms) { request_timeout_ms_ = timeout_ms; }
  bool start();

  bool ready() const override;
  bool submit(const UploadBatch &batch) override;
  void poll() override {}
  bool take_result(HttpBatchResult &result, int &http_status) override;
  void cancel() override;

 private:
  struct Header {
    std::string name;
    std::string value;
  };
  // 原子有限状态避免在主循环与 FreeRTOS worker 之间传递裸指针或使用阻塞锁。
  enum class State : uint8_t { STOPPED, IDLE, RUNNING, RESULT_READY };

#ifdef USE_ESP32
  static void task_entry_(void *parameter);
  void task_loop_();
  TaskHandle_t task_handle_{nullptr};
#endif

  std::string url_{};
  std::array<Header, MAX_HEADERS> headers_{};
  size_t header_count_{0};
  bool verify_ssl_{true};
  uint32_t connect_timeout_ms_{3000};
  uint32_t request_timeout_ms_{5000};
  // serializer_ 同时充当待发送请求体；RUNNING 期间主循环不会修改它。
  CaptureJsonSerializer serializer_{};
  std::atomic<State> state_{State::STOPPED};
  std::atomic<int> result_status_{0};
  std::atomic<HttpBatchResult> result_{HttpBatchResult::RETRYABLE};
};

}  // namespace esphome::uart_proxy
