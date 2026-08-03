# 中文技术文档

本目录描述 ESP32-C3 空调 UART 中继的硬件边界、软件结构、运行数据流和扩展方法。
文档以仓库当前实现为准；`specs/` 保存需求、契约和设计决策，本目录面向开发、调试与维护。

## 文档导航

| 文档 | 主要内容 | 适合读者 |
|---|---|---|
| [项目文件结构](project-structure.md) | 目录树、文件职责、构建产物 | 初次接手项目的开发者 |
| [项目架构](architecture.md) | 分层、组件边界、并发与资源策略 | 架构与固件开发者 |
| [运行数据流](data-flow.md) | 透明中继、帧代理、HA 旁路、抓包上传 | 协议分析与联调人员 |
| [类设计](class-design.md) | 核心类图、对象生命周期和依赖方向 | C++ 开发者 |
| [配置项完整参考](configuration-reference.md) | 每个 YAML 字段的类型、默认值、约束和功能 | 配置与部署人员 |
| [配置、刷机与运维](configuration-and-operation.md) | 当前 PCB 引脚、三阶段配置、串口和 OTA | 部署与现场人员 |
| [协议适配器开发](protocol-adapter-development.md) | 静态协议插件接口和接入步骤 | 新协议开发者 |

## 阅读顺序

首次接触项目建议依次阅读：

1. 项目文件结构；
2. 项目架构；
3. 运行数据流；
4. 配置、刷机与运维；
5. 需要新增国内协议时，再阅读协议适配器开发。

## 文档与代码的一致性

- ESPHome YAML 校验和代码生成入口：`components/uart_proxy/__init__.py`
- 运行时总控：`components/uart_proxy/uart_proxy.h/.cpp`
- 当前 PCB 公共配置：`examples/common-esp32-c3.yaml`
- 首次透明抓包配置：`examples/esp32-c3-capture-only.yaml`
- 完整字段约束：`specs/001-uart-proxy/contracts/configuration-schema.md`
- 抓包上报契约：`specs/001-uart-proxy/contracts/capture-envelope.md`

修改核心行为时，应同时检查上述代码、契约和本目录中的相应图表。
