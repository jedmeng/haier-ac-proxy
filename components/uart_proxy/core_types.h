#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace esphome::uart_proxy {

// 所有热路径缓冲都在编译期确定容量，避免 UART 收发期间发生堆分配或扩容。
// 三个上限分别对应线上转义帧、去转义后的逻辑帧以及逻辑帧中的业务 payload。
constexpr size_t MAX_WIRE_SIZE = 512;
constexpr size_t MAX_LOGICAL_FRAME_SIZE = 244;
constexpr size_t MAX_PAYLOAD_SIZE = 233;

// 只读字节视图不拥有内存。调用者必须保证被引用的缓冲在视图使用期间仍然有效。
struct ByteSpan {
  const uint8_t *data{nullptr};
  size_t size{0};

  constexpr bool empty() const { return size == 0; }
  constexpr const uint8_t &operator[](size_t index) const { return data[index]; }
};

// 可写视图同样不拥有内存，主要用于把固定缓冲交给编解码过程。
struct MutableByteSpan {
  uint8_t *data{nullptr};
  size_t size{0};

  constexpr uint8_t &operator[](size_t index) const { return data[index]; }
};

// 固定容量字节容器是设备端数据结构的基础：
// 1. 不在运行时申请内存；
// 2. 超过容量时显式返回 false；
// 3. size 使用 uint16_t，覆盖当前最大 512 字节的 wire frame。
template<size_t Capacity> struct FixedBytes {
  std::array<uint8_t, Capacity> bytes{};
  uint16_t size{0};

  constexpr size_t capacity() const { return Capacity; }
  constexpr bool empty() const { return size == 0; }
  constexpr ByteSpan span() const { return {bytes.data(), size}; }
  constexpr MutableByteSpan writable() { return {bytes.data(), Capacity}; }

  bool assign(ByteSpan source) {
    if (source.size > Capacity)
      return false;
    if (source.size != 0)
      std::memcpy(bytes.data(), source.data, source.size);
    size = static_cast<uint16_t>(source.size);
    return true;
  }

  bool append(uint8_t value) {
    if (size >= Capacity)
      return false;
    bytes[size++] = value;
    return true;
  }

  void clear() { size = 0; }
};

using WireBuffer = FixedBytes<MAX_WIRE_SIZE>;
using PayloadBuffer = FixedBytes<MAX_PAYLOAD_SIZE>;

// Direction 描述线上实际传输方向。
enum class Direction : uint8_t { WIFI_TO_AC, AC_TO_WIFI };

// 抓包按交换发起方和当前记录的请求/响应角色描述实际传输。
enum class CaptureInitiator : uint8_t { WIFI_MODULE, AIR_CONDITIONER };
enum class CaptureRole : uint8_t { REQUEST, RESPONSE };

// 事务来源决定仲裁和响应路由：
// WIFI 为原厂模块请求，HOME_ASSISTANT 为旁路控制，RAW 为无法识别但需保守透传的数据。
enum class TransactionOrigin : uint8_t { WIFI, HOME_ASSISTANT, POLL, RAW };

// 抓包 origin 记录“为什么产生这次写出”，用于离线区分转发、修改和 HA 注入。
enum class CaptureOrigin : uint8_t { RELAY, FILTER_MODIFIED, HOME_ASSISTANT, POLL };

constexpr Direction direction_for_capture(CaptureInitiator initiator, CaptureRole role) {
  const bool wifi_to_ac =
      (initiator == CaptureInitiator::WIFI_MODULE && role == CaptureRole::REQUEST) ||
      (initiator == CaptureInitiator::AIR_CONDITIONER && role == CaptureRole::RESPONSE);
  return wifi_to_ac ? Direction::WIFI_TO_AC : Direction::AC_TO_WIFI;
}

enum class DecodeResult : uint8_t {
  VALID,
  INCOMPLETE,
  NOT_THIS_PROTOCOL,
  INVALID_HEADER,
  INVALID_LENGTH,
  INVALID_ESCAPE,
  INVALID_CHECKSUM,
  INVALID_CRC,
  OUTPUT_TOO_SMALL,
};

// 适配器对空调帧的归属判断。只有明确匹配 HA 的响应才允许被代理消费而不转给原 WiFi。
enum class ResponseDisposition : uint8_t {
  MATCH_ACTIVE_WIFI_RESPONSE,
  MATCH_ACTIVE_HA_RESPONSE,
  MATCH_ACTIVE_POLL_RESPONSE,
  UNSOLICITED_STATUS,
  UNRELATED,
  AMBIGUOUS,
  INVALID,
};

// 事务终态与拒绝原因独立于协议，供诊断和 HA 桥接层统一使用。
enum class TransactionResult : uint8_t {
  NONE,
  SUCCESS,
  FILTERED_DROP,
  TIMED_OUT,
  BUSY,
  INVALID,
  NOT_READY,
  CANCELLED,
};

enum class FilterAction : uint8_t { PASS, DROP, MODIFY };

// ParsedFrame 的 payload 指向调用者提供的 PayloadBuffer，不能把该指针保存到下一次解码之后。
struct ParsedFrame {
  uint8_t frame_type{0};
  uint16_t subcommand{0};
  bool has_subcommand{false};
  bool uses_crc{false};
  const uint8_t *payload{nullptr};
  uint16_t payload_size{0};
};

