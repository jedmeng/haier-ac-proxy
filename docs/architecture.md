# 项目架构

## 架构目标

项目首先保证原空调主板与原 WiFi 模块之间的链路可继续工作，再按配置叠加协议解析、拦截、
Home Assistant 和抓包。核心约束如下：

- 未知协议时不猜测帧，双向按收到的字节块透明转发；
- 已知协议时才允许帧级拦截和 HA 命令；
- UART 业务路径不等待 DNS、TLS、HTTP 或 Home Assistant；
- 热路径使用固定容量内存，不在收发过程中扩容；
- 原 WiFi 和 HA 命令共享同一空调 UART，严格串行化；
- 协议以静态编译方式插拔，不在运行时下载代码。

## 分层架构

```mermaid
flowchart TB
    subgraph Integration["ESPHome 集成层"]
        YAML["YAML 配置"]
        Codegen["Python schema 与 codegen"]
        HA["Climate / Sensor / Text Sensor"]
    end

    subgraph Core["代理核心层"]
        Proxy["UartProxy"]
        Queue["TransactionQueue"]
        Filter["Interceptor"]
        Adapter["ProtocolAdapter"]
        Codec["HaierFrameCodec / FrameAssembler"]
    end

    subgraph Capture["旁路抓包层"]
        Manager["CaptureManager"]
        Ring["CaptureRing"]
        Serializer["CaptureJsonSerializer"]
        Worker["HttpCaptureUploader"]
    end

    subgraph Hardware["硬件与系统层"]
        WifiUart["原 WiFi UART"]
        AirUart["空调 UART"]
        Network["WiFi / TCP / TLS"]
    end

    YAML --> Codegen
    Codegen --> Proxy
    HA <--> Proxy
    WifiUart <--> Proxy
    AirUart <--> Proxy
    Proxy --> Queue
    Proxy --> Filter
    Proxy --> Adapter
    Adapter --> Codec
    Proxy -.复制观察数据.-> Manager
    Manager --> Ring
    Manager --> Worker
    Worker --> Serializer
    Worker --> Network
```

虚线代表旁路复制：抓包是否成功不得影响 UART 转发结果。

## 核心组件职责

### UartProxy

`UartProxy` 是唯一的业务总控对象，运行在 ESPHome 主循环中，负责：

- 每轮分别从两个 UART 最多读取 128 字节，防止单侧长期独占 CPU；
- 根据是否选择协议，决定流式转发或帧级处理；
- 对 WiFi 请求执行过滤；
- 将 WiFi、HA 和未知原始事务放入统一 FIFO；
- 保证任何时刻只有一个事务等待空调响应；
- 判定空调响应归属，并决定是否转发给原 WiFi；
- 对实际跨过代理的传输进行请求/响应分类，并产生抓包记录和诊断计数。

### ProtocolAdapter

适配器只理解协议，不直接接触 UART、HTTP、ESPHome 实体或事务队列。它负责：

- wire frame 解码；
- 请求特征与响应归属；
- 被动更新统一的 `ClimateStateSnapshot`；
- 将统一 `ClimateCommand` 编码为协议事务。

`HonAdapter` 与 `Smartair2Adapter` 是内建实现。第三方协议通过 `AdapterRegistry` 静态注册。

### TransactionQueue

队列是固定 16 槽数组，运行时容量可配置为 2～16。HA 入队时必须保留配置数量的空槽给原
WiFi，避免大量 HA 操作阻断原厂链路。队列不覆盖、不重排旧事务。

### Interceptor

拦截器最多保存 32 条规则，按 `priority` 和声明顺序预排序，并采用 first-match：

- `pass`：原帧继续；
- `drop`：不发往空调；
- `modify`：对 payload 做掩码定长写入，再统一重算转义、长度、checksum 和 CRC。

### CaptureManager

抓包管理器只接收代理写往对端的实际数据：

- 大于 128 字节的数据拆成多条记录；
- 写入固定 32 槽环形队列；
- 队列满时丢最旧记录，并把缺口累计到后续记录的 `dropped_before`；
- 一次取最多 8 条形成稳定批次；
- 失败重试期间保持批次不变，便于服务端幂等去重。

`CaptureExchangeTracker` 在未知协议下用方向和 250 ms 空闲窗口识别发起方，为记录附加
`initiator`、`role` 和 `exchange_sequence`。它不参与 UART 是否转发的业务决策。

## 并发模型

```mermaid
flowchart LR
    subgraph Main["ESPHome 主循环 / 高优先级业务路径"]
        Read["读取双 UART"]
        Relay["解析、过滤、仲裁、写 UART"]
        Copy["复制抓包记录"]
        State["批次状态与结果轮询"]
        Serialize["固定 8 KiB 缓冲 JSON 序列化"]
        Read --> Relay --> Copy --> State --> Serialize
    end

    subgraph Worker["低优先级 capture_http FreeRTOS 任务"]
        TLS["DNS / TCP / TLS / HTTP POST"]
        Result["原子状态发布结果"]
        TLS --> Result
    end

    Serialize -->|唤醒任务并发送固定请求体| TLS
    Result -->|SUCCEEDED / RETRYABLE / FAILURE| State
```

JSON 序列化当前发生在 `submit()` 的主循环调用中，但使用固定 8 KiB 缓冲且不进行网络
等待；DNS、TCP、TLS 和 HTTP 阻塞全部位于低优先级 worker。两者通过有限状态和稳定请求体
交接。主循环不持有网络连接；worker 不访问 UART、事务队列和协议状态。

## 内存与容量策略

| 资源 | 上限 | 满载行为 |
|---|---:|---|
| wire frame | 512 bytes | 转为原始透传或记录溢出 |
| payload | 233 bytes | 解码失败 |
| 事务队列 | 16 项 | 拒绝新事务，不覆盖旧项 |
| 过滤规则 | 32 条 | 配置阶段拒绝 |
| 每条规则写操作 | 8 项 | 配置阶段拒绝 |
| 抓包记录 payload | 128 bytes | 自动拆分 |
| 抓包环 | 32 条 | 丢最旧并生成 gap |
| 上传批次 | 8 条 | 后续记录等待下一批 |
| JSON | 8192 bytes | 本批序列化失败 |

这些上限是协议和可靠性契约的一部分，修改时必须同步更新测试与文档。
