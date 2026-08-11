# ESPHome 配置项完整参考

本文档以当前仓库中的 ESPHome schema 为准，详细说明空调 UART 代理使用到的配置项、值类型、
默认值、约束和运行效果。配置入口位于 `components/uart_proxy/__init__.py`，
Home Assistant 实体入口位于同目录的 `climate.py`、`sensor.py`、`text_sensor.py`、
`binary_sensor.py`、`switch.py`、`button.py` 和 `select.py`。

本文中的“必填”是指当前层级存在时该字段是否必须出现。例如 `capture.upload.url` 在
`upload.enabled: true` 时必填；关闭上传或省略整个 `capture:` 时不需要填写。

## 1. 值类型和书写约定

| 类型 | YAML 示例 | 说明 |
|---|---|---|
| ESPHome ID | `ac_uart` | 同一份配置中用于引用另一个组件；不是显示名称 |
| 布尔值 | `true`、`false` | 不建议使用 `yes/no` 等容易产生歧义的写法 |
| 整数 | `8` | 十进制整数 |
| 字节 | `0x4D` | `0x00`–`0xFF`，推荐用十六进制表示协议数据 |
| 16 位无符号数 | `0x4D01` | `0x0000`–`0xFFFF` |
| 字节数组 | `[0x01, 0x02]` | 至少一个字节；字段另有长度限制 |
| 时间 | `20ms`、`3s` | 必须带时间单位；常用单位为 `ms` 和 `s` |
| 字符串 | `"Bearer token"` | 包含空格或特殊字符时应加引号 |
| 映射 | `Authorization: Bearer ...` | YAML 键值对象 |
| 列表 | `- id: rule_1` | 可包含零个或多个同类型项目 |

敏感值建议放入 `secrets.yaml`：

```yaml
wifi:
  ssid: !secret wifi_ssid
  password: !secret wifi_password

capture:
  enabled: true
  upload:
    url: !secret capture_url
    headers:
      Authorization: !secret capture_authorization
```

## 2. 配置总体结构

一份完整配置由 ESPHome 原生组件和本项目的外部组件共同组成：

```yaml
esp32:                 # 芯片与框架
external_components:   # 加载本项目代码
logger:                # 日志端口
wifi:                  # 网络
api:                   # Home Assistant 原生 API
ota:                   # 后续无线升级
uart:                  # 两组物理 UART
uart_proxy:            # 中继、协议、过滤器和抓包
climate:               # 可选的 HA 空调实体
sensor:                # 可选的数值诊断实体
text_sensor:           # 可选的文本诊断实体
```

`uart_proxy` 仅支持：

- ESP32-C3；
- ESP-IDF framework；
- 两组分别具有 TX 和 RX 的 UART；
- 每组 UART 的 `rx_buffer_size` 不小于 512 bytes。

## 3. ESP32-C3 与外部组件

### 3.1 `esp32`

```yaml
esp32:
  board: esp32-c3-devkitm-1
  framework:
    type: esp-idf
```

| 配置路径 | 必填 | 类型 | 本项目取值 | 功能 |
|---|---|---|---|---|
| `esp32.board` | 是 | 字符串 | `esp32-c3-devkitm-1` | 选择与 ESP32-C3 模组兼容的开发板定义 |
| `esp32.framework.type` | 是 | 枚举字符串 | `esp-idf` | 本组件不支持 Arduino framework |

### 3.2 `external_components`

```yaml
external_components:
  - source:
      type: local
      path: ../components
```

| 配置路径 | 必填 | 类型 | 功能 |
|---|---|---|---|
| `source.type` | 是 | 字符串 | `local` 表示从本地目录加载组件 |
| `source.path` | 是 | 路径字符串 | 指向包含 `uart_proxy` 目录的 `components` 目录；相对路径相对于当前 YAML |

项目采用本地静态组件，协议和过滤规则均编译进固件。

## 4. 日志、网络、API 与 OTA

这些字段由 ESPHome 原生组件提供，下面只列出本项目示例实际依赖的部分。

### 4.1 `logger`

```yaml
logger:
  baud_rate: 0
  level: INFO
  tx_buffer_size: 1024
```

| 配置路径 | 必填 | 类型 | 首批 PCB 推荐值 | 功能 |
|---|---|---|---|---|
| `logger.baud_rate` | 否 | 整数 | `0` | `0` 表示不初始化硬件日志串口，避免占用业务 UART 或 GPIO19 原生 USB |
| `logger.level` | 否 | 枚举字符串 | `INFO` | 设置编译和运行日志等级；硬件输出关闭后仍可由网络日志使用 |
| `logger.tx_buffer_size` | 否 | 整数 | `1024` | 容纳同时包含完整 payload 和 wire frame 摘要的抓包日志 |

