#include "uart_proxy.h"

#include <algorithm>
#include <cstdio>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#endif

namespace esphome::uart_proxy {

static const char *const TAG = "uart_proxy";

// 单轮最多从每侧读取 128 字节。限制预算不是 UART 帧长限制，而是为了让双向收发、
// 超时检查和 ESPHome 其他组件都能及时获得调度。
constexpr size_t UART_LOOP_BUDGET = 128;

UartProxy::UartProxy() {
  // 内建适配器采用成员对象，注册表只保存稳定指针，不需要 new/delete。
  adapter_registry_.add(&hon_adapter_);
  adapter_registry_.add(&smartair2_adapter_);
}

void UartProxy::set_protocol(AdapterKey key) {
  const char *key_name = adapter_key_name(key);
  adapter_ = key_name == nullptr ? nullptr : adapter_registry_.find(key_name);
}

bool UartProxy::use_protocol_adapter(const char *key_name) {
  ProtocolAdapter *adapter = adapter_registry_.find(key_name);
  if (adapter == nullptr)
    return false;
  adapter_ = adapter;
  return true;
}

void UartProxy::begin_filter(uint16_t id, uint16_t priority, uint8_t order, bool enabled, int frame_type,
                             int subcommand, FilterAction action) {
  // ESPHome codegen 分多条语句生成复杂规则，因此先清空临时规则，再逐字段填充。
  pending_filter_ = {};
  pending_filter_.id = id;
  pending_filter_.priority = priority;
  pending_filter_.declaration_order = order;
  pending_filter_.enabled = enabled;
  pending_filter_.action = action;
  if (frame_type >= 0) {
    pending_filter_.has_frame_type = true;
    pending_filter_.frame_type = static_cast<uint8_t>(frame_type);
  }
  if (subcommand >= 0) {
    pending_filter_.has_subcommand = true;
    pending_filter_.subcommand = static_cast<uint16_t>(subcommand);
  }
  pending_filter_active_ = true;
}

void UartProxy::set_filter_payload_match(uint16_t offset, const std::vector<uint8_t> &value,
                                         const std::vector<uint8_t> &mask) {
  if (!pending_filter_active_ || value.empty() || value.size() > MAX_RULE_MATCH_BYTES || value.size() != mask.size())
    return;
  auto &match = pending_filter_.payload_match;
  match.offset = offset;
  match.size = static_cast<uint8_t>(value.size());
  std::copy(value.begin(), value.end(), match.value.begin());
  std::copy(mask.begin(), mask.end(), match.mask.begin());
  pending_filter_.has_payload_match = true;
}

void UartProxy::add_filter_write(uint16_t offset, const std::vector<uint8_t> &value,
                                 const std::vector<uint8_t> &mask) {
  if (!pending_filter_active_ || pending_filter_.write_count >= MAX_RULE_WRITES || value.empty() ||
      value.size() > MAX_RULE_MATCH_BYTES || value.size() != mask.size())
    return;
  auto &write = pending_filter_.writes[pending_filter_.write_count++];
  write.offset = offset;
  write.size = static_cast<uint8_t>(value.size());
  std::copy(value.begin(), value.end(), write.value.begin());
  std::copy(mask.begin(), mask.end(), write.mask.begin());
}

void UartProxy::commit_filter() {
  // add_rule() 会按优先级插入固定数组；失败通常意味着规则数量超过编译期上限。
  if (pending_filter_active_ && !interceptor_.add_rule(pending_filter_))
    diagnostics_.filter_errors++;
  pending_filter_active_ = false;
}

void UartProxy::setup() {
  // setup() 之后这些状态机的容量和超时保持不变，运行路径只推进状态、不重新配置。
  queue_.configure(queue_capacity_, wifi_reserved_slots_);
  wifi_assembler_.set_inter_byte_timeout(inter_byte_timeout_ms_);
  wifi_assembler_.set_frame_timeout(frame_timeout_ms_);
  ac_assembler_.set_inter_byte_timeout(inter_byte_timeout_ms_);
  ac_assembler_.set_frame_timeout(frame_timeout_ms_);
  capture_manager_.set_diagnostics(&diagnostics_);
  capture_manager_.set_log_frame_timeouts(inter_byte_timeout_ms_, frame_timeout_ms_);
  hon_poll_scheduler_.start(millis());

  if (capture_enabled_) {
    capture_exchange_.reset();
    // host 测试使用确定性后备标识；ESP32 上使用 MAC 和硬件随机数区分设备、启动和会话。
    uint64_t device_id = 0x4850524F58590001ULL;
    uint64_t boot_id = monotonic_us_();
    uint64_t session_id = boot_id ^ 0xA5A55A5AF00D1234ULL;
#ifdef USE_ESP32
    uint8_t mac[6]{};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
      device_id = 0;
      for (uint8_t value : mac)
        device_id = (device_id << 8U) | value;
    }
    boot_id = (static_cast<uint64_t>(esp_random()) << 32U) | esp_random();
    session_id = (static_cast<uint64_t>(esp_random()) << 32U) | esp_random();
#endif
    capture_manager_.start(device_id, boot_id, session_id);
    // worker 启动失败只关闭上报能力，不阻止 UART 代理 setup 完成。
    if (capture_upload_enabled_ && !capture_uploader_.start())
      ESP_LOGE(TAG, "Failed to start capture HTTP worker");
  }
}

