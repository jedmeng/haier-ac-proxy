# Contract: ESPHome Configuration

## Canonical example

```yaml
esphome:
  name: haier-uart-proxy

esp32:
  board: esp32-c3-devkitm-1
  framework:
    type: esp-idf

logger:
  baud_rate: 0
  level: INFO

uart:
  - id: ac_uart
    tx_pin: GPIO1
    rx_pin: GPIO2
    baud_rate: 9600
    data_bits: 8
    parity: NONE
    stop_bits: 1
    rx_buffer_size: 512
    rx_full_threshold: 8
    rx_timeout: 2
    flush_timeout: 20ms

  - id: factory_wifi_uart
    tx_pin: GPIO4
    rx_pin: GPIO19
    baud_rate: 9600
    data_bits: 8
    parity: NONE
    stop_bits: 1
    rx_buffer_size: 512
    rx_full_threshold: 8
    rx_timeout: 2
    flush_timeout: 20ms

uart_proxy:
  id: haier_proxy
  ac_uart_id: ac_uart
  wifi_uart_id: factory_wifi_uart
  queue_capacity: 8
  wifi_reserved_slots: 2
  inter_byte_timeout: 20ms
  frame_timeout: 500ms
  response_timeout: 500ms
  passthrough_guard_time: 250ms
  diagnostic_update_interval: 1s
  polling:
    enabled: true
    regular_status_interval: 10s
    extended_status_interval: 120s
    management_info_interval: 10s
    alarm_status_interval: 10s
  capture:
    enabled: true
    log: false
    session_label: first-use-protocol-capture
    upload:
      enabled: true
      url: https://capture.example.invalid/v2/uart-exchanges
      headers:
        Authorization: !secret capture_authorization
      verify_ssl: true
      connect_timeout: 3s
      request_timeout: 5s
      batch_records: 8
      retry_initial: 1s
      retry_max: 60s
      max_attempts: 5

sensor:
  - platform: uart_proxy
    uart_proxy_id: haier_proxy
    queue_depth:
      name: UART Proxy Queue Depth
    frame_errors:
      name: UART Proxy Frame Errors
    capture_queue_depth:
      name: UART Proxy Capture Queue Depth
    capture_dropped_records:
      name: UART Proxy Capture Dropped Records

text_sensor:
  - platform: uart_proxy
    uart_proxy_id: haier_proxy
    proxy_state:
      name: UART Proxy State
    last_error:
      name: UART Proxy Last Error
    capture_upload_state:
      name: UART Proxy Capture Upload State
```

引脚只是 ESP32-C3-DevKitM-1 示例，不是所有开发板的安全默认值。

## `uart_proxy` schema

| Key | Required | Type/default | Validation |
|---|---|---|---|
| `id` | yes | ESPHome ID | unique |
| `ac_uart_id` | yes | UART ID | 必须不同于 WiFi UART |
| `wifi_uart_id` | yes | UART ID | 必须不同于 AC UART |
| `protocol` | no | omitted | 内建 YAML key 为 `hon` / `smartair2`；省略时纯透明中继 |
| `queue_capacity` | no | 8 | 2–16 |
| `wifi_reserved_slots` | no | 2 | 1 to queue capacity |
| `inter_byte_timeout` | no | 20 ms | 2–200 ms |
| `frame_timeout` | no | 500 ms | 50–2000 ms，且大于 inter-byte |
| `response_timeout` | no | 500 ms | 100–5000 ms |
| `passthrough_guard_time` | no | 250 ms | 0–5000 ms |
| `diagnostic_update_interval` | no | 1 s | 250 ms–60 s |
| `polling.enabled` | no | true | hOn only |
| `polling.regular_status_interval` | no | 10 s | 0–24 h；0 关闭单项 |
| `polling.extended_status_interval` | no | 120 s | 0–24 h；0 关闭单项 |
| `polling.management_info_interval` | no | 10 s | 0–24 h；0 关闭单项 |
| `polling.alarm_status_interval` | no | 10 s | 0–24 h；0 关闭单项 |
| `filters` | no | empty list | max 32；见 interceptor contract |
| `capture` | no | 见下表 | 整块省略时关闭 |