首批 PCB 的 GPIO19 已作为原 WiFi 模块 UART RX 使用，与 ESP32-C3 原生 USB D+ 冲突，
因此必须使用 `baud_rate: 0`。其他硬件如果启用日志，必须选择 `USB_SERIAL_JTAG` 或
`USB_CDC`，不能使用业务 UART。

### 4.2 `wifi`

```yaml
wifi:
  ssid: !secret wifi_ssid
  password: !secret wifi_password
```

| 配置路径 | 必填 | 类型 | 功能 |
|---|---|---|---|
| `wifi.ssid` | 是 | 字符串 | 设备连接的无线网络名称 |
| `wifi.password` | 是 | 字符串 | 无线网络密码 |

抓包上传、Home Assistant API 和 OTA 都依赖网络，但网络中断不会停止 UART 本地中继。

### 4.3 `api`

```yaml
api:
```

启用 ESPHome 原生 API，使 `climate`、`sensor` 和 `text_sensor` 实体能够接入 Home
Assistant。仅抓包且不接入 HA 时可以不配置。

### 4.4 `ota`

```yaml
ota:
  - platform: esphome
    password: !secret ota_password
```

| 配置路径 | 必填 | 类型 | 功能 |
|---|---|---|---|
| `ota[].platform` | 是 | 枚举字符串 | 本项目使用 `esphome` OTA |
| `ota[].password` | 推荐 | 字符串 | 保护无线固件升级入口 |

首次仍需通过 GPIO20/21 飞线串口刷机；成功联网后可使用 OTA。升级和重启期间 UART 中继会
短暂中断。

## 5. 两组物理 UART

首批 PCB 的推荐配置：

```yaml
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
```

| 配置项 | 必填 | 类型 | 示例值 | 功能与约束 |
|---|---|---|---|---|
| `id` | 是 | ESPHome ID | `ac_uart` | 供 `uart_proxy` 引用；两组 UART 的 ID 必须不同 |
| `tx_pin` | 是 | GPIO | `GPIO1` | ESP32 向该侧发送数据的引脚 |
| `rx_pin` | 是 | GPIO | `GPIO2` | ESP32 从该侧接收数据的引脚 |
| `baud_rate` | 是 | 正整数 | `9600` | UART 波特率；应以实测或抓包结果为准 |
| `data_bits` | 否 | 枚举/整数 | `8` | 每个字符的数据位数 |
| `parity` | 否 | 枚举字符串 | `NONE` | 校验方式，常见值为 `NONE`、`EVEN`、`ODD` |
| `stop_bits` | 否 | 枚举/整数 | `1` | 停止位数量 |
| `rx_buffer_size` | 是 | 正整数，bytes | `512` | ESPHome UART 接收缓冲；本组件要求至少 512 |
| `rx_full_threshold` | 否 | 正整数，bytes | `8` | RX FIFO 达到该字节数时触发驱动处理；较小值有利于降低中继延迟 |
| `rx_timeout` | 否 | 非负整数 | `2` | ESP-IDF UART 字符超时阈值，单位由底层 UART 驱动定义 |
| `flush_timeout` | 否 | 时间 | `20ms` | ESPHome 等待 UART 写缓冲排空的上限 |

两侧的波特率、数据位、校验位和停止位通常应完全一致。代理不会在运行时改变这些参数。
两组 UART 的四个业务 GPIO 不得重复。

首批 PCB 引脚对应关系：

| 角色 | TX | RX | 原理图网络 |
|---|---:|---:|---|
| 空调侧 | GPIO1 | GPIO2 | `TX1` / `RX1` |
| 原 WiFi 模块侧 | GPIO4 | GPIO19 | `TX2` / `RX2` |

GPIO2 是启动绑带相关引脚，GPIO19 与原生 USB 冲突；这是首批 PCB 已知硬件约束，不是新
设计的推荐通用引脚。

## 6. `uart_proxy` 主配置

### 6.1 基本示例

```yaml
uart_proxy:
  id: haier_proxy
  ac_uart_id: ac_uart
  wifi_uart_id: factory_wifi_uart
  protocol: hon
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
```

### 6.2 字段参考

