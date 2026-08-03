#pragma once

#include <array>
#include <cstddef>
#include <cstring>

#include "protocol_adapter.h"

namespace esphome::uart_proxy {

// 静态协议注册表：对象由 UartProxy 或外部组件持有，注册表只保存非拥有型指针。
// 固定 8 项上限保证启动后不会因注册协议而动态扩容。
class AdapterRegistry {
 public:
  static constexpr size_t MAX_ADAPTERS = 8;

  bool add(ProtocolAdapter *adapter) {
    // key_name 是 YAML 与运行时选择协议的稳定键，因此禁止空键和重复键。
    if (adapter == nullptr || adapter->key_name() == nullptr || adapter->key_name()[0] == '\0')
      return false;
    for (size_t i = 0; i < size_; i++) {
      if (std::strcmp(adapters_[i]->key_name(), adapter->key_name()) == 0)
        return false;
    }
    if (size_ >= adapters_.size())
      return false;
    adapters_[size_++] = adapter;
    return true;
  }

  ProtocolAdapter *find(const char *key_name) const {
    if (key_name == nullptr)
      return nullptr;
    for (size_t i = 0; i < size_; i++) {
      if (std::strcmp(adapters_[i]->key_name(), key_name) == 0)
        return adapters_[i];
    }
    return nullptr;
  }

  size_t size() const { return size_; }

 private:
  std::array<ProtocolAdapter *, MAX_ADAPTERS> adapters_{};
  size_t size_{0};
};

inline AdapterKey adapter_key_from_string(const char *value) {
  // 该映射只覆盖内建协议；第三方协议通过 AdapterRegistry::find() 使用字符串键。
  if (value == nullptr)
    return AdapterKey::NONE;
  if (std::strcmp(value, "hon") == 0)
    return AdapterKey::HON;
  if (std::strcmp(value, "smartair2") == 0)
    return AdapterKey::SMARTAIR2;
  return AdapterKey::NONE;
}

inline const char *adapter_key_name(AdapterKey key) {
  switch (key) {
    case AdapterKey::HON:
      return "hon";
    case AdapterKey::SMARTAIR2:
      return "smartair2";
    default:
      return nullptr;
  }
}

}  // namespace esphome::uart_proxy