## `capture` schema

| Key | Required | Type/default | Validation |
|---|---|---|---|
| `enabled` | no | false | 与 protocol/filters/climate 独立 |
| `log` | no | false | 以 INFO 日志输出元数据和十六进制 payload |
| `session_label` | no | empty | UTF-8，最多 48 bytes |
| `upload` | no | absent | 独立的 HTTP(S) 输出；见下表 |

抓包内容没有选择项：固件固定记录实际跨过代理的请求/响应，并标明发起方、角色和交换序号。
日志与上传可以独立开关。单记录 128 bytes、上传抓包环 32 槽属于固件资源上限，不作为
YAML 预留配置暴露；仅日志模式不写入上传环。

## `capture.upload` HTTP(S) schema

| Key | Required | Type/default | Validation |
|---|---|---|---|
| `enabled` | no | true | false 时不启动 HTTP worker，且 url 可省略 |
| `url` | conditional | static string | upload.enabled 为 true 时必填；绝对 HTTP(S) URL，最大 256 bytes |
| `headers` | no | empty map | 最多 8 项；value 可引用 secret |
| `verify_ssl` | no | true | 仅用于 HTTPS；false 产生高可见度安全警告 |
| `connect_timeout` | no | 3 s | 1–15 s |
| `request_timeout` | no | 5 s | 1–30 s |
| `batch_records` | no | 8 | 1–8 |
| `retry_initial` | no | 1 s | 1–60 s |
| `retry_max` | no | 60 s | retry initial–300 s |
| `max_attempts` | no | 5 | 1–20；达到后按 `retry_max` 周期持续探测，成功后自动恢复 |

固件固定发送 `Content-Type: application/json`，并可附加 schema、device、session、batch ID
headers；用户不得覆盖 `Host`、`Content-Length` 或 `Content-Type`。响应 body 不读取或解析。

## Final validation

配置阶段必须拒绝：

- 非 ESP32-C3 目标或非 ESP-IDF framework。
- 两个角色引用相同 UART ID。
- 任一 UART 缺少 TX 或 RX。
- 任一 UART `rx_buffer_size < 512`。
- 两个 UART 之间或同一 UART 内重复使用业务引脚。
- logger 配置为 UART0/UART1 或业务引脚；首批 PCB 必须设置 `baud_rate: 0`。
- `wifi_reserved_slots >= queue_capacity`。
- 过滤规则不符合 [interceptor-rules.md](interceptor-rules.md)。
- 未配置 `protocol` 却配置 climate、filters 或任何旁路控制入口。
- `capture.upload.enabled: true` 但缺少 URL。
- upload URL 不是 HTTP(S)、header 重复/越界、超时或重试范围非法。

配置阶段必须警告但允许用户显式确认：

- 使用明文 HTTP 上报。
- 使用 ESP32-C3 启动绑带脚。
- 使用 GPIO18/19 导致 USB Serial/JTAG 不可用。
- 两端波特率、数据位、校验位或停止位不一致。
- `passthrough_guard_time < 200ms`。

## UART parameter ownership

物理 UART 参数全部由 ESPHome 原生 `uart:` 节点配置，`uart_proxy` 只引用它们，不复制第二套
参数。这样保留 native pin schema 的 `inverted`、UART buffer、threshold 和 timeout 能力。

代理启动时记录两端实际配置，但不在运行时修改。

## Feature composition

`protocol` 必须填写外部协议分析确认的 adapter key，并通过编译固化到设备。
HTTP 响应不得自动修改该字段。只有配置了 protocol 才允许添加：

```yaml
climate:
  - platform: uart_proxy
    uart_proxy_id: haier_proxy
    name: Haier Air Conditioner
```

`capture.enabled: true` 用于观察拦截和 HA 实际运行；`capture.enabled: false` 用于不采集
数据的运行配置。该字段不得改变 protocol、filters、climate 或中继语义。

第三方 adapter 通过外部组件的代码生成层注册并选择；公共 `uart_proxy` schema 不接受未知
字符串，以便让拼写错误在编译前失败。