| 配置项 | 必填 | 类型 | 默认值 | 合法范围/取值 | 功能 |
|---|---|---|---|---|---|
| `id` | 否 | ESPHome ID | 自动生成 | 唯一 ID | 代理实例标识；存在多个代理时建议显式填写，供 climate 和诊断实体引用 |
| `ac_uart_id` | 是 | UART ID | 无 | 必须引用带 TX/RX 的 UART | 指定空调主板侧 UART |
| `wifi_uart_id` | 是 | UART ID | 无 | 必须引用另一组带 TX/RX 的 UART | 指定原厂 WiFi 模块侧 UART |
| `protocol` | 否 | 枚举字符串 | 未配置 | `hon`、`smartair2` | 静态选择协议适配器；省略时保持未知协议透明模式 |
| `queue_capacity` | 否 | 整数 | `8` | 2–16 | 协议事务 FIFO 的总容量 |
| `wifi_reserved_slots` | 否 | 整数 | `2` | 1–15，且必须小于 `queue_capacity` | 为原厂 WiFi 请求预留的空槽，避免 HA 指令挤占原厂链路 |
| `inter_byte_timeout` | 否 | 时间 | `20ms` | 2–200ms | 接收完整帧时允许的最大字节间隔；超时后当前片段按不完整数据处理 |
| `frame_timeout` | 否 | 时间 | `500ms` | 50–2000ms，且必须大于 `inter_byte_timeout` | 从帧首字节开始等待完整帧的总时限 |
| `response_timeout` | 否 | 时间 | `500ms` | 100–5000ms | 已识别的 WiFi/HA 协议事务等待空调响应的时限 |
| `passthrough_guard_time` | 否 | 时间 | `250ms` | 0–5000ms | 未识别透明事务占用空调链路、等待可能响应的保护窗口 |
| `diagnostic_update_interval` | 否 | 时间 | `1s` | 250ms–60s | 数值、文本诊断实体以及 climate 状态的刷新周期 |
| `polling` | 否 | hOn 轮询对象 | 见 6.3 | 仅 `protocol: hon` | 主动刷新状态，并用原 WiFi 查询响应抑制不必要的请求 |
| `filters` | 否 | 过滤规则列表 | 空 | 最多 32 条 | 对有效的 WiFi→空调协议帧执行 pass/drop/modify |
| `capture` | 否 | 抓包对象 | 省略 | 见第 8 节 | 控制固定双向请求/响应记录及 HTTP(S) 上报 |

`protocol` 必须由离线抓包分析结果决定。国内机型不能仅凭品牌或型号猜测为 `hon` 或
`smartair2`。省略 `protocol` 时：

- 双向数据仍会透明中继；
- 可以开启抓包；
- 不能配置 `filters`；
- 不能创建 `uart_proxy` climate；
- 不会解析 HA 空调状态。

### 6.3 hOn 主动轮询

hOn 默认启用主动轮询，即使 YAML 中省略 `polling:` 也使用下表默认值：

| 配置项 | 类型 | 默认值 | 合法范围 | 查询/响应 |
|---|---|---|---|---|
| `enabled` | 布尔 | `true` | `true` / `false` | 整体启停主动轮询 |
| `regular_status_interval` | 时间 | `10s` | 0–24h | `0x4D01` → `0x6D01` |
| `extended_status_interval` | 时间 | `120s` | 0–24h | `0x4DFE` → `0x7D01` |
| `management_info_interval` | 时间 | `10s` | 0–24h | `0xFC` → `0xFD` |
| `alarm_status_interval` | 时间 | `10s` | 0–24h | `0x73` → `0x74` |

`0s` 关闭单项轮询。启动后第一轮在对应间隔到期时进行，不会在启动瞬间连续发送四条请求。
轮询仅在没有活动事务且 FIFO 为空时入队，因此原 WiFi 和 HA 控制优先。

每类响应都有独立保质期。收到有效响应后，无论它来自原 WiFi 查询还是代理主动轮询，
下一次允许查询的时间都会更新为“响应时间 + 对应间隔”。例如常规状态间隔为 10 秒，
在原计划轮询前 3 秒收到 `0x6D01`，本次轮询会被跳过，并从该响应起重新等待 10 秒。
轮询请求超时后同样等待完整间隔再尝试，空调离线时不会形成高频重试。

主动轮询响应仅刷新代理和 Home Assistant 状态，不转发给没有发起该请求的原 WiFi 模块。
抓包中以 `origin: proxy_poll`、方向 `proxy>ac` / `ac>proxy` 区分。

## 7. `filters` 拦截器

过滤器只作用于校验通过、能被当前协议适配器解析的 WiFi→空调完整帧。规则按 `priority`
从小到大排序；优先级相同则按 YAML 声明顺序。第一条匹配规则决定最终动作。

### 7.1 完整结构

```yaml
uart_proxy:
  protocol: hon
  filters:
    - id: block_example
      priority: 10
      enabled: true
      match:
        frame_type: 0x01
        subcommand: 0x4D09
        payload:
          offset: 4
          value: [0xA0]
          mask: [0xF0]
      action: drop

    - id: rewrite_example
      priority: 20
      match:
        subcommand: 0x4D01
      action:
        modify:
          - offset: 4
            value: [0x04]
            mask: [0x0F]
```

示例数值仅展示配置语法，不代表真实空调命令。

### 7.2 规则字段

