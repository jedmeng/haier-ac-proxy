#pragma once

#include <cmath>

namespace esphome::uart_proxy {

template<typename T> bool should_publish_state(bool has_published, const T &previous, const T &current) {
  return !has_published || previous != current;
}

inline bool should_publish_state(bool has_published, float previous, float current) {
  if (!has_published)
    return true;
  // NaN 表示“信息不可用”。连续的 NaN 是同一状态，不能依赖 NaN != NaN 来判断变化。
  if (std::isnan(previous) || std::isnan(current))
    return std::isnan(previous) != std::isnan(current);
  return previous != current;
}

}  // namespace esphome::uart_proxy
