# Contract: Home Assistant Surface

## Climate entity

显式配置协议适配器后，组件公开且仅公开一个标准 ESPHome `climate` 实体。未配置
`protocol` 时不得注册 climate；抓包开关不影响实体注册、availability 或 control 语义。

Supported controls（按所选适配器与设备能力取交集）：

- power/off
- HVAC mode: auto, cool, heat, dry, fan-only
- target temperature
- fan mode
- swing mode
- protocol-supported presets

Behavior:

- 适配器未 `ready` 时拒绝 control call，记录 `NOT_READY`，不乐观更新目标状态。
- FIFO 保留槽不足时拒绝 call，记录 `BUSY`。
- 接受的 call 转为一个 HA-origin transaction；同一次 call 的多个字段由适配器合并为一个
  协议允许的事务或明确拒绝。
- 只有匹配响应或后续有效状态帧确认后才发布最终状态。
- 超时保持最后确认状态，并更新诊断。

## Prohibited interface

组件不得注册以下能力：

- arbitrary UART bytes service
- custom raw Haier command service
- 绕过适配器的 lambda sender
- 从 HA 运行时编辑过滤规则

过滤规则只在 ESPHome YAML 编译期配置。

## Diagnostic entities

默认实体均标记为 diagnostic；高频计数最多每秒发布一次。

### Sensors

- `Queue Depth`
- `Queue High Water Mark`
- `WiFi RX Bytes`
- `WiFi TX Bytes`
- `Air RX Bytes`
- `Air TX Bytes`
- `Valid Frames`
- `Frame Errors`
- `FIFO Overflows`
- `Filter Passes`
- `Filter Drops`
- `Filter Modifications`
- `HA Successes`
- `HA Timeouts`
- `HA Busy Rejections`
- `Capture Records`
- `Capture Bytes`
- `Capture Queue Depth`
- `Capture Dropped Records`
- `Capture Batches Succeeded`
- `Capture Upload Retries`

### Text sensors

- `Proxy State`
- `Active Transaction Origin`
- `Protocol Adapter`
- `Climate Readiness`
- `Last Error`
- `Last Reset Reason`
- `Capture Session`
- `Capture Upload State`

## Availability

- ESPHome/API availability不得控制 UART 中继。
- `climate` availability 表示适配器是否已取得足够状态，而不是 WiFi 链路是否存在。
- Home Assistant 断开时内部诊断计数继续累积；恢复后发布最新快照。
- 未配置协议时只允许中继/抓包诊断实体；Home Assistant 不能通过诊断实体切换协议、开始
  任意网络下行或发送 UART bytes。
- 网络抓包上传不可依赖 Home Assistant/API 在线，也不得影响 climate 之外的中继路径。
- 同一控制语料在抓包开启和关闭时必须产生相同 transaction、响应归属与 climate 状态。