| 配置路径 | 必填 | 类型 | 默认值 | 约束与功能 |
|---|---|---|---|---|
| `filters[].id` | 是 | 字符串 | 无 | 规则名称；同一代理内不得重复，固件中转换为稳定 16 位 ID |
| `filters[].priority` | 否 | 整数 | `100` | 0–65535；数值越小越先执行 |
| `filters[].enabled` | 否 | 布尔值 | `true` | `false` 时保留配置但不参与匹配 |
| `filters[].match` | 是 | 匹配对象 | 无 | 至少包含下列一个匹配字段 |
| `filters[].action` | 是 | 字符串或修改对象 | 无 | `pass`、`drop` 或 `modify` |

### 7.3 `match` 字段

| 配置路径 | 必填 | 类型 | 默认值 | 约束与功能 |
|---|---|---|---|---|
| `match.frame_type` | 否 | 字节 | 无 | 匹配适配器解析出的帧类型 |
| `match.subcommand` | 否 | 16 位无符号数 | 无 | 匹配适配器解析出的子命令 |
| `match.payload` | 否 | payload 匹配对象 | 无 | 对解析后的业务 payload 做掩码匹配 |
| `match.payload.offset` | 是 | 整数 | 无 | 0–511；从 payload 第几个字节开始比较 |
| `match.payload.value` | 是 | 字节数组 | 无 | 1–32 bytes；期望值 |
| `match.payload.mask` | 否 | 字节数组 | 全部 `0xFF` | 必须与 `value` 等长；控制参与比较的 bit |

掩码匹配公式：

```text
(实际字节 & mask) == (value & mask)
```

例如 `value: [0xA0]`、`mask: [0xF0]` 只要求实际字节高四位为 `0xA`。

### 7.4 `action`

| 写法 | 功能 |
|---|---|
| `action: pass` | 原始帧不做修改，直接发给空调 |
| `action: drop` | 不向空调发送该帧，也不等待响应 |
| `action: {modify: [...]}` | 按掩码定长修改 payload，再由适配器重新计算长度、转义、校验和或 CRC |

`modify` 中可包含 1–8 个写操作：

| 配置路径 | 必填 | 类型 | 默认值 | 约束与功能 |
|---|---|---|---|---|
| `action.modify[].offset` | 是 | 整数 | 无 | 0–511；目标 payload 偏移 |
| `action.modify[].value` | 是 | 字节数组 | 无 | 1–32 bytes；写入值 |
| `action.modify[].mask` | 否 | 字节数组 | 全部 `0xFF` | 必须与 `value` 等长；选择需要改写的 bit |

掩码写入公式：

```text
新字节 = (旧字节 & ~mask) | (value & mask)
```

同一规则内的写入区间不得重叠。修改不能插入、删除字节或改变 payload 长度；越界或重新编码
失败时不会发送原帧或半成品。

## 8. `capture` 抓包与上报

固件记录真正从代理写到另一侧的数据，并自动分类为：

- `wifi_module/request`：原 WiFi 模块发给空调的请求；
- `wifi_module/response`：空调对上述请求的响应；
- `air_conditioner/request`：空调主动发给原 WiFi 模块的请求；
- `air_conditioner/response`：原 WiFi 模块对上述请求的响应。

请求和响应通过 `exchange_sequence` 关联。空闲后的第一笔实际传输决定发起方，反方向传输
视为响应；分类器使用固件固定的 250ms 空闲阈值，不提供 YAML 配置。这是一种适用于未知
协议的时序推断，不是协议字段解析。连续的异步数据如果没有足够空闲间隔，归属可能存在
歧义。

### 8.1 `capture` 字段

```yaml
capture:
  enabled: true
  log: true
  log_mode: full
  session_label: first-use-protocol-capture
  upload:
    enabled: true
    url: https://capture.example.invalid/v2/uart-exchanges
```

| 配置项 | 必填 | 类型 | 默认值 | 约束与功能 |
|---|---|---|---|---|
| `capture.enabled` | 否 | 布尔值 | `false` | 开启或关闭抓包；关闭时既不记录日志也不上传 |
| `capture.log` | 否 | 布尔值 | `false` | 将完整 Haier wire frame 以 INFO 级别和十六进制输出到 ESPHome 日志 |
| `capture.log_mode` | 否 | `full` / `compact` | `full` | 选择完整或精简日志字段 |
| `capture.session_label` | 否 | 字符串 | 空字符串 | 人工标记本次抓包用途；UTF-8 编码后最多 48 bytes |
| `capture.upload` | 否 | 上传对象 | 无 | HTTP(S) 上传配置；对象存在时 `upload.enabled` 默认 `true` |

日志和上传是独立输出。四种组合如下：

