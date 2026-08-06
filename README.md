# Haier UART Proxy for ESPHome

一个面向海尔空调的 ESPHome 外部控制组件。它将 ESP32-C3 串接在空调主板与原厂 WiFi
模块之间，在保留原厂 App 控制的同时，把空调接入 Home Assistant，实现本地状态同步与
开关、模式、温度、风速、摆风控制。

> [!WARNING]
> 本项目直接连接空调主板，接线或逻辑电平错误可能损坏空调、原厂 WiFi 模块或 ESP32-C3。
> 通电前必须确认 TX/RX、GND 和接口电压。ESP32-C3 GPIO 按 3.3 V 逻辑设计，未知 5 V UART
> 不得直连。

版本 `0.1.0` 属于实验性项目。当前内置 hOn 和 SmartAir2 协议适配器，其实现基于公开
协议资料，不能据此推定具体机型兼容。使用前应确认空调协议与适配器匹配。

## 主要功能

- 提供标准 Home Assistant `climate` 实体，无需暴露原始 UART 命令服务。
- 支持开关、目标温度、运行模式、风速和水平/垂直摆风控制。
- 从空调与原厂 WiFi 的正常通信中同步当前温度、目标温度和运行状态。
- Home Assistant 与原厂 WiFi 共享受控事务队列，尽量保持原厂 App 与 HA 同时可用。
- 内置 hOn 和 SmartAir2 协议适配器，并提供第三方适配器注册接口。
- 使用固定容量 FIFO 和原厂 WiFi 保留槽，避免 HA 命令挤占原厂控制链路。
- 未配置协议时保持双向透明中继，不修改未知、损坏或不完整数据。
- 提供过滤规则、诊断实体和可选 UART 数据采集等高级调试能力。
- hOn 可主动轮询常规状态、扩展状态、管理信息和告警；原 WiFi 的新鲜响应会自动抑制重复查询。

## Home Assistant 控制能力

协议适配器就绪后，组件向 Home Assistant 暴露标准空调实体：

| 类别 | 支持能力 |
|---|---|
| 电源 | 开机、关机 |
| 运行模式 | 自动、制冷、制热、除湿、送风 |
| 温度 | 目标温度 16–30 °C，步进 0.5 °C；同步当前温度 |
| 风速 | 自动、低、中、高 |
| 摆风 | 关闭、垂直、水平、水平与垂直 |
| hOn 预设 | 强力、睡眠、十度恒温 |
| 状态 | 同步电源、模式、目标温度、当前温度、风速和摆风状态 |

hOn 适配器还可按需发布完整状态块：温湿度、空气质量、PM2.5、甲醛、VOC、CO₂、
功率、盘管和室外温度、压缩机与电子膨胀阀、告警、清洁、网络及协议保留数据。
可操作项包括显示、健康、静音和蜂鸣开关，自清洁、杀菌清洁和清洁计时清零按钮，以及
精确的纵向/横向风向选择器。完整配置见
[`configs/esp32-c3-hon-with-capture.yaml`](configs/esp32-c3-hon-with-capture.yaml)。

组件会被动观察原厂通信并维护空调状态。除独立开关命令外，温度、模式、风速和摆风控制
通常需要先收到一帧有效的原厂状态模板；在状态尚未可信时，`climate` 会保持未就绪，避免
根据猜测构造控制帧。

Home Assistant 命令与原厂 WiFi 请求进入同一固定容量 FIFO，并严格串行发送到空调。
队列为原厂 WiFi 预留槽位；HA 侧繁忙时会拒绝新命令，而不是覆盖、插队或破坏原厂事务。

## 工作方式

```text
Home Assistant ──标准 climate 命令──┐
                                    v
原厂 WiFi ──请求──> ESP32-C3 UART Proxy ──请求──> 空调主板
原厂 WiFi <─响应── ESP32-C3 UART Proxy <──响应── 空调主板
                               │
                               ├── 状态同步与诊断实体
                               └── 可选 UART 数据采集
```

推荐部署流程：

