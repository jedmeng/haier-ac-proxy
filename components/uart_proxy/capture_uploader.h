#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "capture_record.h"

namespace esphome::uart_proxy {

enum class HttpBatchResult : uint8_t { SUCCEEDED, RETRYABLE, PERMANENT_FAILURE };

class CaptureJsonSerializer {
 public:
  bool serialize(const UploadBatch &batch);
  const char *data() const { return buffer_.data(); }
  size_t size() const { return size_; }
  const char *digest_hex() const { return digest_hex_.data(); }

  static HttpBatchResult classify_http_result(int status_code, bool transport_error);

 private:
  bool append_(const char *text);
  bool append_format_(const char *format, ...);
  bool append_json_string_(const char *text);
  bool append_base64_(const uint8_t *data, size_t size);
  void compute_digest_();

  std::array<char, CAPTURE_JSON_CAPACITY> buffer_{};
  std::array<char, 65> digest_hex_{};
  size_t size_{0};
};

class CaptureUploader {
 public:
  virtual ~CaptureUploader() = default;
  virtual bool ready() const = 0;
  virtual bool submit(const UploadBatch &batch) = 0;
  virtual void poll() = 0;
  virtual bool take_result(HttpBatchResult &result, int &http_status) = 0;
  virtual void cancel() = 0;
};

const char *capture_initiator_name(CaptureInitiator initiator);
const char *capture_role_name(CaptureRole role);
const char *capture_direction_name(CaptureInitiator initiator, CaptureRole role);
const char *capture_origin_name(CaptureOrigin origin);

}  // namespace esphome::uart_proxy