| 结果 | 配置 |
|---|---|
| 不抓包、不打印、不上传 | `capture.enabled: false` |
| 仅打印日志 | `capture.enabled: true`、`capture.log: true`，省略 `upload` 或设置 `upload.enabled: false` |
| 仅上传接口 | `capture.enabled: true`、`capture.log: false`、`upload.enabled: true` |
| 同时打印并上传 | `capture.enabled: true`、`capture.log: true`、`upload.enabled: true` |

日志组帧与上传记录相互独立：UART 驱动交付的多个小块会合并为一条完整帧日志，不改变接口
上传的原始分块。校验成功时不额外输出状态。

`log_mode: full` 输出记录序号、exchange、内部 transaction、请求/响应、通信方向、帧类型、
命令、长度、完整 payload 和 wire frame：

```text
seq=41 ex=10 tx=0 req wifi>ac frame type=0x01 cmd=0x4D01 len=15 plen=2 payload=4D01 data=...
```

`log_mode: compact` 只保留 exchange、通信方向、帧长度、帧类型，以及非空 payload：

```text
ex=9 wifi>ac frame len=13 type=0x73
ex=10 wifi>ac frame len=15 type=0x01 payload=4D01
```

原 WiFi 模块与空调的透明中继或过滤交互使用 `wifi>ac` / `ac>wifi`；只有代理主动发起的
控制事务使用 `proxy>ac` / `ac>proxy`。

无法形成有效帧的数据会在帧间超时后以 `raw invalid_crc`、`raw invalid_checksum` 或
`raw incomplete` 等形式直接标出异常。有效帧的 `payload` 输出完整内容；`data` 最多显示
完整 wire frame 的前 128 bytes，
更长内容以 `...` 标记；接口上传仍保留全部分块。日志级别为 INFO；如果全局 `logger.level`
高于 INFO，则不会显示抓包日志。

上传记录的 payload 单条最多保存 128 bytes。仅启用日志时不会占用上传队列。启用上传后队列
固定 32 条；超长传输会拆分为多条记录，队列溢出会增加丢弃计数并在后续记录中标记证据缺口。

设置 `capture.enabled: false` 或删除整个 `capture:` 都会关闭抓包。关闭抓包不会改变 UART
中继、协议解析、过滤器或 HA 控制行为。

### 8.2 `capture.upload` 字段

```yaml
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
```

| 配置项 | 必填 | 类型 | 默认值 | 合法范围/约束 | 功能 |
|---|---|---|---|---|---|
| `enabled` | 否 | 布尔值 | `true` | — | 开启或关闭 HTTP(S) 上传；关闭时不启动网络 worker |
| `url` | 条件必填 | 静态字符串 | 无 | 上传开启时必填；绝对 `http://` 或 `https://` URL，最多 256 UTF-8 bytes | 固件编译时确定的 POST 接口地址 |
| `headers` | 否 | 字符串映射 | `{}` | 最多 8 项 | 附加认证或租户等 HTTP header |
| `verify_ssl` | 否 | 布尔值 | `true` | — | HTTPS 时是否验证服务器 TLS 证书；HTTP 时忽略 |
| `connect_timeout` | 否 | 时间 | `3s` | 1–15s | 建立网络/TLS 连接的超时 |
| `request_timeout` | 否 | 时间 | `5s` | 1–30s | 整个 HTTP 请求的超时 |
| `batch_records` | 否 | 整数 | `8` | 1–8 | 每个 HTTP 请求最多携带的抓包记录数 |
| `retry_initial` | 否 | 时间 | `1s` | 1–60s | 可重试失败后的首次等待时间 |
| `retry_max` | 否 | 时间 | `60s` | 1–300s，且不得小于 `retry_initial` | 指数退避等待时间上限 |
| `max_attempts` | 否 | 整数 | `5` | 1–20 | 快速退避尝试次数；达到后按 `retry_max` 周期持续探测 |

Header 名称去除首尾空白并按大小写不敏感检查，名称不能为空或重复。以下字段由组件管理，
禁止用户覆盖：

- `Host`
- `Content-Length`
- `Content-Type`

接口固定接收 JSON，schema 版本为 2。2xx 表示成功；任何网络错误或非 2xx 响应都保留同一
批次继续重试。网络错误以及 408、425、429、5xx 先指数退避；其他 3xx/4xx 直接降到
`retry_max` 频率持续探测。服务器恢复后自动继续上传。服务端响应 body 不会被解析，也不能
反向控制设备。
使用 HTTP 时抓包内容和认证 header 均为明文，配置校验会给出安全警告；跨越不可信网络时
应使用 HTTPS 并保持 `verify_ssl: true`。

当 `upload.enabled: true` 时，缺少 `url`、URL 非 HTTP(S) 绝对地址、超时越界、
`retry_max < retry_initial`、header 非法等配置都会在编译前被拒绝。`url`、header、协议
和过滤规则都是编译期静态配置，固件不会运行时下载新配置。