1. **确认协议**：已知设备使用 hOn 或 SmartAir2 时直接选择对应适配器；未知机型先保持
   透明中继，必要时再使用可选数据采集功能辅助判断。
2. **启用控制**：配置 `protocol` 和 `climate`，等待组件从原厂通信中同步到可信状态。
3. **验证共存**：依次在 Home Assistant 和原厂 App 中测试开关、模式、温度、风速与摆风，
   确认双端状态一致。
4. **稳定运行**：保留控制与必要诊断实体，关闭不再需要的数据采集和调试配置。

无法可靠判断协议时，应继续使用透明模式，不要猜测适配器。

## 硬件要求

- 一块 ESP32-C3 开发板或自定义 PCB；
- 两组可用的硬件 UART；
- 与空调接口匹配的电平转换和供电方案；
- 首次刷机所需的 USB-TTL 或板载下载接口；
- 如需定位电平、波特率、毛刺或亚毫秒时序问题，建议使用逻辑分析仪。

本仓库示例对应首批 PCB：

| 用途 | ESP32-C3 TX | ESP32-C3 RX |
|---|---:|---:|
| 空调主板 UART | GPIO1 | GPIO2 |
| 原厂 WiFi UART | GPIO4 | GPIO19 |

GPIO19 与 ESP32-C3 原生 USB D+ 冲突，因此这些示例禁用了硬件日志。GPIO2、GPIO8、GPIO9
涉及启动绑带；更换硬件或引脚时必须重新核对 ESP32-C3 数据手册。详细接线与首次刷机说明见
[配置、刷机与运维](docs/configuration-and-operation.md)。

## 软件要求