void UartProxy::loop() {
  const uint32_t now_ms = millis();

  // 先排空当前可用 UART 数据，再处理边界超时和事务派发，减少接收缓冲溢出的概率。
  process_wifi_input_(now_ms);
  process_ac_input_(now_ms);

  if (adapter_ != nullptr) {
    // push() 之外仍需 poll()：最后一个字节之后可能再也没有新字节触发超时判断。
    auto wifi_timeout = wifi_assembler_.poll(now_ms);
    if (wifi_timeout.event == FrameAssembler::Event::RAW_TIMEOUT)
      process_wifi_unit_(wifi_timeout.wire, true, now_ms);
    auto ac_timeout = ac_assembler_.poll(now_ms);
    if (ac_timeout.event == FrameAssembler::Event::RAW_TIMEOUT)
      process_ac_unit_(ac_timeout.wire,
                       !has_active_ || (active_.origin != TransactionOrigin::HOME_ASSISTANT &&
                                        active_.origin != TransactionOrigin::POLL),
                       now_ms);
  }

  check_active_timeout_(now_ms);
  schedule_hon_poll_(now_ms);
  dispatch_next_(now_ms);

  // CaptureManager::loop() 不执行 TLS；它只与异步 uploader 交换批次和结果。
  if (capture_enabled_)
    // UART 处理期间可能跨过毫秒边界；重新取时，避免用早于刚记录字节的时间轮询日志组帧器。
    capture_manager_.loop(capture_uploader_, millis());
}

void UartProxy::on_shutdown() {
  capture_manager_.stop();
  capture_uploader_.cancel();
}

void UartProxy::process_wifi_input_(uint32_t now_ms) {
  // 栈上临时读取缓冲只活到函数结束；抓包和事务都会复制需要长期保存的数据。
  std::array<uint8_t, UART_LOOP_BUDGET> bytes{};
  size_t count = 0;
  while (count < bytes.size() && wifi_uart_.available() > 0 && wifi_uart_.read_byte(&bytes[count]))
    count++;
  if (count == 0)
    return;
  diagnostics_.wifi_rx_bytes += count;
  if (adapter_ == nullptr) {
    // 透明模式不等待帧边界，收到多少就立即写多少。
    write_ac_({bytes.data(), count}, CaptureOrigin::RELAY);
    return;
  }
  for (size_t i = 0; i < count; i++) {
    // 已知协议模式逐字节喂给固定组帧器；最终合法性由适配器再次验证。
    const auto result = wifi_assembler_.push(bytes[i], now_ms);
    if (result.event == FrameAssembler::Event::FRAME)
      process_wifi_unit_(result.wire, false, now_ms);
    else if (result.event == FrameAssembler::Event::RAW_TIMEOUT)
      process_wifi_unit_(result.wire, true, now_ms);
    else if (result.event == FrameAssembler::Event::BUFFER_OVERFLOW) {
      diagnostics_.frame_overflows++;
      process_wifi_unit_(result.wire, true, now_ms);
    }
  }
}

