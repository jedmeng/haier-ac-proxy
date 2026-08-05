# Implementation Plan: ESP32-C3 UART 中继

**Branch**: `N/A` | **Date**: 2026-08-03 | **Spec**: [spec.md](spec.md)

**Input**: Feature specification from `specs/001-uart-proxy/spec.md`

## Summary

实现一个 ESPHome 外部组件，在 ESP32-C3 的 UART0/UART1 上分别连接原 WiFi 模块和空调，
并把透明中继、可选协议适配器、拦截器、HA 和抓包拆成可组合
能力。抓包作为独立旁路，可在纯透明中继或已启用控制的配置中开启，并可在稳定后单独关闭。
启用时，实际跨过代理的传输按 `wifi_module` 或 `air_conditioner` 发起的请求/响应分类，
连同方向、exchange sequence、单调时间和丢失标记进入固定容量抓包队列，由低优先级
`HttpCaptureUploader` 分批 POST 到用户配置的 HTTPS URL。服务端接收、存储、去重和离线
分析均不在本项目范围内。

## Technical Context

**Language/Version**: C++17（设备运行时）；Python 3.12+（ESPHome 配置、代码生成和测试工具）

**Primary Dependencies**: ESPHome 2026.7.1、ESP-IDF、ESPHome UART/Climate/Sensor/Text Sensor
及 HTTPS 客户端能力；HaierProtocol 0.9.31/0.9.32 和 ESPHome 内置 Haier 组件仅作为协议
兼容基准与测试 oracle，不直接复用其主动 UART 状态机

**Storage**: 固定容量 RAM 缓冲区、事务 FIFO、抓包环和单个活动 HTTP batch；设备不持久化
原始 UART 载荷，项目不提供服务端存储

**Testing**: PlatformIO Native/Unity C++ 主机测试；`pytest` 配置与 HIL 驱动中的临时 HTTPS
测试端点；ESPHome ESP32-C3/ESP-IDF 编译测试；双 USB-UART 硬件在环及断网/慢网测试

**Target Platform**: ESP32-C3，ESP-IDF framework；两组硬件 UART。首批 PCB 因 GPIO19
占用 USB D+ 而禁用硬件日志；GPIO19 未分配业务功能的硬件可使用 USB Serial/JTAG

**Project Type**: ESPHome external component / embedded firmware

**Performance Goals**:

- 默认 9600 baud、8N1；配置范围内至少验证 9600 和 115200 baud。
- 空调→WiFi 正常路径在一次 ESPHome `loop()` 调度内开始转发可用字节。
- WiFi→空调有效帧在完整接收后的下一次 `loop()` 中完成入队或发送决策。
- 双向连续满线速运行 30 分钟，无看门狗复位、无未报告丢字节。
- 抓包开启时能检测所有设备侧溢出、主机侧重复和乱序；对同一语料，开关抓包不改变 UART、
  拦截器、旁路和 HA 结果。

**Constraints**:

- 最大编码帧 512 bytes；帧间字节超时默认 20 ms，总组帧超时 500 ms。
- 事务响应超时默认 500 ms；未知透传保护窗口默认 250 ms；均可配置且有上下限。
- 仲裁 FIFO 默认 8 项，其中 2 项保留给原 WiFi；满队列不覆盖、不重排。
- 抓包记录最多携带 128 bytes，固定 32 槽；溢出时丢弃最旧未上报记录并在下一条记录中
  写入 gap 证据。
- 组件核心静态工作内存目标不超过 20 KiB；UART 与抓包生产路径不进行堆分配。
- 原 WiFi 完整帧与 HA 事务严格 FIFO；任一时刻仅有一个对空调的活动事务。
- 业务 UART 不承担日志；未知逻辑电平必须由外部电平转换解决。
- DNS、连接、TLS、重试和编码均不得在 UART 处理路径执行；网络上传默认关闭且只能出站。
- HTTPS 使用独立低优先级 worker；TLS 允许在该 worker 内使用受监控的临时堆，但 UART、
  transaction 和 capture producer 路径仍不得分配或等待网络。

**Scale/Scope**: 每颗 ESP32-C3 对应一套空调主板和一个原 WiFi 模块；零或一个抓包会话；
协议可省略或选择 hOn/SmartAir2，并允许第三方协议适配器注册；配置协议后一个 `climate`
实体；YAML 规则最多 32 条

## Constitution Check

*All architecture gates pass.*

- **Transparent baseline — PASS**: 未配置协议时两向流式透传；配置协议后 WiFi→空调在完整
  帧级延迟后原样发送。只有显式过滤器和 HA 事务可以改变数据；抓包不能改变任何字节。