// 协议适配器对外暴露的统一空调状态。ready=false 表示证据不足，HA 不应据此发送控制。
struct ClimateStateSnapshot {
  bool ready{false};
  bool power{false};
  float target_temperature{24.0F};
  float current_temperature{0.0F};
  uint8_t mode{0};
  uint8_t fan_mode{0};
  uint8_t swing_mode{0};
  // hOn preset: 0=none, 1=boost, 2=sleep, 3=away/ten-degree.
  uint8_t preset{0};
};

// 使用 has_* 区分“字段未设置”与“字段被明确设置为 false/0”，便于组合部分更新。
struct ClimateCommand {
  bool has_power{false};
  bool power{false};
  bool has_target_temperature{false};
  float target_temperature{24.0F};
  bool has_mode{false};
  uint8_t mode{0};
  bool has_fan_mode{false};
  uint8_t fan_mode{0};
  bool has_swing_mode{false};
  uint8_t swing_mode{0};
  bool has_preset{false};
  uint8_t preset{0};
};

// hOn-specific state is kept as fixed protocol blocks. This preserves every
// received bit without allocating in the UART path; entity-facing conversion
// happens later from the polling components.
struct HonStateSnapshot {
  bool status_ready{false};
  bool sensors_ready{false};
  bool big_data_ready{false};
  bool alarm_ready{false};
  bool network_ready{false};
  bool management_ready{false};
  std::array<uint8_t, 10> control{};
  std::array<uint8_t, 18> sensors{};
  std::array<uint8_t, 4> sensor_extension{};
  std::array<uint8_t, 14> big_data{};
  std::array<uint8_t, 8> alarms{};
  std::array<uint8_t, 4> network{};
  std::array<uint8_t, 16> management{};
  uint8_t management_size{0};
  uint32_t status_revision{0};
  uint32_t alarm_revision{0};
};

enum class HonNumericMetric : uint8_t {
  TARGET_HUMIDITY,
  ROOM_TEMPERATURE,
  ROOM_HUMIDITY,
  OUTDOOR_TEMPERATURE,
  TOTAL_CLEANING_TIME,
  INDOOR_PM25,
  OUTDOOR_PM25,
  FORMALDEHYDE,
  VOC,
  CO2,
  POWER,
  INDOOR_COIL_TEMPERATURE,
  OUTDOOR_OUT_AIR_TEMPERATURE,
  OUTDOOR_COIL_TEMPERATURE,
  OUTDOOR_IN_AIR_TEMPERATURE,
  OUTDOOR_DEFROST_TEMPERATURE,
  COMPRESSOR_FREQUENCY,
  COMPRESSOR_CURRENT,
  EXPANSION_VALVE_RAW,
  EXPANSION_VALVE_PERCENT,
  ACTIVE_ALARM_COUNT,
  NETWORK_SIGNAL_QUALITY,
};

enum class HonTextMetric : uint8_t {
  PROTOCOL_MODE,
  SPECIAL_MODE,
  VERTICAL_AIRFLOW,
  HORIZONTAL_AIRFLOW,
  HUMAN_SENSING_MODE,
  TEMPERATURE_SCALE,
  PM25_LEVEL,
  AIR_QUALITY,
  HUMAN_PRESENCE,
  AC_TYPE,
  ERROR_STATUS,
  OPERATION_SOURCE,
  HOMEKIT_MODE,
  CLEANING_STATUS,
  OUTDOOR_FAN_STATUS,
  DEFROST_STATUS,
  COMPRESSOR_STATUS,
  INDOOR_FAN_STATUS,
  FOUR_WAY_VALVE_STATUS,
  INDOOR_ELECTRIC_HEATING_STATUS,
  ACTIVE_ALARMS,
  ALARM_BITMAP,
  CONTROL_RESERVED,
  SENSOR_RESERVED,
  SENSOR_EXTENSION,
  BIG_DATA_RESERVED,
  MANAGEMENT_DATA,
  NETWORK_STATE,
  NETWORK_RESERVED,
};

enum class HonBinaryMetric : uint8_t {
  INTELLIGENCE,
  PMV,
  ELECTRIC_HEATING,
  REMOTE_LOCK,
  FILTER_REPLACEMENT,
  FRESH_AIR,
  HUMIDIFICATION,
  PM25_CLEANING,
  FORMALDEHYDE_CLEANING,
  LIGHT,
  ENERGY_SAVING,
  ERROR_CONFIRMATION,
};

enum class HonSwitchFeature : uint8_t { DISPLAY, HEALTH_MODE, QUIET_MODE, BEEPER };
enum class HonButtonAction : uint8_t { SELF_CLEANING, STERI_CLEANING, RESET_CLEANING_TIME };
enum class HonSelectFeature : uint8_t { VERTICAL_AIRFLOW, HORIZONTAL_AIRFLOW };
enum class HonPollKind : uint8_t { REGULAR_STATUS, EXTENDED_STATUS, MANAGEMENT_INFO, ALARM_STATUS, COUNT };

struct HonFeatureCommand {
  enum class Kind : uint8_t { SWITCH, BUTTON, SELECT };
  Kind kind{Kind::SWITCH};
  uint8_t feature{0};
  uint8_t value{0};
};

}  // namespace esphome::uart_proxy