void UartProxy::process_ac_input_(uint32_t now_ms) {
  std::array<uint8_t, UART_LOOP_BUDGET> bytes{};
  size_t count = 0;
  while (count < bytes.size() && ac_uart_.available() > 0 && ac_uart_.read_byte(&bytes[count]))
    count++;
  if (count == 0)
    return;
  diagnostics_.ac_rx_bytes += count;

  if (adapter_ == nullptr) {
    write_wifi_({bytes.data(), count}, CaptureOrigin::RELAY);
    return;
  }

  // HA 和主动轮询事务需要暂存空调响应，避免把代理私有请求的响应发送给原 WiFi。
  // 原 WiFi/RAW 事务则优先保持流式链路，解析只是旁路观察。
  const bool gate_for_proxy =
      has_active_ && (active_.origin == TransactionOrigin::HOME_ASSISTANT ||
                      active_.origin == TransactionOrigin::POLL);
  if (!gate_for_proxy)
    write_wifi_({bytes.data(), count}, CaptureOrigin::RELAY, has_active_ ? active_.sequence : 0);
  for (size_t i = 0; i < count; i++) {
    const auto result = ac_assembler_.push(bytes[i], now_ms);
    if (result.event == FrameAssembler::Event::FRAME)
      process_ac_unit_(result.wire, !gate_for_proxy, now_ms);
    else if (result.event == FrameAssembler::Event::RAW_TIMEOUT)
      process_ac_unit_(result.wire, !gate_for_proxy, now_ms);
    else if (result.event == FrameAssembler::Event::BUFFER_OVERFLOW) {
      diagnostics_.frame_overflows++;
      process_ac_unit_(result.wire, !gate_for_proxy, now_ms);
    }
  }
}

void UartProxy::process_wifi_unit_(const WireBuffer &wire, bool timed_out, uint32_t now_ms) {
  ParsedFrame parsed;
  PayloadBuffer payload;
  const DecodeResult decoded = adapter_->decode_wire(wire.span(), parsed, payload);
  if (decoded != DecodeResult::VALID || timed_out) {
    // 不认识或不完整的数据不能被拦截器修改，也不能凭空丢弃；作为 RAW 事务保守透传。
    diagnostics_.frame_errors++;
    if (timed_out)
      diagnostics_.frame_timeouts++;
    Transaction raw;
    raw.origin = TransactionOrigin::RAW;
    raw.wire = wire;
    raw.expects_response = true;
    raw.enqueued_at_ms = now_ms;
    if (queue_.enqueue(raw) != AdmissionResult::ACCEPTED)
      diagnostics_.raw_queue_overflows++;
    return;
  }

  diagnostics_.valid_frames++;

  // 先让适配器观察原始有效请求，再执行拦截。这样适配器保存的模板与原厂设备真实发送一致。
  adapter_->observe_wifi_frame(parsed);
  InterceptorResult filtered = interceptor_.evaluate(wire.span(), parsed);
  if (filtered.error) {
    // 修改失败时禁止发送半成品帧；记录错误并等待原 WiFi 自身重试。
    diagnostics_.filter_errors++;
    return;
  }
  if (filtered.action == FilterAction::DROP) {
    diagnostics_.filter_drops++;
    return;
  }
  ParsedFrame outgoing = parsed;
  PayloadBuffer outgoing_payload;
  // MODIFY 返回的是重新编码后的 wire，需要再次解码以提取修改后的 request traits。
  if (filtered.action == FilterAction::MODIFY &&
      adapter_->decode_wire(filtered.wire.span(), outgoing, outgoing_payload) != DecodeResult::VALID) {
    diagnostics_.filter_errors++;
    return;
  }

  WireBuffer adapted_wire;
  bool adapter_modified = false;
  if (adapter_->transform_forwarded_request(outgoing, adapted_wire, adapter_modified) != CommandResult::OK) {
    diagnostics_.filter_errors++;
    return;
  }
  if (adapter_modified) {
    filtered.wire = adapted_wire;
    if (adapter_->decode_wire(filtered.wire.span(), outgoing, outgoing_payload) != DecodeResult::VALID) {
      diagnostics_.filter_errors++;
      return;
    }
  }

  const bool wire_modified = filtered.action == FilterAction::MODIFY || adapter_modified;
  if (wire_modified)
    diagnostics_.filter_modifications++;
  else
    diagnostics_.filter_passes++;

  const RequestTraits traits = adapter_->classify_request(outgoing);
  Transaction transaction;
  transaction.origin = TransactionOrigin::WIFI;
  transaction.capture_origin = wire_modified ? CaptureOrigin::FILTER_MODIFIED : CaptureOrigin::RELAY;
  transaction.wire = filtered.wire;
  transaction.expects_response = traits.expects_response;
  transaction.request_frame_type = outgoing.frame_type;
  transaction.request_key = traits.request_key;
  transaction.enqueued_at_ms = now_ms;
  // 队列满时不覆盖旧事务；原 WiFi 协议的超时/重试机制负责后续恢复。
  if (queue_.enqueue(transaction) != AdmissionResult::ACCEPTED)
    diagnostics_.wifi_queue_overflows++;
}