- Python 3.12–3.14；
- [`uv`](https://docs.astral.sh/uv/)；
- ESPHome 2026.7.1（已由项目依赖固定）；
- PlatformIO 6.1.19（开发和测试使用）。

## 快速开始

### 1. 获取代码并安装开发环境

```bash
git clone https://github.com/jedmeng/haier-ac-proxy.git
cd haier-ac-proxy
uv sync --dev
uv run esphome version
```

预期 ESPHome 版本为 `2026.7.1`。

### 2. 选择控制示例

设备协议已确认时，直接从对应的正常运行配置开始。以 hOn 为例：

```bash
cp configs/esp32-c3-hon-normal.yaml configs/local-device.yaml
```

SmartAir2 设备改用 `configs/esp32-c3-smartair2.yaml`。如果协议未知，请先使用
`configs/esp32-c3-capture-only.yaml` 保持透明中继；数据采集只是辅助协议判断的可选手段。

编辑本地配置前至少完成以下事项：

- 填写实际使用的 WiFi 和 OTA 配置；
- 按实际 PCB 修改 UART 引脚、波特率和电平说明；
- 确认 `protocol` 与设备实际协议一致；
- 按需调整 Home Assistant 实体名称和诊断实体；
- 不要把真实密码、Token 或包含真实设备数据的本地配置提交到 Git。

推荐把敏感值保存在 ESPHome `secrets.yaml` 中，并在配置里使用 `!secret`：

```yaml
wifi:
  ssid: !secret wifi_ssid
  password: !secret wifi_password

ota:
  - platform: esphome
    password: !secret ota_password
```

根目录和 `configs/` 下的 `secrets.yaml` 均已被 Git 忽略。

### 3. 校验、编译与刷机

```bash
uv run esphome config configs/local-device.yaml
uv run esphome compile configs/local-device.yaml
uv run esphome run configs/local-device.yaml
```

连接真实空调前，先在断电状态复核接线，并测量 UART 逻辑电平。完整的分阶段验收流程见
[Quickstart Validation Guide](specs/001-uart-proxy/quickstart.md)。

## 在其他 ESPHome 配置中引用

可直接从 GitHub 引用本组件：

```yaml
external_components:
  - source: github://jedmeng/haier-ac-proxy@main
    components:
      - uart_proxy
```

发布稳定版本后，建议将 `main` 替换为具体 release tag，以避免后续改动影响现有设备。
本地开发可继续使用：

```yaml
external_components:
  - source:
      type: local
      path: ../components
```

全部配置字段、默认值和约束见
[配置项完整参考](docs/configuration-reference.md)。

## 配置示例

| 场景 | 示例 |
|---|---|
| hOn：Home Assistant 控制 | [`configs/esp32-c3-hon-normal.yaml`](configs/esp32-c3-hon-normal.yaml) |
| SmartAir2：Home Assistant 控制 | [`configs/esp32-c3-smartair2.yaml`](configs/esp32-c3-smartair2.yaml) |
| hOn：控制验证与高级诊断 | [`configs/esp32-c3-hon-with-capture.yaml`](configs/esp32-c3-hon-with-capture.yaml) |
| 未知协议：透明中继与协议分析 | [`configs/esp32-c3-capture-only.yaml`](configs/esp32-c3-capture-only.yaml) |

协议确认后的最小结构如下：

```yaml
uart_proxy:
  id: haier_proxy
  ac_uart_id: ac_uart
  wifi_uart_id: factory_wifi_uart
  protocol: hon
  capture:
    enabled: false

climate:
  - platform: uart_proxy
    uart_proxy_id: haier_proxy
    name: Haier Air Conditioner
```

`protocol` 必须与设备实际协议一致。配置完成后，先等待 `climate_readiness` 变为 `ready`，
再从 Home Assistant 下发温度、模式、风速或摆风命令。

## 安全与可选诊断采集

正常控制不依赖数据采集功能。`capture` 主要用于识别未知协议或排查通信问题，默认可关闭。

### 本地抓包接收服务器

仓库提供了一个只依赖 Python 标准库的简易接收服务器。它接收固件的 schema v2 HTTP
上报，校验批次摘要和 Haier 帧完整性，解析常见 hOn 状态、告警、网络状态及管理帧；
无法识别或校验失败的数据会打印完整十六进制原文。解析输出使用设备记录的
`monotonic_us`：每条记录显示设备启动后的时间，以及相对本次交换首条记录的 `delta`。
该时间不受批量上传、网络重试或服务器时钟影响，也不等同于现实日期时间。

```text
──────────────── EX 12 · Wi-Fi 发起 · 完成 ─────────
00:16:18.787 wifi>ac seq=9787 ...
00:16:18.789 delta=+2ms ac>wifi seq=9789 ...
```

```bash
uv run python scripts/capture_server.py --port 8080
```

随后把设备配置中的地址改为服务器所在电脑的局域网 IP，例如：

```yaml
capture:
  enabled: true
  upload:
    enabled: true
    url: http://192.168.1.10:8080/v2/uart-exchanges
```

如果设备配置了 `Authorization`，服务器可要求完全相同的值：

```bash
uv run python scripts/capture_server.py \
  --authorization "Bearer replace-me"
```
启用后，UART 数据可能包含设备标识、网络配置或使用习惯等敏感字段。

- 将 WiFi 密码、OTA 密码及可选上传凭据保存到 `secrets.yaml`；
- `capture.log: true` 会按完整 Haier wire frame 将 UART 数据以十六进制写入 INFO 日志；
  Web 日志同样可见，无法组帧的数据会在超时后标为 `raw`；
- `capture.log_mode` 可设为 `full`（默认，保留协议与事务详情）或 `compact`（仅保留交互、
  方向、长度、帧类型和非空 payload）；
- 跨越不可信网络采集时，使用受信任的 HTTPS 接收端并保持证书验证开启；HTTP 仅适合受控网络；
- 不要在公开 Issue、Discussion 或日志中粘贴未经脱敏的 UART 数据；
- 分享样本前删除设备序列号、MAC、SSID、Token、内网地址和可识别个人使用习惯的数据；
- 一旦凭据被提交或公开，应立即撤销或轮换；仅从最新文件删除并不能清除 Git 历史；
- `.pio/`、`.platformio/`、`.esphome/`、`.venv/`、缓存、固件和本地 HIL 运行目录不得提交。

如发现安全漏洞，优先使用仓库的 GitHub Private Vulnerability Reporting 或 Security
Advisory 私下报告，不要先创建包含利用细节或真实凭据的公开 Issue。

## 开发与测试

运行默认验证：

```bash
uv run python scripts/validate.py
```

额外编译全部 ESP32-C3 示例：

```bash
uv run python scripts/validate.py --compile
```

也可分别运行：

```bash
uv run pio test -e native
uv run pytest tests/config -q
```

连接两个 USB-UART 后，可运行硬件在环测试：

```bash
HIL_STREAM_BYTES=4096 \
HIL_WIFI_PORT=/dev/tty.usbserial-wifi \
HIL_AC_PORT=/dev/tty.usbserial-air \
uv run pytest tests/hil -m hil -q
```

测试会直接显示识别到的适配器、逻辑方向、对应 GPIO、收发进度、耗时、吞吐率和多余字节数。
失败时只显示故障类型及关联数据，不输出 Python 调用栈。默认每个方向连续传输 4096 bytes，
在 9600 baud、8N1 下理论耗时约 4.27 秒；这用于验证满线速功能，不属于长时间压力测试。
测试要求有效吞吐率至少达到理论载荷上限 960 B/s 的 85%。

如需测试多组不同数据，设置 `HIL_ITERATIONS`。例如每个方向测试 5 组、每组 4096 bytes：

```bash
HIL_ITERATIONS=5 \
HIL_STREAM_BYTES=4096 \
HIL_WIFI_PORT=/dev/cu.usbserial-wifi \
HIL_AC_PORT=/dev/cu.usbserial-ac \
uv run pytest tests/hil -m hil -q
```

每轮会使用不同的确定性伪随机内容，并作为独立 pytest case 展示。也可以使用命令行参数
`--hil-iterations 5`；环境变量和命令行参数同时存在时，以命令行参数为准。

硬件在环测试会操作串口设备，不应连接真实空调运行测试语料。测试时应关闭 UART 原始
payload 日志，避免大量 INFO 日志干扰吞吐。详细测试条件和验收标准见
[Quickstart Validation Guide](specs/001-uart-proxy/quickstart.md)。

## 文档

- [技术文档导航](docs/README.md)
- [项目架构](docs/architecture.md)
- [运行数据流](docs/data-flow.md)
- [配置项完整参考](docs/configuration-reference.md)
- [配置、刷机与运维](docs/configuration-and-operation.md)
- [协议适配器开发](docs/protocol-adapter-development.md)
- [需求、计划与接口契约](specs/001-uart-proxy/)

`specs/` 是项目设计与行为契约的一部分，建议与源码一起版本管理。它有助于解释安全边界、
资源上限、配置校验和实现决策，但不代表所有规划项都已在特定硬件上完成验证；实际能力以
当前代码、测试结果和发布说明为准。

## 参与贡献

欢迎通过 Issue 和 Pull Request 提交问题、文档改进、测试用例及新的协议适配器。提交前请：

1. 确认改动不会破坏未配置协议时的透明中继行为；
2. 为行为变更补充或更新测试；
3. 同步修改相关文档和 `specs/` 契约；
4. 运行 `uv run python scripts/validate.py`；
5. 确认提交中不含真实凭据、设备数据、生成固件或本地构建产物。

新增协议适配器的接口和边界见
[协议适配器开发](docs/protocol-adapter-development.md)。

## 已知限制

- hOn 和 SmartAir2 的实现不能覆盖或确认所有地区、年份和型号。
- 空调完整控制依赖协议匹配，并通常需要先从原厂通信中取得可信状态模板。
- 原厂 App 和 Home Assistant 可共享链路，但不能突破固定事务队列和单活动事务约束。
- 可选采集功能只提供上传端，不包含接收服务、存储或自动协议识别工具。
- 自动化测试不能替代真实硬件上的电平测量、长时间压力测试和 Home Assistant 现场验收。

## 许可证与免责声明

本项目采用 [MIT License](LICENSE)。

本项目是非官方社区项目，与海尔（Haier）、ESPHome 或 Home Assistant 项目及其权利人没有
隶属、赞助或认可关系。相关名称和商标归各自权利人所有。使用者应自行评估硬件安全、设备
保修、协议兼容性、数据合规和部署风险。
