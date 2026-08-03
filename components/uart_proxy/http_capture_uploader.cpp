#include "http_capture_uploader.h"

#ifdef USE_ESP32
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#endif

namespace esphome::uart_proxy {

bool HttpCaptureUploader::add_header(const std::string &name, const std::string &value) {
  if (header_count_ >= headers_.size())
    return false;
  headers_[header_count_++] = {name, value};
  return true;
}

bool HttpCaptureUploader::start() {
#ifdef USE_ESP32
  if (state_.load() != State::STOPPED)
    return true;
  state_.store(State::IDLE);
  // 网络任务优先级为 1，避免 DNS/TLS/HTTP 抢占 UART 主循环；8 KiB 栈容纳 TLS 客户端调用。
  if (xTaskCreate(&HttpCaptureUploader::task_entry_, "capture_http", 8192, this, 1, &task_handle_) != pdPASS) {
    task_handle_ = nullptr;
    state_.store(State::STOPPED);
    return false;
  }
  return true;
#else
  state_.store(State::IDLE);
  return true;
#endif
}

bool HttpCaptureUploader::ready() const {
  return state_.load() == State::IDLE;
}

bool HttpCaptureUploader::submit(const UploadBatch &batch) {
  // 在唤醒 worker 前完成固定缓冲序列化，RUNNING 状态期间 serializer_ 内容保持不变。
  if (state_.load() != State::IDLE || !serializer_.serialize(batch))
    return false;
  state_.store(State::RUNNING);
#ifdef USE_ESP32
  xTaskNotifyGive(task_handle_);
#else
  result_status_.store(204);
  result_.store(HttpBatchResult::SUCCEEDED);
  state_.store(State::RESULT_READY);
#endif
  return true;
}

bool HttpCaptureUploader::take_result(HttpBatchResult &result, int &http_status) {
  // 主循环读取结果后把状态恢复为 IDLE，下一批才允许提交。
  if (state_.load() != State::RESULT_READY)
    return false;
  result = result_.load();
  http_status = result_status_.load();
  state_.store(State::IDLE);
  return true;
}

void HttpCaptureUploader::cancel() {
#ifdef USE_ESP32
  if (task_handle_ != nullptr) {
    vTaskDelete(task_handle_);
    task_handle_ = nullptr;
  }
#endif
  state_.store(State::STOPPED);
}

#ifdef USE_ESP32

void HttpCaptureUploader::task_entry_(void *parameter) {
  static_cast<HttpCaptureUploader *>(parameter)->task_loop_();
}

void HttpCaptureUploader::task_loop_() {
  while (true) {
    // 任务无请求时完全阻塞在通知上，不轮询占用 CPU。
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (state_.load() != State::RUNNING)
      continue;

    esp_http_client_config_t config{};
    config.url = url_.c_str();
    config.timeout_ms = static_cast<int>(connect_timeout_ms_);
    config.disable_auto_redirect = true;
    config.keep_alive_enable = false;
    if (verify_ssl_) {
      // 使用 ESP-IDF 系统 CA bundle；关闭校验仅用于受控调试环境。
      config.crt_bundle_attach = esp_crt_bundle_attach;
    } else {
      config.skip_cert_common_name_check = true;
    }

    int status = 0;
    bool transport_error = true;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client != nullptr) {
      esp_http_client_set_method(client, HTTP_METHOD_POST);
      esp_http_client_set_header(client, "Content-Type", "application/json");
      for (size_t i = 0; i < header_count_; i++)
        esp_http_client_set_header(client, headers_[i].name.c_str(), headers_[i].value.c_str());

      // TCP/TLS 建连使用 connect timeout；连接完成后切换为请求写入和响应头读取 timeout。
      esp_err_t error = esp_http_client_open(client, static_cast<int>(serializer_.size()));
      if (error == ESP_OK)
        error = esp_http_client_set_timeout_ms(client, static_cast<int>(request_timeout_ms_));

      size_t written = 0;
      while (error == ESP_OK && written < serializer_.size()) {
        const int count = esp_http_client_write(
            client, serializer_.data() + written, static_cast<int>(serializer_.size() - written));
        if (count <= 0) {
          error = ESP_ERR_HTTP_WRITE_DATA;
        } else {
          written += static_cast<size_t>(count);
        }
      }

      if (error == ESP_OK && esp_http_client_fetch_headers(client) < 0)
        error = ESP_ERR_HTTP_FETCH_HEADER;
      // 本项目不读取响应 body，避免服务端内容占用设备内存或影响 UART 行为。
      transport_error = error != ESP_OK;
      if (!transport_error)
        status = esp_http_client_get_status_code(client);
      esp_http_client_cleanup(client);
    }
    result_status_.store(status);
    // 原子状态是 worker 与 ESPHome 主循环之间唯一的同步接口。
    result_.store(CaptureJsonSerializer::classify_http_result(status, transport_error));
    state_.store(State::RESULT_READY);
  }
}

#endif

}  // namespace esphome::uart_proxy