void UartProxy::process_ac_unit_(const WireBuffer &wire, bool already_forwarded, uint32_t now_ms) {
  ParsedFrame parsed;
  PayloadBuffer payload;
  if (adapter_->decode_wire(wire.span(), parsed, payload) != DecodeResult::VALID) {
    diagnostics_.frame_errors++;
    // HA 门控期间即使解码失败，也要保守转发，避免误吞原 WiFi 需要的异步数据。
    if (!already_forwarded)
      write_wifi_(wire.span(), CaptureOrigin::RELAY, has_active_ ? active_.sequence : 0);
    return;
  }
  diagnostics_.valid_frames++;
  // 所有有效空调帧都可更新 shadow state，不要求它一定属于当前事务。
  adapter_->observe_ac_frame(parsed);
  if (is_hon()) {
    HonPollKind poll_kind;
    if (hon_adapter_.poll_kind_for_response(parsed, poll_kind))
      hon_poll_scheduler_.note_response(poll_kind, now_ms);
  }
  ActiveTransactionView active_view;
  ActiveTransactionView *active_ptr = nullptr;
  if (has_active_) {
    active_view.origin = active_.origin;
    active_view.request_frame_type = active_.request_frame_type;
    active_view.request_key = active_.request_key;
    active_ptr = &active_view;
  }
  const ResponseDisposition disposition = adapter_->classify_ac_frame(parsed, active_ptr);
  if (disposition == ResponseDisposition::MATCH_ACTIVE_HA_RESPONSE) {
    // 明确属于 HA 的响应由代理消费，不转发给原厂 WiFi 模块。
    capture_transmission_(Direction::AC_TO_WIFI, wire.span(), CaptureOrigin::HOME_ASSISTANT, active_.sequence);
    complete_active_(TransactionResult::SUCCESS);
    return;
  }
  if (disposition == ResponseDisposition::MATCH_ACTIVE_POLL_RESPONSE) {
    // 主动轮询的响应只用于刷新本地状态，不发送给未发起本次请求的原 WiFi 模块。
    capture_transmission_(Direction::AC_TO_WIFI, wire.span(), CaptureOrigin::POLL, active_.sequence);
    complete_active_(TransactionResult::SUCCESS);
    return;
  }
  if (!already_forwarded)
    write_wifi_(wire.span(), CaptureOrigin::RELAY, has_active_ ? active_.sequence : 0);
  if (disposition == ResponseDisposition::MATCH_ACTIVE_WIFI_RESPONSE)
    complete_active_(TransactionResult::SUCCESS);
  else if (disposition == ResponseDisposition::AMBIGUOUS)
    diagnostics_.ambiguous_responses++;
  else if (disposition == ResponseDisposition::UNRELATED)
    diagnostics_.unmatched_responses++;
}

void UartProxy::dispatch_next_(uint32_t now_ms) {
  // 严格单活动事务：上一事务未完成时绝不从 FIFO 取下一项。
  if (has_active_ || !queue_.pop(active_))
    return;
  has_active_ = true;
  active_.state = TransactionState::DISPATCHING;
  if (active_.origin == TransactionOrigin::HOME_ASSISTANT || active_.origin == TransactionOrigin::POLL)
    // 清除代理事务边界处残留的空调半帧，避免跨事务拼接导致错误归属。
    ac_assembler_.reset();
  write_ac_(active_.wire.span(), active_.capture_origin, active_.sequence);
  if (!active_.expects_response) {
    complete_active_(TransactionResult::SUCCESS);
    return;
  }
  active_.state = TransactionState::WAITING_RESPONSE;
  // RAW 只占用短保护窗口；正常协议事务使用完整 response timeout。
  active_.deadline_ms =
      now_ms + (active_.origin == TransactionOrigin::RAW ? passthrough_guard_ms_ : response_timeout_ms_);
  if (queue_.high_water_mark() > diagnostics_.transaction_queue_high_water)
    diagnostics_.transaction_queue_high_water = static_cast<uint16_t>(queue_.high_water_mark());
}