## 9. Home Assistant `climate`

只有显式配置且确认了 `protocol` 后才能创建：

```yaml
climate:
  - platform: uart_proxy
    id: haier_climate
    uart_proxy_id: haier_proxy
    name: Haier Air Conditioner
```

| 配置项 | 必填 | 类型 | 默认值 | 功能 |
|---|---|---|---|---|
| `platform` | 是 | 固定字符串 | 无 | 必须为 `uart_proxy` |
| `id` | 否 | ESPHome ID | 自动生成 | climate 实体在 ESPHome 内部的 ID |
| `uart_proxy_id` | 通常是 | 代理 ID | 单实例时可由 ESPHome 推断 | 绑定到哪个 `uart_proxy` 实例 |
| `name` | 否 | 字符串 | 由 ESPHome 规则决定 | Home Assistant 中显示的实体名称 |

climate 还接受 ESPHome 标准 climate/component 选项。可用模式、风速、摆风和温度范围由所选
协议适配器及当前已确认状态决定，而不是在 YAML 中重复配置。未取得可信状态时实体处于
`not_ready`，不会盲目发送控制命令。

hOn 额外支持 `boost`（强力）、`sleep`（睡眠）和 `away`（十度恒温）三个 preset。

### 9.1 hOn 完整状态与控制实体

以下字段仅允许绑定 `protocol: hon`。它们都是可选的；完整示例见
`configs/esp32-c3-hon-with-capture.yaml`。

数值 sensor：

| 配置键 | 类型/单位 | 协议表示范围 |
|---|---|---|
| `target_humidity` | 整数，% | `30 + raw` |
| `room_temperature` | 0.5 °C 步进 | 0–127.5 °C |
| `room_humidity` | 整数，% | 0–100；其他值不可用 |
| `outdoor_temperature` | 整数，°C | raw `0x00` 不可用；其余为 `raw - 64` |
| `total_cleaning_time` | 整数，h | 0–65535 |
| `indoor_pm25`、`outdoor_pm25` | 整数，µg/m³ | 0–65535 |
| `formaldehyde`、`voc` | 整数，µg/m³ | 0–65535 |
| `co2` | 整数，ppm | 0–65535 |
| `power` | 整数，W | 0–65535 |
| `indoor_coil_temperature` | 0.5 °C 步进 | raw `0x00` 不可用；`raw × 0.5 - 20` |
| `outdoor_out_air_temperature`、`outdoor_coil_temperature`、`outdoor_in_air_temperature`、`outdoor_defrost_temperature` | 整数，°C | raw `0x00` 不可用；其余为 `raw - 64` |
| `compressor_frequency` | 整数，Hz | 0–127；其他值不可用 |
| `compressor_current` | 0.1 A 步进 | 0–51.1 A；其他值不可用 |
| `expansion_valve_raw` | 整数 | 0–4095 |
| `expansion_valve_percent` | 浮点数，% | 0–100 |
| `active_alarm_count` | 整数 | 0–64 |
| `network_signal_quality` | 整数，% | 原 WiFi 模块上报的 1-byte 值 |

文本 sensor：

| 配置键 | 可能值/内容 |
|---|---|
| `protocol_mode` | 自动、制冷、除湿、健康除湿、制热、节能、送风、未定义 |
| `special_mode` | 无、老人、儿童、孕妇 |
| `vertical_airflow`、`horizontal_airflow` | 当前精确风向或未定义 |
| `human_sensing_mode` | 协议枚举值 `0`–`3` |
| `temperature_scale` | 摄氏、华氏 |
| `pm25_level`、`air_quality` | 优、良、中、差 |
| `human_presence` | 信息不可用、未检测到人员、检测到一人、检测到多人 |
| `ac_type` | 冷暖、单冷 |
| `error_status` | 无或原始错误码 |
| `operation_source` | 其他、遥控器、按键、ESP/Wi-Fi |
| `homekit_mode` | 制冷、除湿、制热、送风 |
| `cleaning_status` | 无清洁、自清洁中、杀菌清洁中 |
| `outdoor_fan_status`、`defrost_status`、`compressor_status`、`indoor_fan_status`、`four_way_valve_status`、`indoor_electric_heating_status` | 关闭、运行、信息不可用、保留值 |
| `active_alarms` | 活动告警中文名称，以 `；` 分隔；无告警时为 `无` |
| `alarm_bitmap` | 8-byte 告警位图十六进制值 |
| `control_reserved`、`sensor_reserved`、`sensor_extension`、`big_data_reserved` | 未定义位或扩展字节的十六进制值 |
| `management_data` | 管理信息响应 payload 十六进制值 |
| `network_state` | 已连接或状态码 |
| `network_reserved` | 网络状态 payload 第 0、2 字节的十六进制值 |

