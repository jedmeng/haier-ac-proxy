# 类设计

## 核心类图

```mermaid
classDiagram
    class Component {
        <<ESPHome>>
    }
    class UartProxy {
        -UARTDevice air_uart_
        -UARTDevice wifi_uart_
        -ProtocolAdapter* adapter_
        -Transaction active_
        -bool has_active_
        +setup()
        +loop()
        +submit_climate_command()
        -process_wifi_input_()
        -process_air_input_()
        -dispatch_next_()
    }
    class TransactionQueue {
        -Transaction[16] slots_
        +configure()
        +enqueue()
        +pop()
    }
    class Interceptor {
        -InterceptorRule[32] rules_
        +add_rule()
        +evaluate()
    }
    class FrameAssembler {
        -WireBuffer buffer_
        +push()
        +poll()
        +reset()
    }
    class ProtocolAdapter {
        <<abstract>>
        +key_name()*
        +decode_wire()
        +classify_request()
        +classify_air_frame()
        +observe_wifi_frame()*
        +observe_air_frame()*
        +build_climate_transaction()*
        +climate_state()*
    }
    class HonAdapter
    class Smartair2Adapter
    class AdapterRegistry {
        -ProtocolAdapter*[8] adapters_
        +add()
        +find()
    }
    class HaierFrameCodec {
        +decode()
        +encode()
        +checksum()
        +crc16_arc()
    }
    class CaptureManager {
        -CaptureRing ring_
        -UploadBatch active_batch_
        +record()
        +loop()
    }
    class CaptureExchangeTracker {
        -CaptureInitiator initiator_
        -uint32_t exchange_sequence_
        -bool response_seen_
        +classify()
        +reset()
    }
    class CaptureRing {
        -CaptureRecord[32] slots_
        +push()
        +move_to_batch()
    }
    class CaptureUploader {
        <<interface>>
        +ready()*
        +submit()*
        +take_result()*
    }
    class HttpCaptureUploader {
        -CaptureJsonSerializer serializer_
        +start()
        +submit()
        +take_result()
    }
    class UartProxyClimate {
        +control()
        +loop()
        -publish_snapshot_()
    }

    Component <|-- UartProxy
    UartProxy *-- TransactionQueue
    UartProxy *-- Interceptor
    UartProxy *-- FrameAssembler
    UartProxy *-- CaptureManager
    UartProxy *-- CaptureExchangeTracker
    UartProxy *-- HttpCaptureUploader
    UartProxy *-- AdapterRegistry
    ProtocolAdapter <|-- HonAdapter
    ProtocolAdapter <|-- Smartair2Adapter
    ProtocolAdapter *-- HaierFrameCodec
    AdapterRegistry o-- ProtocolAdapter
    CaptureManager *-- CaptureRing
    CaptureManager --> CaptureUploader
    CaptureUploader <|-- HttpCaptureUploader
    UartProxyClimate --> UartProxy
```

## 关键数据对象

```mermaid
classDiagram
    class FixedBytes~Capacity~ {
        +uint8_t[] bytes
        +uint16_t size
        +assign()
        +append()
        +span()
    }
    class ParsedFrame {
        +uint8_t frame_type
        +uint16_t subcommand
        +bool uses_crc
        +uint8_t* payload
        +uint16_t payload_size
    }
    class Transaction {
        +uint32_t sequence
        +TransactionOrigin origin
        +WireBuffer wire
        +bool expects_response
        +uint16_t request_key
        +uint32_t deadline_ms
        +TransactionState state
    }
    class CaptureRecord {
        +uint64_t sequence
        +CaptureInitiator initiator
        +CaptureRole role
        +CaptureOrigin origin
        +uint64_t monotonic_us
        +uint32_t dropped_before
        +uint32_t exchange_sequence
        +uint32_t transaction_sequence
        +uint8_t[128] data
    }
    class UploadBatch {
        +CaptureSession session
        +uint64_t first_sequence
        +uint64_t last_sequence
        +CaptureRecord[8] records
    }
    class ClimateCommand {
        +has_power / power
        +has_target_temperature / target_temperature
        +has_mode / mode
        +has_fan_mode / fan_mode
        +has_swing_mode / swing_mode
    }
    class ClimateStateSnapshot {
        +bool ready
        +bool power
        +float target_temperature
        +float current_temperature
        +uint8_t mode
        +uint8_t fan_mode
        +uint8_t swing_mode
    }
    class WireBuffer {
        <<alias: FixedBytes 512>>
    }
    class PayloadBuffer {
        <<alias: FixedBytes 233>>
    }

    FixedBytes~512~ <|-- WireBuffer
    FixedBytes~233~ <|-- PayloadBuffer
    Transaction *-- WireBuffer
    UploadBatch *-- CaptureRecord
    ProtocolAdapter --> ParsedFrame
    ProtocolAdapter --> ClimateCommand
    ProtocolAdapter --> ClimateStateSnapshot
```

`ParsedFrame.payload` 是指向调用者提供的 `PayloadBuffer` 的短生命周期视图，不能跨调用保存。
`Transaction` 和 `CaptureRecord` 则持有自己的固定容量数据，可安全进入队列。

## 对象生命周期

1. ESPHome codegen 创建一个 `UartProxy`。
2. `UartProxy` 构造函数把内建适配器注册到 `AdapterRegistry`。
3. codegen 注入 UART、超时、过滤规则、抓包和上传配置。
4. `setup()` 配置队列与组帧器；抓包启用时创建会话并启动 HTTP worker。
5. `loop()` 持续推进 UART、事务和上传结果状态机。
6. `on_shutdown()` 停止抓包并终止网络任务。

## 依赖规则

- `ProtocolAdapter` 可以依赖统一数据类型和帧编解码器；
- `UartProxy` 可以依赖所有核心组件；
- `CaptureManager` 不得依赖 UART 或协议适配器；
- `HttpCaptureUploader` 不得访问事务与 climate 状态；
- ESPHome 实体只通过 `UartProxy` 公共接口读状态或提交命令；
- 新协议不得把协议分支写进通用收发路径。
