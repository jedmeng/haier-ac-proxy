#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"

#include "capture_manager.h"
#include "capture_exchange.h"
#include "adapter_registry.h"
#include "diagnostics.h"
#include "hon_adapter.h"
#include "hon_poll_scheduler.h"
#include "http_capture_uploader.h"
#include "interceptor.h"
#include "smartair2_adapter.h"
#include "transaction_queue.h"

namespace esphome::uart_proxy {

enum class DiagnosticMetric : uint8_t {
  QUEUE_DEPTH,
  QUEUE_HIGH_WATER,
  WIFI_RX_BYTES,
  WIFI_TX_BYTES,
  AC_RX_BYTES,
  AC_TX_BYTES,
  VALID_FRAMES,
  FRAME_ERRORS,
  FIFO_OVERFLOWS,
  FILTER_PASSES,
  FILTER_DROPS,
  FILTER_MODIFICATIONS,
  HA_SUCCESSES,
  HA_TIMEOUTS,
  HA_BUSY,
  CAPTURE_RECORDS,
  CAPTURE_BYTES,
  CAPTURE_QUEUE_DEPTH,
  CAPTURE_DROPPED_RECORDS,
  CAPTURE_BATCHES_SUCCEEDED,
  CAPTURE_UPLOAD_RETRIES,
};

enum class DiagnosticText : uint8_t {
  PROXY_STATE,
  ACTIVE_ORIGIN,
  PROTOCOL_ADAPTER,
  CLIMATE_READINESS,
  LAST_ERROR,
  LAST_RESET_REASON,
  CAPTURE_SESSION,
  CAPTURE_UPLOAD_STATE,
};

/**
 * 双 UART 代理总状态机。
 *
 * 该类运行在 ESPHome 主循环中，拥有 UART 读取、组帧、过滤、事务仲裁和响应路由的唯一
 * 决策权。网络抓包是旁路消费者，不允许反向控制业务路径。
 */
class UartProxy : public Component {
 public:
  UartProxy();
  void set_ac_uart(uart::UARTComponent *uart) { ac_uart_.set_uart_parent(uart); }
  void set_wifi_uart(uart::UARTComponent *uart) { wifi_uart_.set_uart_parent(uart); }
  void set_protocol(AdapterKey key);
  bool register_protocol_adapter(ProtocolAdapter *adapter) { return adapter_registry_.add(adapter); }
  bool use_protocol_adapter(const char *key_name);
  void set_protocol_adapter(ProtocolAdapter *adapter) { adapter_ = adapter; }
  void set_queue_capacity(uint8_t capacity) { queue_capacity_ = capacity; }
  void set_wifi_reserved_slots(uint8_t slots) { wifi_reserved_slots_ = slots; }
  void set_inter_byte_timeout(uint32_t value) { inter_byte_timeout_ms_ = value; }
  void set_frame_timeout(uint32_t value) { frame_timeout_ms_ = value; }
  void set_response_timeout(uint32_t value) { response_timeout_ms_ = value; }
  void set_passthrough_guard_time(uint32_t value) { passthrough_guard_ms_ = value; }
  void set_diagnostic_update_interval(uint32_t value) { diagnostic_update_interval_ms_ = value; }
  void set_hon_polling_enabled(bool enabled) { hon_poll_scheduler_.set_enabled(enabled); }
  void set_hon_poll_interval(HonPollKind kind, uint32_t value) {
    hon_poll_scheduler_.set_interval(kind, value);
  }
  void set_capture_enabled(bool enabled) { capture_enabled_ = enabled; }
  void set_capture_log_enabled(bool enabled) {
    capture_log_enabled_ = enabled;
    capture_manager_.set_log_enabled(enabled);
  }
  void set_capture_log_mode(CaptureLogMode mode) {
    capture_log_mode_ = mode;
    capture_manager_.set_log_mode(mode);
  }
  void set_capture_upload_enabled(bool enabled) {
    capture_upload_enabled_ = enabled;
    capture_manager_.set_upload_enabled(enabled);
  }
  void set_capture_batch_records(uint8_t records) { capture_manager_.set_batch_records(records); }
  void set_capture_session_label(const std::string &label) { capture_manager_.set_session_label(label); }
  void set_capture_retry(uint8_t max_attempts, uint32_t initial_ms, uint32_t max_ms) {
    capture_manager_.configure_retry(max_attempts, initial_ms, max_ms);
  }
  void set_capture_url(const std::string &url) { capture_uploader_.set_url(url); }
  void set_capture_verify_ssl(bool value) { capture_uploader_.set_verify_ssl(value); }
  void set_capture_connect_timeout(uint32_t value) { capture_uploader_.set_connect_timeout(value); }
  void set_capture_request_timeout(uint32_t value) { capture_uploader_.set_request_timeout(value); }
  bool add_capture_header(const std::string &name, const std::string &value) {
    return capture_uploader_.add_header(name, value);
  }
  bool add_filter(const InterceptorRule &rule) { return interceptor_.add_rule(rule); }
  void begin_filter(uint16_t id, uint16_t priority, uint8_t order, bool enabled, int frame_type,
                    int subcommand, FilterAction action);
  void set_filter_payload_match(uint16_t offset, const std::vector<uint8_t> &value,
                                const std::vector<uint8_t> &mask);
  void add_filter_write(uint16_t offset, const std::vector<uint8_t> &value,
                        const std::vector<uint8_t> &mask);
  void commit_filter();