只读 binary sensor 均为布尔类型：

`intelligence`、`pmv`、`electric_heating`、`remote_lock`、`filter_replacement`、
`fresh_air`、`humidification`、`pm25_cleaning`、`formaldehyde_cleaning`、`light`、
`energy_saving`、`error_confirmation`。

可写控件：

| 平台/配置键 | 类型 | 合法值或行为 |
|---|---|---|
| `switch.display` | 布尔 | 显示开/关 |
| `switch.health_mode` | 布尔 | 健康模式开/关 |
| `switch.quiet_mode` | 布尔 | 静音开/关 |
| `switch.beeper` | 布尔 | 蜂鸣反馈开/关；协议位为反向含义 |
| `button.self_cleaning` | 无参数动作 | 启动自清洁 |
| `button.steri_cleaning` | 无参数动作 | 启动杀菌清洁 |
| `button.reset_cleaning_time` | 无参数动作 | 请求清零累计清洁时间 |
| `select.vertical_airflow` | 9 值枚举 | 健康向上、最上、健康向下、向上、中间、向下、最下、自动、特殊模式自动 |
| `select.horizontal_airflow` | 6 值枚举 | 中间、最左、左、右、最右、自动 |

这些控件不会提供任意原始字节入口。写入必须先取得有效的 hOn 控制模板，命令进入共享事务
队列，并在空调返回状态后更新；忙碌、未就绪或超时不会乐观改变实体状态。

所有 hOn 数值、文本、二进制和枚举实体按 `diagnostic_update_interval` 检查；启动时发布
一次，之后只有值发生变化才发布。连续的不可用数值（`NaN`）视为同一状态。

## 10. 数值诊断 `sensor`

至少选择一个指标：

```yaml
sensor:
  - platform: uart_proxy
    uart_proxy_id: haier_proxy
    queue_depth:
      name: UART Proxy Queue Depth
    frame_errors:
      name: UART Proxy Frame Errors
```

公共字段：

| 配置项 | 必填 | 类型 | 功能 |
|---|---|---|---|
| `platform` | 是 | 固定字符串 | 必须为 `uart_proxy` |
| `uart_proxy_id` | 通常是 | 代理 ID | 指定指标来源 |
| 每个指标值 | 否 | ESPHome sensor 对象 | 可设置 `name`、`id` 等标准 sensor 属性 |

支持的指标：

| 指标键 | 含义 |
|---|---|
| `queue_depth` | 当前协议事务 FIFO 中的事务数量 |
| `queue_high_water_mark` | 启动以来事务 FIFO 的最高占用量 |
| `wifi_rx_bytes` | 从原 WiFi 模块 UART 接收的累计字节数 |
| `wifi_tx_bytes` | 实际发送给原 WiFi 模块的累计字节数 |
| `ac_rx_bytes` | 从空调 UART 接收的累计字节数 |
| `ac_tx_bytes` | 实际发送给空调的累计字节数 |
| `valid_frames` | 协议适配器成功识别的累计有效帧数 |
| `frame_errors` | 帧头、长度、转义、校验和或 CRC 等累计解析错误数 |
| `fifo_overflows` | WiFi 协议事务与透明事务队列溢出的累计次数 |
| `filter_passes` | 过滤器明确执行 `pass` 的累计次数 |
| `filter_drops` | 过滤器执行 `drop` 的累计次数 |
| `filter_modifications` | 过滤器成功修改并重新编码的累计次数 |
| `ha_successes` | HA 旁路事务成功完成的累计次数 |
| `ha_timeouts` | HA 旁路事务等待响应超时的累计次数 |
| `ha_busy_rejections` | 因预留槽或总线忙而拒绝 HA 命令的累计次数 |
| `capture_records` | 成功写入抓包环形队列的累计记录数 |
| `capture_bytes` | 成功进入抓包记录的累计 payload 字节数 |
| `capture_queue_depth` | 当前尚未完成上传的抓包记录数 |
| `capture_dropped_records` | 抓包队列满等原因造成的累计丢弃记录数 |
| `capture_batches_succeeded` | HTTP(S) 成功上传的累计批次数 |
| `capture_upload_retries` | HTTP(S) 上传进入重试的累计次数 |

所有诊断项按 `uart_proxy.diagnostic_update_interval` 检查；启动时发布一次，之后只有值发生
变化才发布。它们均属于 Home Assistant diagnostic 实体，不适合作为高精度逐字节时间测量
工具。累计计数在设备重启后重新开始。

## 11. 文本诊断 `text_sensor`

至少选择一个文本指标：

```yaml
text_sensor:
  - platform: uart_proxy
    uart_proxy_id: haier_proxy
    proxy_state:
      name: UART Proxy State
    capture_upload_state:
      name: UART Proxy Capture Upload State
```

