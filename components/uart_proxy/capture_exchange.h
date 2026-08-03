#pragma once

#include <cstdint>

#include "core_types.h"

namespace esphome::uart_proxy {

struct CaptureClassification {
  CaptureInitiator initiator{CaptureInitiator::WIFI_MODULE};
  CaptureRole role{CaptureRole::REQUEST};
  uint32_t exchange_sequence{0};
};

/**
 * 未知协议下的请求/响应方向识别器。
 *
 * 空闲时第一笔实际转发决定发起方；反方向数据视为响应。看到响应后，如果原发起方再次
 * 发送，则开启下一次交换。若双方静默超过 idle_timeout_ms_，下一笔数据重新决定发起方。
 *
 * 该状态机不尝试猜测协议帧头，因此在“响应结束后空调无间隔立即主动发请求”的极端场景中，
 * 必须等到空闲超时后才能切换发起方。记录中的 exchange_sequence 用于表达这种有界推断。
 */
class CaptureExchangeTracker {
 public:
  void set_idle_timeout(uint32_t timeout_ms) { idle_timeout_ms_ = timeout_ms; }

  CaptureClassification classify(Direction direction, uint32_t now_ms) {
    const bool expired = active_ && static_cast<uint32_t>(now_ms - last_activity_ms_) > idle_timeout_ms_;
    if (!active_ || expired)
      start_(initiator_for_direction_(direction));

    const Direction request_direction =
        initiator_ == CaptureInitiator::WIFI_MODULE ? Direction::WIFI_TO_AIR : Direction::AIR_TO_WIFI;
    if (direction == request_direction && response_seen_)
      start_(initiator_);

    CaptureClassification result;
    result.initiator = initiator_;
    result.role = direction == request_direction ? CaptureRole::REQUEST : CaptureRole::RESPONSE;
    result.exchange_sequence = exchange_sequence_;
    if (result.role == CaptureRole::RESPONSE)
      response_seen_ = true;
    last_activity_ms_ = now_ms;
    return result;
  }

  void reset() {
    active_ = false;
    response_seen_ = false;
    last_activity_ms_ = 0;
  }

 private:
  static CaptureInitiator initiator_for_direction_(Direction direction) {
    return direction == Direction::WIFI_TO_AIR ? CaptureInitiator::WIFI_MODULE
                                                : CaptureInitiator::AIR_CONDITIONER;
  }

  void start_(CaptureInitiator initiator) {
    initiator_ = initiator;
    exchange_sequence_ = next_exchange_sequence_++;
    active_ = true;
    response_seen_ = false;
  }

  CaptureInitiator initiator_{CaptureInitiator::WIFI_MODULE};
  uint32_t next_exchange_sequence_{1};
  uint32_t exchange_sequence_{0};
  uint32_t last_activity_ms_{0};
  uint32_t idle_timeout_ms_{250};
  bool active_{false};
  bool response_seen_{false};
};

}  // namespace esphome::uart_proxy