  AdmissionResult submit_climate_command(const ClimateCommand &command);
  AdmissionResult submit_hon_feature_command(const HonFeatureCommand &command);
  ClimateStateSnapshot climate_state() const {
    return adapter_ == nullptr ? ClimateStateSnapshot{} : adapter_->climate_state();
  }
  bool is_hon() const { return adapter_ == &hon_adapter_; }
  float hon_numeric_value(HonNumericMetric metric) const {
    return is_hon() ? hon_adapter_.numeric_value(metric) : NAN;
  }
  std::string hon_text_value(HonTextMetric metric) const {
    return is_hon() ? hon_adapter_.text_value(metric) : "不可用";
  }
  bool hon_binary_value(HonBinaryMetric metric, bool &value) const {
    return is_hon() && hon_adapter_.binary_value(metric, value);
  }
  bool hon_switch_value(HonSwitchFeature feature, bool &value) const {
    return is_hon() && hon_adapter_.switch_value(feature, value);
  }
  bool hon_select_value(HonSelectFeature feature, uint8_t &value) const {
    return is_hon() && hon_adapter_.select_value(feature, value);
  }
  const Diagnostics &diagnostics() const { return diagnostics_; }
  size_t transaction_queue_size() const { return queue_.size(); }
  size_t capture_queue_size() const { return capture_manager_.queue_size(); }
  const char *protocol_name() const { return adapter_ == nullptr ? "none" : adapter_->key_name(); }
  const char *proxy_state() const;
  const char *active_origin() const;
  const char *capture_upload_state() const;
  float diagnostic_value(DiagnosticMetric metric) const;
  std::string diagnostic_text(DiagnosticText text) const;
  uint32_t diagnostic_update_interval() const { return diagnostic_update_interval_ms_; }

  void setup() override;
  void loop() override;
  void on_shutdown() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::HARDWARE; }

 protected:
  // 两侧 UART 每轮都有固定读取预算，避免持续高流量的一侧饿死另一侧。
  void process_wifi_input_(uint32_t now_ms);
  void process_ac_input_(uint32_t now_ms);

  // unit 是 FrameAssembler 产出的完整候选帧，或超时/溢出后必须保守透传的原始块。
  void process_wifi_unit_(const WireBuffer &wire, bool timed_out, uint32_t now_ms);
  void process_ac_unit_(const WireBuffer &wire, bool already_forwarded, uint32_t now_ms);

  // 事务派发和超时推进始终在主循环内串行执行，不需要锁。
  void dispatch_next_(uint32_t now_ms);
  void check_active_timeout_(uint32_t now_ms);
  void schedule_hon_poll_(uint32_t now_ms);
  void complete_active_(TransactionResult result);
  void write_ac_(ByteSpan data, CaptureOrigin origin, uint32_t transaction_sequence = 0);
  void write_wifi_(ByteSpan data, CaptureOrigin origin, uint32_t transaction_sequence = 0);
  void capture_transmission_(Direction direction, ByteSpan data, CaptureOrigin origin,
                             uint32_t transaction_sequence);
  uint64_t monotonic_us_() const;

  // 硬件端口。UARTDevice 只引用 ESPHome uart: 组件，不拥有底层驱动。
  uart::UARTDevice ac_uart_{};
  uart::UARTDevice wifi_uart_{};

  // 内建协议对象在整个 UartProxy 生命周期内存在，注册表中的指针因此始终有效。
  HonAdapter hon_adapter_{};
  Smartair2Adapter smartair2_adapter_{};
  AdapterRegistry adapter_registry_{};
  ProtocolAdapter *adapter_{nullptr};

  // 业务热路径的固定容量组件。
  Interceptor interceptor_{};
  TransactionQueue queue_{};
  Transaction active_{};
  bool has_active_{false};
  FrameAssembler wifi_assembler_{};
  FrameAssembler ac_assembler_{};
  CaptureManager capture_manager_{};
  CaptureExchangeTracker capture_exchange_{};
  HttpCaptureUploader capture_uploader_{};
  Diagnostics diagnostics_{};
  HonPollScheduler hon_poll_scheduler_{};

  // 以下字段由 YAML codegen 在 setup() 前注入。
  uint8_t queue_capacity_{8};
  uint8_t wifi_reserved_slots_{2};
  uint32_t inter_byte_timeout_ms_{20};
  uint32_t frame_timeout_ms_{500};
  uint32_t response_timeout_ms_{500};
  uint32_t passthrough_guard_ms_{250};
  uint32_t diagnostic_update_interval_ms_{1000};
  bool capture_enabled_{false};
  bool capture_log_enabled_{false};
  CaptureLogMode capture_log_mode_{CaptureLogMode::FULL};
  bool capture_upload_enabled_{false};

  // Python codegen 通过 begin/set/commit 三步构造一条规则，避免暴露复杂 C++ 初始化表达式。
  InterceptorRule pending_filter_{};
  bool pending_filter_active_{false};
};

}  // namespace esphome::uart_proxy
