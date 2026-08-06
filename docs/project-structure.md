# 项目文件结构

## 顶层目录

```text
海尔空调HA代理/
├── components/
│   └── uart_proxy/              # ESPHome 外部组件及设备端 C++ 实现
├── docs/                        # 面向开发、部署和维护的中文技术文档
├── configs/                     # 可直接校验或编译的 ESP32-C3 配置
├── scripts/
│   └── validate.py              # 统一验证入口
├── specs/
│   └── 001-uart-proxy/          # Spec Kit 需求、计划、契约与任务记录
├── tests/
│   ├── config/                  # ESPHome 配置正例和负例
│   ├── hil/                     # 双 USB-UART 硬件在环测试
│   └── host/                    # Native/Unity C++ 单元测试
├── platformio.ini               # Native 测试构建环境
├── pyproject.toml               # uv、ESPHome、pytest、PlatformIO 依赖
├── uv.lock                      # Python 依赖锁文件
└── README.md                    # 项目入口与快速使用说明
```

## 设备端组件

```text
components/uart_proxy/
├── __init__.py                  # YAML schema、跨字段校验、C++ 代码生成
├── climate.py                   # climate 平台 schema 与代码生成
├── sensor.py                    # 数值诊断与 hOn 状态实体
├── text_sensor.py               # 文本诊断与 hOn 枚举/原始状态实体
├── binary_sensor.py             # hOn 只读功能位
├── switch.py                    # hOn 可写布尔功能
├── button.py                    # hOn 清洁动作
├── select.py                    # hOn 精确风向选择
│
├── uart_proxy.h/.cpp            # 双 UART 中继、仲裁和事务总状态机
├── core_types.h                 # 固定容量字节容器、统一命令和状态类型
├── diagnostics.h                # 运行计数器
│
├── frame_codec.h/.cpp           # 海尔帧转义、校验和、CRC、组帧
├── transaction_queue.h          # 固定容量 FIFO 与 WiFi 保留槽
├── interceptor.h/.cpp           # 帧匹配、放行、丢弃和定长修改
│
├── protocol_adapter.h           # 可插拔协议抽象接口
├── adapter_registry.h           # 最多 8 项的静态适配器注册表
├── hon_adapter.h/.cpp           # hOn 静态适配器
├── hon_poll_scheduler.h         # hOn 主动轮询与响应保质期调度
├── smartair2_adapter.h/.cpp     # SmartAir2 静态适配器
│
├── capture_record.h             # 抓包记录、会话和上传批次模型
├── capture_exchange.h           # 双向请求/响应发起方识别状态机
├── capture_ring.h               # 固定 32 槽抓包环
├── capture_manager.h/.cpp       # 抓包切片、批次和重试状态机
├── capture_uploader.h/.cpp      # JSON/Base64/SHA-256 与 HTTP 结果分类
├── http_capture_uploader.h/.cpp # 低优先级 FreeRTOS HTTP(S) worker
│
├── uart_proxy_climate.h/.cpp    # 统一 climate 状态与 ESPHome 实体桥接
├── uart_proxy_hon_entities.h/.cpp # hOn 状态和功能实体桥接
├── uart_proxy_sensor.h/.cpp     # 数值诊断发布
└── uart_proxy_text_sensor.h/.cpp# 文本诊断发布
```

## 设备配置

| 文件 | 用途 |
|---|---|
| `common-esp32-c3.yaml` | 当前 PCB 的公共引脚、WiFi、OTA、日志和 UART 参数 |
| `esp32-c3-capture-only.yaml` | 首次使用：无协议、无 HA、透明中继并抓包上报 |
| `esp32-c3-capture-diagnostics.yaml` | 透明抓包、Web 日志和完整诊断实体 |
| `esp32-c3-hon-with-capture.yaml` | 确认 hOn 后：协议、HA、拦截器和抓包并行观察 |
| `esp32-c3-hon-normal.yaml` | hOn 稳定运行：关闭抓包 |
| `esp32-c3-smartair2.yaml` | 确认 SmartAir2 后的 HA 配置 |

所有可运行配置都只通过 ESPHome `packages` 引用 `common-esp32-c3.yaml`，不会互相引用。
WiFi、OTA 和上传凭据通过同目录 `secrets.yaml` 注入。

## 测试结构

```text
tests/
├── host/
│   ├── test_frame_codec.cpp
│   ├── test_transaction_queue.cpp
│   ├── test_interceptor.cpp
│   ├── test_capture_ring.cpp
│   ├── test_capture_manager.cpp
│   ├── test_capture_upload.cpp
│   ├── test_protocol_adapters.cpp
│   └── test_uart_proxy.cpp
├── config/
│   ├── fixtures/
│   └── test_config_validation.py
└── hil/
    ├── conftest.py
    └── test_dual_uart_proxy.py
```

- `host` 不依赖 ESP32 硬件，验证纯 C++ 状态机和固定容量结构。
- `config` 验证 YAML schema、跨 UART 约束、logger 占用和过滤器合法性。
- `hil` 使用两个 USB-UART 分别模拟空调和原 WiFi 模块。

## 构建与生成关系

```mermaid
flowchart LR
    YAML["configs/*.yaml"] --> Schema["__init__.py / climate.py / sensor.py"]
    Schema --> Generated["ESPHome 生成的 C++"]
    Runtime["components/uart_proxy/*.cpp"] --> Firmware["ESP32-C3 固件"]
    Generated --> Firmware
    HostTests["tests/host"] --> Native["PlatformIO native 测试程序"]
    ConfigTests["tests/config"] --> Schema
```

`.esphome/`、`.platformio/`、`.uv-cache/` 等目录属于本地构建缓存，不是源代码。