void UartProxy::check_active_timeout_(uint32_t now_ms) {
  if (!has_active_ || active_.state != TransactionState::WAITING_RESPONSE ||
      !deadline_reached(now_ms, active_.deadline_ms))
    return;
  if (active_.origin == TransactionOrigin::HOME_ASSISTANT) {
    diagnostics_.ha_timeouts++;
    complete_active_(TransactionResult::TIMED_OUT);
  } else {
    complete_active_(TransactionResult::TIMED_OUT);
  }
}

void UartProxy::schedule_hon_poll_(uint32_t now_ms) {
  // 主动轮询是最低优先级事务，只在总线与 FIFO 都空闲时发起。
  if (!is_hon() || has_active_ || !queue_.empty())
    return;

  HonPollKind kind;
  if (!hon_poll_scheduler_.next_due(now_ms, kind))
    return;

  Transaction transaction;
  uint8_t request_frame_type = 0;
  uint16_t request_key = 0;
  if (hon_adapter_.build_poll_transaction(kind, transaction.wire, request_frame_type, request_key) !=
      CommandResult::OK)
    return;
  transaction.origin = TransactionOrigin::POLL;
  transaction.capture_origin = CaptureOrigin::POLL;
  transaction.expects_response = true;
  transaction.request_frame_type = request_frame_type;
  transaction.request_key = request_key;
  transaction.enqueued_at_ms = now_ms;
  if (queue_.enqueue(transaction) == AdmissionResult::ACCEPTED)
    // 请求发出或超时后都要等待完整周期，防止空调离线时形成紧密重试循环。
    hon_poll_scheduler_.note_request(kind, now_ms);
}

void UartProxy::complete_active_(TransactionResult result) {
  if (!has_active_)
    return;
  if (active_.origin == TransactionOrigin::HOME_ASSISTANT && result == TransactionResult::SUCCESS)
    diagnostics_.ha_successes++;
  active_.result = result;
  active_.state = result == TransactionResult::TIMED_OUT ? TransactionState::TIMED_OUT : TransactionState::COMPLETED;
  has_active_ = false;
}

AdmissionResult UartProxy::submit_climate_command(const ClimateCommand &command) {
  if (adapter_ == nullptr)
    return AdmissionResult::INVALID;
  Transaction transaction;
  uint16_t request_key = 0;
  const CommandResult result = adapter_->build_climate_transaction(command, transaction.wire, request_key);
  if (result == CommandResult::NOT_READY) {
    // 尚未从真实通信中获得模板/能力时拒绝控制，不猜测设备字段。
    diagnostics_.ha_not_ready++;
    return AdmissionResult::INVALID;
  }
  if (result != CommandResult::OK)
    return AdmissionResult::INVALID;
  transaction.origin = TransactionOrigin::HOME_ASSISTANT;
  transaction.capture_origin = CaptureOrigin::HOME_ASSISTANT;
  transaction.expects_response = true;
  transaction.request_frame_type = 0x01;
  transaction.request_key = request_key;
  transaction.enqueued_at_ms = millis();
  const AdmissionResult admitted = queue_.enqueue(transaction);
  // BUSY 常见于队列触及 WiFi 保留槽，调用方可稍后重试。
  if (admitted == AdmissionResult::BUSY)
    diagnostics_.ha_busy++;
  return admitted;
}

AdmissionResult UartProxy::submit_hon_feature_command(const HonFeatureCommand &command) {
  if (!is_hon())
    return AdmissionResult::INVALID;
  Transaction transaction;
  uint16_t request_key = 0;
  const CommandResult result = hon_adapter_.build_feature_transaction(command, transaction.wire, request_key);
  if (result == CommandResult::NOT_READY) {
    diagnostics_.ha_not_ready++;
    return AdmissionResult::INVALID;
  }
  if (result != CommandResult::OK)
    return AdmissionResult::INVALID;
  transaction.origin = TransactionOrigin::HOME_ASSISTANT;
  transaction.capture_origin = CaptureOrigin::HOME_ASSISTANT;
  transaction.expects_response = true;
  transaction.request_frame_type = 0x01;
  transaction.request_key = request_key;
  transaction.enqueued_at_ms = millis();
  const AdmissionResult admitted = queue_.enqueue(transaction);
  if (admitted == AdmissionResult::ACCEPTED && command.kind == HonFeatureCommand::Kind::SWITCH &&
      static_cast<HonSwitchFeature>(command.feature) == HonSwitchFeature::BEEPER)
    hon_adapter_.set_beeper_enabled(command.value != 0);
  if (admitted == AdmissionResult::BUSY)
    diagnostics_.ha_busy++;
  return admitted;
}

