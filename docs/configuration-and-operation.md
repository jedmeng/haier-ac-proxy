# 配置、刷机与运维

## 当前 PCB 引脚

依据当前已生产电路板：

| 逻辑通道 | ESP32-C3 引脚 | 模组原生功能 | 原理图网络 |
|---|---:|---|---|
| 空调 TX | GPIO1 | GPIO Matrix | TX1 → U3 → RX_AC |
| 空调 RX | GPIO2 | GPIO Matrix / strapping | TX_AC → U2 → RX1 |
| 原 WiFi TX | GPIO4 | GPIO Matrix | TX2 → U3 → RX_WIFI |
| 原 WiFi RX | GPIO19 | GPIO Matrix / USB D+ | TX_WIFI → U2 → RX2 |
| 下载控制 | GPIO9 | strapping | DL，按键下拉 |
| ROM 串口下载 | GPIO20/21 | U0RXD/U0TXD | 首次刷机飞线，不属于 UART_AC |
| 运行日志 | 禁用 | — | GPIO19 与原生 USB 冲突 |

公共配置使用上述映射：

```yaml
logger:
  baud_rate: 0
  level: INFO

uart:
  - id: ac_uart
    tx_pin: GPIO1
    rx_pin: GPIO2
    baud_rate: 9600

  - id: factory_wifi_uart
    tx_pin: GPIO4
    rx_pin: GPIO19
    baud_rate: 9600
```

U2/U3 的外部侧为 5 V 逻辑，ESP32 侧为 3.3 V。UART_AC 实际连接 GPIO1/2，不能进入
ESP32-C3 ROM 串口下载器。手工首次下载必须直接飞线连接 GPIO20/21 的 3.3 V 侧，不要把
5 V UART 直接接到 ESP32。

## 首次串口刷机

建议使用 3.3 V USB-TTL：

```text
USB-TTL TX  -> GPIO20 / U0RXD
USB-TTL RX  <- GPIO21 / U0TXD
USB-TTL GND -> PCB GND
GPIO9       -> GND（复位或上电采样）
GPIO8       -> 3.3V（当前首批 PCB 的可靠下载飞线）
```

刷机时断开空调，避免空调与 USB-TTL 同时驱动 UART。进入下载模式后执行：

```bash
UV_CACHE_DIR=.uv-cache uv run esphome run \
  configs/esp32-c3-capture-only.yaml \
  --device /dev/cu.usbserial-xxxx \
  --no-logs
```

首次固件必须配置正确的 WiFi 和 OTA 密码，否则后续仍需再次飞线。

首次刷入完成并移除 GPIO20/21 飞线后，固件运行时会通过 GPIO1/2 使用 UART_AC；刷机针脚
与正常业务针脚是两组不同连接。

## OTA

示例已启用 ESPHome OTA：

```yaml
ota:
  - platform: esphome
    password: "replace-me-ota-password"
```

部署配置应使用强密码，正式项目建议使用 `secrets.yaml`。OTA 更新命令：

```bash
UV_CACHE_DIR=.uv-cache uv run esphome run \
  configs/esp32-c3-capture-only.yaml \
  --device haier-uart-capture.local \
  --no-logs
```

也可以用固定 IP 替代 `.local` 名称。OTA 与重启期间 UART 中继会短暂中断；WiFi 配置错误、
Flash 损坏或设备无法联网时仍需串口救援。

## 三阶段配置

### 阶段一：首次透明抓包

使用 `esp32-c3-capture-only.yaml`：

- 不设置 `protocol`；
- 不配置 filters；
- 不创建 climate；
- 开启透明转发，并将抓包同时输出到 INFO 日志和 HTTP(S) 接口。

### 阶段二：协议确认后的联合观察

离线确认协议后选择 hOn、SmartAir2 或新增第三方适配器，再启用：

- `protocol`；
- 必要的 filters；
- Home Assistant climate；
- 抓包继续开启，用于验证解释结果。

### 阶段三：稳定运行

确认长期稳定后关闭 `capture.enabled`，保留透明共存、协议适配、拦截和 HA。

## 配置安全检查

ESPHome 配置层会拒绝：

- 空调和 WiFi 引用同一个 UART；
- UART 缺少 TX 或 RX；
- RX buffer 小于 512 bytes；
- 两组 UART 复用同一个 GPIO；
- logger 使用业务 UART；
- 抓包上传已开启但没有合法的绝对 HTTP(S) URL；
- GPIO19 使用原生 USB 日志而不是显式禁用硬件日志；
- 未配置协议却配置 filters；
- 开启抓包却没有上传地址；
- 非 HTTP(S) 上报地址；
- HA 保留槽数量不小于队列容量。

## 验证命令

```bash
UV_CACHE_DIR=.uv-cache uv run python scripts/validate.py
```

额外编译所有 ESP32-C3 示例：

```bash
UV_CACHE_DIR=.uv-cache uv run python scripts/validate.py --compile
```

真实空调接入前还应完成电平测量、双向持续通信和断网场景测试。