- **Bounded/non-blocking — PASS**: 使用 512-byte 固定帧槽、8 项固定 FIFO、32 条规则上限；
  所有状态机由 `loop()` 增量推进，不调用无界 `flush()`、阻塞等待或运行期扩容。
- **Hardware safety — PASS**: 两个 UART 由 ESPHome 原生 `uart:` 配置；最终校验检查 UART
  ID、TX/RX、日志接口和重复引脚。首批 PCB 示例显式禁用与 GPIO19 冲突的硬件日志，并提示
  电平、绑带脚和首次刷机飞线。
- **Frame-safe mutation — PASS**: 协议适配器拥有解析、响应关联和重新编码；规则只修改已
  解析 payload，编码器统一重算长度、转义、checksum 和 CRC。
- **Test evidence — PASS**: 验证体系包含纯 C++ 状态机测试、配置负例、协议向量、30 分钟双向
  HIL、网络断连和看门狗恢复测试。
- **ESPHome resilience — PASS**: UART 代理为 `Component` 的硬件优先级路径；API、WiFi 和
  `climate` 发布是旁路消费者，网络状态不参与转发许可。
- **Capture independence — PASS**: 抓包默认关闭且与协议/控制配置正交；启用时只复制
  实际跨代理传输的最终 wire bytes。`HttpCaptureUploader` 只能消费副本并忽略响应 body，
  队列溢出生成显式 gap，不能反压业务 UART。

### Design Compliance

设计没有宪法例外。未配置协议时两向纯透明中继；配置协议后，选择性空调→WiFi
门控只在 HA 活动事务期间生效。抓包分类器位于功能判定之外，同一输入在抓包开关前后产生
相同中继/控制结果。所有外部接口均有固定上限和失败语义。

## Project Structure

### Documentation (this feature)

```text
specs/001-uart-proxy/
├── spec.md
├── plan.md
├── research.md
├── data-model.md
├── quickstart.md
├── contracts/
│   ├── configuration-schema.md
│   ├── home-assistant.md
│   ├── interceptor-rules.md
│   ├── protocol-adapter.md
│   └── capture-envelope.md
└── checklists/
    └── requirements.md
```

### Source Code (repository root)

```text
components/
└── uart_proxy/
    ├── __init__.py
    ├── climate.py
    ├── sensor.py
    ├── text_sensor.py
    ├── uart_proxy.h
    ├── uart_proxy.cpp
    ├── frame_codec.h
    ├── frame_codec.cpp
    ├── capture_record.h
    ├── capture_exchange.h
    ├── capture_ring.h
    ├── capture_uploader.h
    ├── http_capture_uploader.h
    ├── http_capture_uploader.cpp
    ├── capture_manager.h
    ├── capture_manager.cpp
    ├── transaction_queue.h
    ├── interceptor.h
    ├── interceptor.cpp
    ├── protocol_adapter.h
    ├── hon_adapter.h
    ├── hon_adapter.cpp
    ├── smartair2_adapter.h
    ├── smartair2_adapter.cpp
    └── adapter_registry.h

configs/
├── esp32-c3-capture-only.yaml
├── esp32-c3-hon-with-capture.yaml
├── esp32-c3-hon-normal.yaml
└── esp32-c3-smartair2.yaml

tests/
├── host/
│   ├── test_frame_codec.cpp
│   ├── test_transaction_queue.cpp
│   ├── test_interceptor.cpp
│   ├── test_capture_ring.cpp
│   └── test_protocol_adapters.cpp
├── config/
│   ├── valid/
│   ├── invalid/
│   └── test_config_validation.py
├── fixtures/
│   ├── capture/
│   ├── hon/
│   └── smartair2/
└── hil/
    ├── conftest.py
    └── test_dual_uart_proxy.py

pyproject.toml
platformio.ini
README.md
LICENSE
```

**Structure Decision**: 使用单个 ESPHome 多平台外部组件。顶层 `uart_proxy:` 创建代理核心，
`climate/sensor/text_sensor` 平台引用同一核心实例。协议适配器与中继核心分离；
`HttpCaptureUploader` 只接受固定 batch 副本，不访问 UART 或控制状态。

## Runtime Design

### Processing paths

1. **固定请求/响应抓包**：启用抓包时，只在实际 UART write 前复制最终 wire bytes。
   `CaptureExchangeTracker` 根据空闲后的首个方向、反向响应和 250 ms 空闲窗口生成
   initiator、role 与 exchange sequence；分类结果不参与后续转发或控制判定。