| 指标键 | 典型值 | 含义 |
|---|---|---|
| `proxy_state` | `transparent`、`frame_proxy`、`wifi_transaction`、`ha_transaction`、`poll_transaction` | 代理当前总体状态 |
| `active_transaction_origin` | `none`、`wifi`、`home_assistant`、`poll`、`raw_passthrough` | 当前占用空调链路的事务来源 |
| `protocol_adapter` | `none`、`hon`、`smartair2` | 当前编译选择的协议适配器 |
| `climate_readiness` | `ready`、`not_ready` | HA 空调状态是否具备足够可信度 |
| `last_error` | 数字字符串 | 最近一次内部错误码；`0` 表示尚无已记录错误 |
| `last_reset_reason` | `not_recorded` | 固定诊断输出；硬件复位原因不属于该指标的采集范围 |
| `capture_session` | `inactive` 或 16 位十六进制会话 ID | 当前抓包会话标识 |
| `capture_upload_state` | `disabled`、`idle`、`queued` | 抓包上传器状态 |

文本诊断也按 `diagnostic_update_interval` 检查，并且只在启动或文本发生变化时发布；它们
接受 ESPHome 标准 text sensor 的 `name`、`id` 等属性。

## 12. 三种推荐配置组合

### 12.1 首次使用：透明中继并抓包

```yaml
uart_proxy:
  id: haier_proxy
  ac_uart_id: ac_uart
  wifi_uart_id: factory_wifi_uart
  capture:
    enabled: true
    log: true
    session_label: first-use
    upload:
      enabled: true
      url: !secret capture_url
      headers:
        Authorization: !secret capture_authorization
```

不配置 `protocol`、`filters` 和 `climate`。

### 12.2 协议确认后：中继、抓包、过滤器和 HA

```yaml
uart_proxy:
  id: haier_proxy
  ac_uart_id: ac_uart
  wifi_uart_id: factory_wifi_uart
  protocol: hon
  filters:
    - id: example
      match:
        subcommand: 0x4D01
      action: pass
  capture:
    enabled: true
    upload:
      url: !secret capture_url

climate:
  - platform: uart_proxy
    uart_proxy_id: haier_proxy
    name: Haier Air Conditioner
```

`hon` 只是语法示例，必须替换成离线分析确认的适配器。

### 12.3 稳定运行：关闭抓包

```yaml
uart_proxy:
  id: haier_proxy
  ac_uart_id: ac_uart
  wifi_uart_id: factory_wifi_uart
  protocol: hon
  capture:
    enabled: false
```

也可以直接删除 `capture:`。过滤器、climate 和诊断实体可按需要保留。

## 13. 常见配置错误

| 错误 | 结果或修正方法 |
|---|---|
| 两个代理方向引用同一个 UART ID | 配置被拒绝；必须创建两组 UART |
| UART 缺少 TX 或 RX | 配置被拒绝；中继要求双向通信 |
| `rx_buffer_size` 小于 512 | 配置被拒绝；合法值为 `512` 或更大 |
| 四个业务角色复用同一个 GPIO | 配置被拒绝；每个 TX/RX 使用独立 GPIO |
| 首批 PCB 没有设置 `logger.baud_rate: 0` | GPIO19/USB 或业务串口发生冲突 |
| 未配置 `protocol` 却添加 `filters` 或 `climate` | 配置被拒绝；先完成协议抓包分析 |
| `capture.upload.enabled: true` 但没有 `url` | 配置被拒绝；填写 HTTP(S) 接口或关闭上传 |
| 上报 URL 不是 HTTP(S) | 配置被拒绝；必须使用绝对 `http://` 或 `https://` URL |
| `retry_max < retry_initial` | 配置被拒绝；增大最大退避时间 |
| `wifi_reserved_slots >= queue_capacity` | 配置被拒绝；减少预留槽或增大总容量 |
| `frame_timeout <= inter_byte_timeout` | 配置被拒绝；总帧超时必须更长 |

## 14. 配置验证

验证全部示例和测试：

```bash
UV_CACHE_DIR=.uv-cache uv run python scripts/validate.py
```

额外编译 ESP32-C3 固件：

```bash
UV_CACHE_DIR=.uv-cache uv run python scripts/validate.py --compile
```

只检查或编译某个 ESPHome 配置，也可以使用：

```bash
uv run esphome config configs/esp32-c3-capture-only.yaml
uv run esphome compile configs/esp32-c3-capture-only.yaml
```

完整抓包 JSON 字段见
[`../specs/001-uart-proxy/contracts/capture-envelope.md`](../specs/001-uart-proxy/contracts/capture-envelope.md)，
现场接线、首次刷机和 OTA 见
[`configuration-and-operation.md`](configuration-and-operation.md)。