void UartProxy::write_ac_(ByteSpan data, CaptureOrigin origin, uint32_t transaction_sequence) {
  if (data.empty())
    return;
  // 抓包记录实际跨过代理并发往对端的数据。
  capture_transmission_(Direction::WIFI_TO_AC, data, origin, transaction_sequence);
  ac_uart_.write_array(data.data, data.size);
  diagnostics_.ac_tx_bytes += data.size;
}

void UartProxy::write_wifi_(ByteSpan data, CaptureOrigin origin, uint32_t transaction_sequence) {
  if (data.empty())
    return;
  capture_transmission_(Direction::AC_TO_WIFI, data, origin, transaction_sequence);
  wifi_uart_.write_array(data.data, data.size);
  diagnostics_.wifi_tx_bytes += data.size;
}

void UartProxy::capture_transmission_(Direction direction, ByteSpan data, CaptureOrigin origin,
                                      uint32_t transaction_sequence) {
  if (!capture_enabled_)
    return;
  const CaptureClassification classification = capture_exchange_.classify(direction, millis());
  capture_manager_.record(classification.initiator, classification.role, origin, data, monotonic_us_(), 0,
                          classification.exchange_sequence, transaction_sequence);
}

uint64_t UartProxy::monotonic_us_() const {
#ifdef USE_ESP32
  return static_cast<uint64_t>(esp_timer_get_time());
#else
  return micros();
#endif
}

const char *UartProxy::proxy_state() const {
  // 该文本用于诊断展示，不参与任何业务判断。
  if (has_active_) {
    if (active_.origin == TransactionOrigin::HOME_ASSISTANT)
      return "ha_transaction";
    if (active_.origin == TransactionOrigin::POLL)
      return "poll_transaction";
    return "wifi_transaction";
  }
  return adapter_ == nullptr ? "transparent" : "frame_proxy";
}

const char *UartProxy::active_origin() const {
  if (!has_active_)
    return "none";
  switch (active_.origin) {
    case TransactionOrigin::WIFI:
      return "wifi";
    case TransactionOrigin::HOME_ASSISTANT:
      return "home_assistant";
    case TransactionOrigin::POLL:
      return "poll";
    case TransactionOrigin::RAW:
      return "raw_passthrough";
  }
  return "unknown";
}

const char *UartProxy::capture_upload_state() const {
  if (!capture_enabled_ || !capture_upload_enabled_)
    return "disabled";
  return capture_manager_.upload_pending() ? "queued" : "idle";
}

