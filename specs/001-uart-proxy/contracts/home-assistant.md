# Contract: Home Assistant Surface

## Climate entity

显式配置协议适配器后，组件可公开一个标准 ESPHome `climate` 实体。hOn 适配器还可按
YAML 配置发布协议状态实体和受约束的功能控件。未配置 `protocol` 时不得注册 climate；
hOn 专属实体只能绑定 `protocol: hon`。抓包开关不影响实体注册、availability 或 control
语义。

Supported controls（按所选适配器与设备能力取交集）：

- power/off
- HVAC mode: auto, cool, heat, dry, fan-only
- target temperature
- fan mode
- swing mode
- protocol-supported presets

hOn 的 presets 为 `boost`、`sleep`、`away`（十度恒温）。

Behavior:

- 适配器未 `ready` 时拒绝 control call，记录 `NOT_READY`，不乐观更新目标状态。
- FIFO 保留槽不足时拒绝 call，记录 `BUSY`。
- 接受的 call 转为一个 HA-origin transaction；同一次 call 的多个字段由适配器合并为一个
  协议允许的事务或明确拒绝。
- 只有匹配响应或后续有效状态帧确认后才发布最终状态。
- 超时保持最后确认状态，并更新诊断。

## hOn protocol entities

hOn 状态实体从最近收到的有效状态、BigData、告警、管理信息和网络帧生成。数值不可用时
发布 `NaN`；文本不可用时发布 `不可用`；未收到对应数据块时 binary sensor 不发布猜测值。

- 数值：温湿度、PM2.5、甲醛、VOC、CO₂、功率、盘管/室外温度、压缩机频率和电流、
  电子膨胀阀开度、告警数量、原 WiFi 信号质量。
- 文本：协议模式、精确风向、空气质量、人体感应、操作来源、组件四态、活动告警，以及
  控制/传感器/BigData/管理/网络的保留或扩展数据。
- 只读布尔量：智能、PMV、电辅热、童锁、滤网、新风、加湿、净化、灯光、节能、错误确认。
- 开关：显示、健康、静音、蜂鸣。
- 按钮：启动自清洁、启动杀菌清洁、清洁累计时间清零。
- 精确风向 select：纵向 9 档，横向 6 档。

所有写操作由 hOn 适配器基于最近确认的 10-byte 控制模板构造 `0x6001` 请求，并进入与
原 WiFi 共用的事务队列。除独立电源命令外，没有可信模板时返回 `NOT_READY`；实体不会
乐观发布尚未由空调响应确认的状态。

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
- `AC RX Bytes`
- `AC TX Bytes`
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
- hOn 主动轮询只在事务队列空闲时发起；原 WiFi 或其他有效响应会刷新对应数据保质期，
  保质期内不得重复查询。
