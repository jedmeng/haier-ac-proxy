# Research: ESP32-C3 UART 中继

## 1. ESP32-C3 UART 与日志资源

**Decision**: UART0 和 UART1 全部用于两条业务链路。通用硬件可将日志放到 USB
Serial/JTAG；首批 PCB 因 GPIO19 被 WiFi RX 占用而禁用硬件日志。

**Rationale**: ESP32-C3 只有两个硬件 UART 控制器；ESPHome 在 ESP32 上使用硬件 UART。
ESPHome 对 ESP32-C3 的默认日志接口是 USB Serial/JTAG，因此通常无需牺牲 UART0。首批
PCB 的 GPIO19 同时是 USB D+，不能一边作为业务 UART RX 一边使用原生 USB。GPIO 通过矩阵
路由，实际业务引脚由 `uart:` 配置决定。

**Excluded configurations**:

- 一个硬件 UART 加软件 UART：C3/ESPHome 没有必要，且会降低高负载可靠性。
- UART0 记录日志：会与业务链路争用，违反宪法。
- 首批 PCB 的 GPIO19 用于 WiFi RX，硬件日志保持禁用状态。
- 直接采用 UART0 默认 GPIO20/21：可用但不作为通用默认，避免与刷机和特定开发板冲突。

**Sources**:

- [ESP-IDF ESP32-C3 UART：两个控制器](https://docs.espressif.com/projects/esp-idf/en/v4.3-rc/esp32c3/api-reference/peripherals/uart.html)
- [ESPHome UART 配置](https://esphome.io/components/uart/)
- [ESPHome Logger：ESP32-C3 默认 USB Serial/JTAG](https://esphome.io/components/logger/)

## 2. ESPHome 外部组件形态

**Decision**: 使用一个顶层 `uart_proxy` hub 加 `climate`、`sensor`、`text_sensor` 平台，
Python 侧负责严格配置校验和 C++ codegen，C++ `Component::loop()` 负责非阻塞运行时。

**Rationale**: ESPHome 官方外部组件机制支持本地和 Git 源；组件标准结构要求
`CONFIG_SCHEMA`/`to_code`，并提供 final validation 检查其他 UART 和 logger 配置。

**Excluded configurations**:

- YAML lambda/`includes`：缺少完整配置校验、复用和测试边界。
- 修改 ESPHome fork：维护和升级成本高。
- 直接实例化内置 `haier` climate：它独占单一 UART 并主动执行初始化状态机，无法保留
  原 WiFi 模块或实现双 UART 中间人。

**Sources**:

- [ESPHome External Components](https://esphome.io/components/external_components/)
- [ESPHome Component Architecture](https://developers.esphome.io/architecture/components/)
- [ESPHome Architectural Overview](https://developers.esphome.io/architecture/overview/)

## 3. ESPHome 版本与工具环境

**Decision**: 可复现基线固定为 ESPHome 2026.7.1，Python 3.12+ 环境由 `uv` 管理，
ESP32-C3 使用 ESP-IDF framework。

**Rationale**: ESPHome 2026.7.1 是规划时的稳定 PyPI 版本，并声明 Python >=3.12。固定版本
避免外部组件被内部 API 变化破坏；C3/ESP-IDF 是 ESPHome 官方编译测试组合。

**Excluded configurations**:

- 跟随 `latest`：不可复现。
- Arduino framework：不在支持矩阵内。
- 复制完整 ESPHome 仓库开发：本项目只需外部组件，不需要上游 monorepo。

**Sources**:

- [ESPHome 2026.7.1 on PyPI](https://pypi.org/project/esphome/)
- [ESPHome component test configurations](https://developers.esphome.io/architecture/ci/component_tests/)

## 4. Haier 传输层与运行时复用边界

**Decision**: 实现固定容量、无稳态堆分配的兼容帧编解码器；HaierProtocol 用作协议参考、
测试向量和交叉验证，不直接使用 `ProtocolHandler`。

**Rationale**:

- SmartAir2 与 hOn 共享 Haier 传输帧结构，命令语义不同。
- 上游传输支持分隔符、长度、checksum、可选 CRC-16/ARC 和 `0xFF 0x55` 转义。
- 上游 `ProtocolHandler` 自带主动请求/应答状态机，并使用动态 `std::map`、`std::queue`；
  `HaierFrame` 也为 payload 动态分配。代理需要自己的跨来源 FIFO 和固定容量内存。
- 兼容编码器使用 512-byte wire buffer，覆盖上游最大逻辑帧和最坏转义增长。

**Excluded configurations**:

- 直接用 `ProtocolHandler`：会产生第二套队列/事务所有权，难以保证 FIFO 与响应归属。
- fork HaierProtocol：增加长期同步负担，不属于项目依赖结构。
- 只按固定偏移透传：无法安全处理 CRC、转义和协议插拔。

**Sources**:

- [HaierProtocol repository and frame reference](https://github.com/paveldn/HaierProtocol)
- [ESPHome Haier component source API](https://api-docs.esphome.io/haier__base_8h_source)
- [ESPHome Haier climate documentation](https://esphome.io/components/climate/haier/)

## 5. hOn/SmartAir2 适配器策略

**Decision**: 公共 `ProtocolAdapter` 契约之上提供 `HonAdapter` 与 `Smartair2Adapter`。
协议配置可以省略，此时核心执行双向纯透明中继；用户离线分析抓包后显式选择适配器。
第三种协议通过注册表加入，不修改中继核心。抓包是否开启与适配器是否选择无关。

**Rationale**: 保留原 WiFi 模块意味着代理不应在启动时同时运行第二套 Haier 初始化状态机。
被动影子状态能复用原厂握手和能力发现；HA 指令只有在适配器具备足够状态时才入队，否则
报告 `NOT_READY`。ESPHome 内置 Haier 代码为两种协议分别提供 packet 布局和 climate 映射，
可作为固定版本兼容参考。

**Excluded configurations**:

- 启动后主动完成第二次握手：可能与原 WiFi 初始化竞争。
- 自动猜测 hOn/SmartAir2 并直接启用：误判可能生成有效 CRC 但错误语义的控制帧。
- 将协议判断写进代理核心：违反可插拔要求。

## 6. 双向转发与响应选择性门控

**Decision**:

- WiFi→空调始终帧级缓存。
- 空调→WiFi 默认流式转发并旁路解析。
- HA 事务活动期间，空调→WiFi 暂时帧级门控；仅消费适配器明确匹配的 HA 响应，其他数据
  原样转发给原 WiFi。

**Rationale**: 如果 HA 响应仍流式送达原 WiFi，就无法满足响应所有权要求；如果空调方向
始终帧级缓存，又会无必要地改变原厂返回时序。选择性门控只在必要窗口改变路径。

**Excluded configurations**:

- 空调→WiFi 永久帧转发：实现简单，但无必要延迟全部原厂响应。
- HA 响应同时广播给原 WiFi：可能使其状态机收到未请求响应。
- 按时间窗口盲目消费：无法区分主动上报和旁路响应。

## 7. FIFO、超时和溢出

**Decision**: 8 项固定 FIFO、2 个 WiFi 保留槽；默认组帧 500 ms、响应 500 ms、未知透传
保护 250 ms。FIFO 按完成帧/HA 操作到达时间排序，不在活动事务中插入字节。

**Rationale**: 8 个 512-byte 槽约占 4 KiB，足以吸收典型短突发且保持 C3 内存余量。保留
WiFi 槽可减少 HA 自动化挤占原厂通信。队列满时丢弃最新 WiFi 完整帧比覆盖、重排或与当前
事务交错更可预测，且原模块通常能通过自身超时重试恢复。

**Excluded configurations**:

- 动态队列：失去内存上限。
- HA/原 WiFi 独立队列：无法保持用户选择的全局 FIFO。
- 满队列直接绕过：会与当前事务字节交错。

## 8. 拦截规则模型

**Decision**: 规则按 `priority` 升序、同优先级按 YAML 声明顺序匹配；第一条匹配规则终止
求值。匹配字段限于 `frame_type`、`subcommand` 和带 mask 的 payload 区间；动作是
`pass`、`drop` 或定长 `modify`。payload 长度保持不变。

**Rationale**: 定长修改覆盖温度、模式、功能位等主要策略场景，并避免重新解释协议结构。
所有修改经过适配器重新编码，统一重算 length/checksum/CRC/转义。

**Excluded configurations**:

- 所有匹配规则链式执行：冲突和最终结果难以解释。
- 插入或删除 payload：需要命令级结构规则，不属于定长过滤器能力。
- 任意 C++ lambda：不能从 YAML 静态校验，且破坏安全边界。

## 9. Home Assistant 实体

**Decision**: 公开一个标准 `climate` 实体、数值诊断 sensors 和枚举/错误 text sensors；
不注册原始发送 service。traits 来自配置允许集合与适配器已确认能力的交集。

**Rationale**: 标准实体满足日常自动化，诊断实体提供超时/溢出/过滤命中证据。禁止原始
发送减少绕过协议校验的风险。

**Excluded configurations**:

- 原始 bytes service：绕过协议完整性与能力校验。
- 直接复用内置 `HaierClimateBase`：类与 UART/主动协议状态机耦合且派生类为 `final`。
- 只发布状态不控制：不满足旁路控制需求。

## 10. 测试分层

**Decision**:

1. Native C++：帧编解码、转义、CRC、FIFO、超时、拦截器和适配器。
2. Python/ESPHome：YAML schema、最终交叉配置校验、C3/ESP-IDF 编译。
3. HIL：两个 USB-UART 端点模拟原 WiFi/空调，覆盖双向满速、FIFO、掉网和恢复。

**Rationale**: 纯状态机测试快速穷举边界；ESPHome 编译验证 codegen；只有 HIL 能证明真实
UART 驱动、调度和线速行为。

**Excluded configurations**:

- 仅在真实空调上测试：不可重复且难以触发错误。
- 仅 ESPHome compile：不能验证运行时。
- 在 ISR 中实现转发后做时序测试：增加并发复杂度，ESPHome 主循环在目标速率下足够。

## 11. 国内协议发现与抓包边界

**Decision**: 抓包是可选旁路工具，不是运行模式。启用时，只对实际写往对端的数据形成
有序记录，保存发起方、请求/响应角色、方向、exchange sequence、boot/session ID、全局
序号、单调时间、raw bytes 和 gap 标记。它既可与纯透明中继一起使用，也可与已配置协议、
拦截器和 HA 并行。项目只负责 HTTP(S) 上报，接收、存储和离线分析由项目外部完成。

**Rationale**:

- 现有开源实现主要覆盖海外协议，不能把其帧头、长度或 CRC 假设当成国内机型的事实。
- 保留实际传输分块、方向和时间，能够分析第三种协议的 request/response 时序、定界符、
  长度字段和 checksum。
- 设备端不应因已知解析器无法识别而丢弃记录；第三协议分析依赖完整 raw evidence。
- 抓包分类结果不返回给业务状态机；关闭抓包只停止记录生产和上报，不重置协议状态。
- 过滤后的实际输出和 HA 注入数据以最终 wire bytes 记录，过滤丢弃的数据不产生“已发送”
  记录。
- 未知协议使用固定 250 ms 空闲窗口和方向状态机推断发起方；该结论需在离线分析中复核。

**Excluded configurations**:

- 先烧录 hOn/SmartAir2 轮流试控：可能向未知协议设备注入有意义但错误的指令。
- 只记录解析成功的帧：会丢失证明“不是已知协议”以及发现第三种协议所需的数据。
- 在设备端完成全部逆向：内存、算力和迭代速度均不合适。

**Measurement limit**: `monotonic_us` 表示固件从 UART 驱动缓冲区观察/复制该记录的时间，
不是每个 wire byte 的硬件时间戳。它足以分析方向、轮询周期和较大的请求/响应间隔，但不能
替代逻辑分析仪测量精确字节间隔、电平、毛刺或波特率。若未知协议依赖亚毫秒间隔分帧，
必须同时保留逻辑分析仪原始采样作为证据。

## 12. HTTP(S) 网络上报

**Decision**: 网络上报使用用户选择的 HTTP(S) JSON batch POST。低优先级 uploader 消费固定
抓包环；URL、静态 headers/secret、HTTPS 的 TLS 验证、连接/请求超时、batch 和退避可配置。DNS、
连接、TLS、序列化和重试均不得运行在 UART 路径。上传默认关闭、只能出站，固件忽略 HTTP
响应 body。

实现使用独立低优先级 FreeRTOS worker 承担 ESP-IDF HTTP/TLS 调用，不在 ESPHome
`Component::loop()` 内直接执行可能等待网络的 request action。UART loop 只做有界记录复制
和 worker 唤醒。

**Rationale**:

- HTTP POST 与“配置一个上报接口”的部署模型一致，不要求 MQTT broker 或 topic 约定。
- ESPHome 原生 API 自定义 RPC 依赖 ESPHome、aioesphomeapi 和 Home Assistant Core
  的同步扩展，不属于独立外部组件的接口边界。
- local web server 暴露入站端口且官方明确提示其内存开销，不适合作为默认采集通道。
- 接收、持久化和分析是用户配置端点的职责，不应进入固件项目范围。

**Backpressure policy**:

- 记录 payload 固定 128 bytes，32 槽；较长读取块拆成连续记录。
- worker 每批最多复制 8 条到唯一固定 batch buffer，并立即从 ring 移除；HTTP 成功前只
  重试该副本，生产者不会覆盖网络正在使用的内存。
- ring 满时丢弃最旧记录，并把该记录自身的 `dropped_before + 1` 转移到新的队首；主机
  因而能在实际缺口后的第一条保留记录看到 gap，不得把该会话误报为完整。
- 2xx 表示成功；其他所有结果均保留相同 batch 持续探测，其中网络错误、408、425、429
  和 5xx 使用指数退避，其他 3xx/4xx 使用最大退避间隔。
  重试计数和退避间隔有上限；持续故障时按最大间隔探测，并继续 UART 中继和 gap 计数。

**Excluded configurations**:

- UART 收到数据立即同步 POST/publish：网络超时会破坏中继时序。
- 无界 RAM/flash 缓存：可能耗尽内存或磨损 flash。
- MQTT：项目上报接口固定为 HTTPS，不包含 broker、topic 和 QoS 配置面。
- 通过 Home Assistant API 暴露 raw command service：混淆采集与控制，并扩大攻击面。

**Sources**:

- [ESPHome HTTP Request](https://esphome.io/components/http_request/)
- [ESPHome Web Server](https://esphome.io/components/web_server/)
- [ESPHome Native API architecture](https://developers.esphome.io/architecture/api/)
- [ESPHome Socket Consumption API](https://developers.esphome.io/architecture/components/socket_consumption_api/)
