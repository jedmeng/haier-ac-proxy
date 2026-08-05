# Quickstart Validation Guide

本指南描述实现完成后的可复现验证流程，不包含完整实现代码。

## 1. Prerequisites

- 当前 ESP32-C3 PCB，或用于 HIL 的 ESP32-C3 开发板。
- 两个确认逻辑电平兼容的 UART 端点：真实空调/原 WiFi 模块，或两个 USB-UART 适配器。
- Python 3.12+、`uv`。
- Home Assistant 与 ESPHome Device Builder（HA 验证阶段）。

安全要求：

- ESP32-C3 GPIO 只按 3.3 V 逻辑设计；未测量确认前不得直接连接未知空调接口。
- 所有设备必须共地。
- 外部模块的 5 V 供电线不得接到 ESP32-C3 GPIO。
- 首批 PCB 使用 GPIO1/2 连接空调、GPIO4/19 连接原 WiFi；更换硬件时必须重新核对。
- GPIO19 与原生 USB D+ 冲突，因此首批 PCB 固件必须禁用硬件日志。
- 首批 PCB 手工 UART 下载时还需确保 GPIO8 为高、GPIO9 为低，并使用 3.3 V USB-TTL。
- 固件抓包时间是 UART 驱动观察时间，不是逐 byte 硬件时间戳；需要判定电平、波特率、
  毛刺或亚毫秒帧间隔时，应并联逻辑分析仪，不可只依赖网络上报记录。

## 2. Install the pinned toolchain

```bash
uv sync --dev
uv run esphome version
```

Expected:

```text
Version: 2026.7.1
```

## 3. Stage 1: transparent relay with capture

首次连接国内机型时使用不配置协议、拦截器和 climate 的抓包示例：

```bash
uv run esphome config configs/esp32-c3-capture-only.yaml
uv run esphome compile configs/esp32-c3-capture-only.yaml
```

该配置启用透明中继和抓包，不创建协议适配器、拦截器或 HA climate。把示例 HTTPS URL
和 Authorization secret 填写为实际上报接口；接口不可用时透明中继仍必须工作。

## 4. Capture and identify the protocol

1. 刷入 capture-only 固件，保持原 WiFi 模块和空调按原方式连接。
2. 明确开始一个带机型/工况标签的新会话。
3. 使用原厂 App/遥控器依次执行开关、模式、温度、风速和摆风，每次动作间保留可辨识间隔。
4. 同时保留正常周期轮询和至少一次断网/重连样本。
5. 在外部接口确认已收到完整序号范围，停止会话。
6. 使用项目外部工具离线分析接口保存的数据，判断 hOn、SmartAir2、ambiguous 或 unknown。

本项目不提供 HTTP 接收服务、数据持久化或离线分析命令。分析结论不充分时不得配置已知
协议控制能力。

## 5. Stage 2: verified control with capture

离线确认协议后配置对应 adapter、filters 和 climate，同时保持抓包开启。例如 hOn：

```bash
uv run esphome config configs/esp32-c3-hon-with-capture.yaml
uv run esphome compile configs/esp32-c3-hon-with-capture.yaml
```

这一阶段用于观察真实拦截、HA 旁路事务、响应归属和原厂 App 共存情况。抓包固定记录实际
跨过代理的 wire 数据，并用 `initiator`、`role` 和 `exchange_sequence` 表达请求/响应；
抓包分类结果不参与任何功能判定。

## 6. Stage 3: normal use without capture

观察稳定后只关闭抓包，保留 adapter、filters 和 climate：

```bash
uv run esphome config configs/esp32-c3-hon-normal.yaml
uv run esphome compile configs/esp32-c3-hon-normal.yaml
```

Stage 2 与 Stage 3 对相同输入必须产生相同 UART、拦截器和 HA 结果。

SmartAir2 配置也必须通过：

```bash
uv run esphome config configs/esp32-c3-smartair2.yaml
```

Run negative schema tests:

```bash
uv run pytest tests/config -q
```

Expected failures include duplicate UART IDs, business-UART logger use, undersized RX buffers, invalid
filter masks, queue reservation conflicts, and filters/climate without a protocol adapter.

## 7. Run host tests

```bash
uv run pio test -e native
```

Required suites:

- frame separator/escaping/checksum/CRC vectors
- valid, invalid, fragmented, concatenated and 512-byte boundary input
- fixed FIFO ordering and reserved-slot admission
- transaction timeout and ambiguous response behavior
- first-match interceptor ordering
- hOn/SmartAir2 state observation and climate command generation
- fake third-party adapter registration without core changes
- request/response initiator、direction、exchange sequence、timestamp 和 gap preservation
- HTTPS JSON body、headers、TLS 配置和超时状态分类
- 相同 batch ID/payload 重试与 gap 标记
- capture on/off equivalence for relay, interception, bypass and HA state

All tests must pass with heap-allocation assertions enabled for steady-state receive paths.

## 8. Reference wiring

```text
ESP32-C3 / level shifter       Air conditioner
GPIO1 (AC UART TX)   ────────> RX_AC
GPIO2 (AC UART RX)   <──────── TX_AC
GND                    ─────── GND

ESP32-C3 / level shifter       Original WiFi module
GPIO4  (WiFi UART TX) ───────> RX_WIFI
GPIO19 (WiFi UART RX) <─────── TX_WIFI
GND                    ─────── GND

GPIO20/21 3.3 V fly wires ──── USB-TTL (first flash)
Hardware logger ────────────── Disabled because GPIO19 is in use
```

不要仅依靠线色判断 TX/RX/VCC/GND。
首批 PCB 的详细飞线和 OTA 步骤见 `docs/configuration-and-operation.md`。

## 9. Hardware-in-the-loop

将两个 USB-UART 适配器分别接到 air 和 factory-WiFi 端：

```bash
HIL_STREAM_BYTES=4096 \
HIL_WIFI_PORT=/dev/tty.usbserial-wifi \
HIL_AC_PORT=/dev/tty.usbserial-air \
uv run pytest tests/hil -m hil -q
```

脚本会实时显示端口身份、测试方向、接线目标、收发字节数、有效线速和超时原因，不需要增加
`-s`。默认每方向发送 4096 bytes；9600 baud、8N1 下理论耗时约 4.27 秒，并要求有效吞吐率
至少达到理论载荷上限 960 B/s 的 85%。测试还会监听并拒绝代理产生的多余字节。HIL 期间应
关闭 UART 原始 payload 日志，避免日志流量干扰测试。

设置 `HIL_ITERATIONS=5` 或追加 `--hil-iterations 5`，可让每个方向分别测试 5 组不同数据；
每一轮都会显示为独立的 pytest case。

HIL acceptance:

1. 两个串口都能打开，并且分别对应 WiFi 侧和空调侧适配器。
2. 未配置协议时，WiFi→空调和空调→WiFi 各传输 4096 个确定性伪随机 bytes。
3. 两个方向的内容和顺序 100% 一致，没有丢失、修改或额外产生的 byte。
4. 每个方向的有效吞吐率不低于 9600 baud、8N1 理论载荷上限的 85%。
5. 首字节等待、传输中途停滞和整体超时都能形成明确、无调用栈的失败报告。

这组检查属于短时功能验收，不包含长时间 soak、队列满载、网络故障注入或协议压力测试。

## 10. Home Assistant validation

1. 刷入 hOn 或 SmartAir2 示例。
2. 保持原 WiFi 模块连接，等待其完成正常状态轮询。
3. 确认 climate 从 `not ready` 转为 available。
4. 依次测试 power、mode、target temperature、fan、swing 和适配器支持的 preset。
5. 确认不支持的 capability 不出现在 traits 中。
6. 确认设备没有 raw UART/custom command service。
7. 查看 queue depth、timeouts、filter hits 和 last error。

## 11. Evidence to retain

- 三阶段示例的 `esphome config` 和 compile 输出。
- Native/pytest/HIL 测试报告。
- HIL 接线照片及逻辑电平测量。
- 30 分钟 soak test 计数器前后快照。
- ESP32-C3 reset reason 和无 watchdog reset 证明。
- 已知空调型号、原 App 类型、选定 adapter 和 UART 参数。
- 测试端点观察到的 HTTPS headers/body、序号范围、batch ID 和 gap 统计。
- 外部离线分析结论及其到显式 adapter 选择的人工确认记录。