2. **未配置协议**：两方向均直接分块转发；无帧组装、过滤器、旁路事务或 climate。
3. **网络上报**：无活动提交时，独立低优先级 FreeRTOS worker 从抓包环复制并移除最多
   8 条记录到固定
   `UploadBatchBuffer` → 生成带 batch ID 和摘要的 JSON → HTTPS POST。2xx 后清空 batch；
   网络错误、408/425/429/5xx 使用同一副本按有上限的指数退避持续重试；其他 3xx/4xx
   使用最大退避间隔持续探测。任何失败都不永久暂停，服务端恢复后自动继续。响应 body
   始终丢弃。业务路径不等待，ring 槽不会被网络事务长期占用或引用。
4. **已配置协议的 WiFi→空调**：读取字节 → 固定帧组装 → 有效帧进入过滤器 → 生成事务项 → FIFO →
   单事务派发 → 等待适配器匹配响应或超时。
5. **无效/未知 WiFi 数据**：组帧超时或校验失败 → 生成 `RAW_PASSTHROUGH` 项 → FIFO →
   原样发送 → 250 ms 保护窗口内只转发空调返回数据，不启动 HA 事务。
6. **空调→WiFi，非 HA 活动事务**：立即分块转发给原 WiFi，同时旁路解析以更新状态和释放
   当前原 WiFi 事务。
7. **空调→WiFi，HA 活动事务**：暂存候选帧 → 适配器匹配。匹配响应由 HA 消费；主动上报、
   不匹配、歧义和无效数据原样转发给原 WiFi。

### Feature composition

- `protocol` 省略时为纯透明中继；filters 和 climate 因缺少适配器而禁止配置。
- `capture.enabled` 默认 false，可与 `protocol`、filters 和 climate 任意合法组合。
- 用户显式配置 `hon`、`smartair2` 或第三方 adapter key 后，协议相关能力才可配置。
- 抓包开关不创建“模式切换”，也不重置适配器影子状态或事务 FIFO。

### Timing and capacity defaults

| Parameter | Default | Validation |
|---|---:|---:|
| `frame_buffer_size` | 512 bytes | compile-time fixed |
| `queue_capacity` | 8 | 2–16 |
| `wifi_reserved_slots` | 2 | 1 to `queue_capacity` |
| `inter_byte_timeout` | 20 ms | 2–200 ms |
| `frame_timeout` | 500 ms | 50–2000 ms |
| `response_timeout` | 500 ms | 100–5000 ms |
| `passthrough_guard_time` | 250 ms | 0–5000 ms |
| `max_filters` | 32 | compile-time limit |
| `capture_record_payload` | 128 bytes | compile-time fixed |
| `capture_queue_capacity` | 32 | compile-time fixed |
| `capture_batch_records` | 8 | 1–8 |
| `capture_retry_backoff` | 1–60 s | bounded exponential |

### FIFO overflow policy

- HA 操作仅在未占用 WiFi 保留槽时入队，否则立即返回 `BUSY`。
- 原 WiFi 有效帧可以使用全部槽位；队列仍满时丢弃最新完整帧，增加
  `wifi_queue_overflow`，不覆盖旧项、不与活动事务交错。
- 原始透传项与其字节不可拆分。无法入队时记录 `raw_queue_overflow` 并进入错误恢复；
  不伪造响应。该条件必须由 HIL 压力测试触发并验证原 WiFi 重试后恢复。

## Dependency and Compatibility Policy

- 开发与 CI 固定 ESPHome `2026.7.1`；升级通过独立依赖更新任务完成。
- HaierProtocol 的帧规则、测试向量和模拟器作为兼容基准；运行时不实例化其
  `ProtocolHandler`，因为它拥有主动请求状态机和动态 `std::queue`/`std::map`，不适合
  本代理的固定容量 FIFO。
- hOn/SmartAir2 数据布局以固定 ESPHome tag 的 `hon_packet.h` 和
  `smartair2_packet.h` 为兼容参考；适配器只公开项目自己的稳定接口。
- Python 环境由 `uv` 管理 ESPHome codegen 和测试；设备固件由 ESPHome/PlatformIO 编译。
- 网络上报使用 HTTPS JSON POST；请求 URL、headers/secrets、TLS 验证、连接/请求超时、
  batch 大小和重试退避可配置。
- HTTPS 测试端点只属于自动化测试夹具，不作为可部署接收服务交付。

## Complexity Tracking

无宪法偏离，不需要复杂度例外。