float UartProxy::diagnostic_value(DiagnosticMetric metric) const {
  switch (metric) {
    case DiagnosticMetric::QUEUE_DEPTH:
      return static_cast<float>(queue_.size());
    case DiagnosticMetric::QUEUE_HIGH_WATER:
      return diagnostics_.transaction_queue_high_water;
    case DiagnosticMetric::WIFI_RX_BYTES:
      return static_cast<float>(diagnostics_.wifi_rx_bytes);
    case DiagnosticMetric::WIFI_TX_BYTES:
      return static_cast<float>(diagnostics_.wifi_tx_bytes);
    case DiagnosticMetric::AC_RX_BYTES:
      return static_cast<float>(diagnostics_.ac_rx_bytes);
    case DiagnosticMetric::AC_TX_BYTES:
      return static_cast<float>(diagnostics_.ac_tx_bytes);
    case DiagnosticMetric::VALID_FRAMES:
      return static_cast<float>(diagnostics_.valid_frames);
    case DiagnosticMetric::FRAME_ERRORS:
      return static_cast<float>(diagnostics_.frame_errors);
    case DiagnosticMetric::FIFO_OVERFLOWS:
      return static_cast<float>(diagnostics_.wifi_queue_overflows + diagnostics_.raw_queue_overflows);
    case DiagnosticMetric::FILTER_PASSES:
      return static_cast<float>(diagnostics_.filter_passes);
    case DiagnosticMetric::FILTER_DROPS:
      return static_cast<float>(diagnostics_.filter_drops);
    case DiagnosticMetric::FILTER_MODIFICATIONS:
      return static_cast<float>(diagnostics_.filter_modifications);
    case DiagnosticMetric::HA_SUCCESSES:
      return static_cast<float>(diagnostics_.ha_successes);
    case DiagnosticMetric::HA_TIMEOUTS:
      return static_cast<float>(diagnostics_.ha_timeouts);
    case DiagnosticMetric::HA_BUSY:
      return static_cast<float>(diagnostics_.ha_busy);
    case DiagnosticMetric::CAPTURE_RECORDS:
      return static_cast<float>(diagnostics_.captured_records);
    case DiagnosticMetric::CAPTURE_BYTES:
      return static_cast<float>(diagnostics_.captured_bytes);
    case DiagnosticMetric::CAPTURE_QUEUE_DEPTH:
      return static_cast<float>(capture_manager_.queue_size());
    case DiagnosticMetric::CAPTURE_DROPPED_RECORDS:
      return static_cast<float>(diagnostics_.capture_dropped_records);
    case DiagnosticMetric::CAPTURE_BATCHES_SUCCEEDED:
      return static_cast<float>(diagnostics_.upload_succeeded);
    case DiagnosticMetric::CAPTURE_UPLOAD_RETRIES:
      return static_cast<float>(diagnostics_.upload_retries);
  }
  return 0.0F;
}

std::string UartProxy::diagnostic_text(DiagnosticText text) const {
  switch (text) {
    case DiagnosticText::PROXY_STATE:
      return proxy_state();
    case DiagnosticText::ACTIVE_ORIGIN:
      return active_origin();
    case DiagnosticText::PROTOCOL_ADAPTER:
      return protocol_name();
    case DiagnosticText::CLIMATE_READINESS:
      return climate_state().ready ? "ready" : "not_ready";
    case DiagnosticText::LAST_ERROR: {
      char buffer[24];
      std::snprintf(buffer, sizeof(buffer), "%u", diagnostics_.last_error_code);
      return buffer;
    }
    case DiagnosticText::LAST_RESET_REASON:
      return "not_recorded";
    case DiagnosticText::CAPTURE_SESSION: {
      if (!capture_manager_.active())
        return "inactive";
      char buffer[24];
      std::snprintf(buffer, sizeof(buffer), "%016llx",
                    static_cast<unsigned long long>(capture_manager_.session().session_id));
      return buffer;
    }
    case DiagnosticText::CAPTURE_UPLOAD_STATE:
      return capture_upload_state();
  }
  return "unknown";
}

void UartProxy::dump_config() {
  ESP_LOGCONFIG(TAG, "ESP32-C3 UART Proxy:");
  ESP_LOGCONFIG(TAG, "  Protocol: %s", protocol_name());
  ESP_LOGCONFIG(TAG, "  Transaction queue: %u, WiFi reserved: %u", queue_capacity_, wifi_reserved_slots_);
  if (is_hon()) {
    ESP_LOGCONFIG(TAG, "  hOn polling: %s", hon_poll_scheduler_.enabled() ? "enabled" : "disabled");
    ESP_LOGCONFIG(
        TAG, "    regular=%ums extended=%ums management=%ums alarm=%ums",
        static_cast<unsigned int>(hon_poll_scheduler_.interval(HonPollKind::REGULAR_STATUS)),
        static_cast<unsigned int>(hon_poll_scheduler_.interval(HonPollKind::EXTENDED_STATUS)),
        static_cast<unsigned int>(hon_poll_scheduler_.interval(HonPollKind::MANAGEMENT_INFO)),
        static_cast<unsigned int>(hon_poll_scheduler_.interval(HonPollKind::ALARM_STATUS)));
  }
  ESP_LOGCONFIG(TAG, "  Capture: %s", capture_enabled_ ? "enabled" : "disabled");
  ESP_LOGCONFIG(TAG, "  Capture log: %s (%s)", capture_log_enabled_ ? "enabled" : "disabled",
                capture_log_mode_name(capture_log_mode_));
  ESP_LOGCONFIG(TAG, "  Capture upload: %s", capture_upload_enabled_ ? "enabled" : "disabled");
}

}  // namespace esphome::uart_proxy
