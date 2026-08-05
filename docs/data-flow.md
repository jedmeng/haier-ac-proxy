# 运行数据流

## 抓包记录语义

抓包记录代理实际写往对端的字节，并按交换发起方及请求/响应角色分类。过滤器丢弃的数据
没有发生实际传输，因此不形成抓包记录。

每条记录包含：

| 字段 | 含义 |
|---|---|
| `initiator` | `wifi_module` 或 `air_conditioner` |
| `role` | `request` 或 `response` |
| `direction` | 根据发起方和角色推导的实际传输方向 |
| `exchange_sequence` | 方向状态机推断的交换编号 |
| `origin` | `relay`、`filter_modified` 或 `ha_bypass` |
| `data_base64` | 实际写往对端的 wire bytes |

两类交换如下：

```mermaid
flowchart LR
    W1["原 WiFi 模块"] -->|"wifi_module / request"| P1["ESP32 代理"]
    P1 --> A1["空调"]
    A1 -->|"wifi_module / response"| P1
    P1 --> W1

    A2["空调"] -->|"air_conditioner / request"| P2["ESP32 代理"]
    P2 --> W2["原 WiFi 模块"]
    W2 -->|"air_conditioner / response"| P2
    P2 --> A2
```

## 未知协议下的发起方判断

首次抓包不能依赖 hOn 或 SmartAir2 解析，因此使用固定、有界的方向状态机：

1. 空闲后的第一笔实际传输决定发起方；
2. 与发起方向相同的数据标记为 `request`；
3. 反方向数据标记为 `response`；
4. 已出现响应后，原发起方再次发送会产生新的 `exchange_sequence`；
5. 双方静默超过 250 ms 后，下一笔数据重新决定发起方。

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> WifiRequest: 第一笔 WiFi→空调
    Idle --> ACRequest: 第一笔 空调→WiFi
    WifiRequest --> WifiResponse: 空调→WiFi
    WifiResponse --> WifiRequest: WiFi→空调 / 新 exchange
    ACRequest --> ACResponse: WiFi→空调
    ACResponse --> ACRequest: 空调→WiFi / 新 exchange
    WifiRequest --> Idle: 静默超过 250 ms
    WifiResponse --> Idle: 静默超过 250 ms
    ACRequest --> Idle: 静默超过 250 ms
    ACResponse --> Idle: 静默超过 250 ms
```

该模型不声称理解协议。在“上一响应刚结束，另一侧无空闲间隔立即主动发请求”的情况下，
仅凭字节方向无法无歧义区分，新发起方需要等空闲窗口后才能切换。离线分析应同时参考时间、
帧内容和 `exchange_sequence`。

## 无协议：透明中继

```mermaid
sequenceDiagram
    participant W as 原 WiFi 模块
    participant P as UartProxy
    participant E as CaptureExchangeTracker
    participant C as CaptureManager
    participant A as 空调主板

    W->>P: 任意 UART 字节块
    P->>E: classify(WIFI_TO_AC)
    E-->>P: wifi_module / request / exchange 1
    P-->>C: 复制实际转发数据
    P->>A: 原样写出
    A->>P: 任意 UART 字节块
    P->>E: classify(AC_TO_WIFI)
    E-->>P: wifi_module / response / exchange 1
    P-->>C: 复制实际转发数据
    P->>W: 原样写出
```

“字节块”由当前 ESPHome `loop()` 可读取的数据决定，不承诺它恰好是一帧。

## 已知协议：WiFi 到空调

```mermaid
flowchart TD
    In["读取原 WiFi 字节"] --> Assemble["FrameAssembler 组帧"]
    Assemble --> Valid{"完整且校验有效？"}
    Valid -->|否/超时| Raw["RAW_PASSTHROUGH 事务"]
    Valid -->|是| Observe["适配器观察请求"]
    Observe --> Filter["Interceptor first-match"]
    Filter --> Action{"规则动作"}
    Action -->|drop| Stop["不发送，也不产生请求记录"]
    Action -->|pass| Traits["提取响应特征"]
    Action -->|modify| Reencode["定长修改并重编码"]
    Reencode --> Traits
    Traits --> Queue["事务 FIFO"]
    Raw --> Queue
    Queue --> Dispatch["空闲时派发"]
    Dispatch --> Capture["记录实际请求"]
    Capture --> AC["写入空调 UART"]
```

无效帧不会被代理修复，而是作为原始事务保守透传。拦截器修改后的最终 wire bytes 才进入
抓包记录。

## 已知协议：空调到 WiFi

```mermaid
flowchart TD
    In["读取空调字节"] --> HAActive{"当前是 HA 事务？"}
    HAActive -->|否| Immediate["立即流式转发并记录"]
    HAActive -->|是| Hold["暂不转发，等待响应归属判断"]
    Immediate --> Parse["旁路组帧与解析"]
    Hold --> Parse
    Parse --> Classify{"适配器判定"}
    Classify -->|HA 匹配响应| Consume["HA 消费，不伪装成原 WiFi 交换"]
    Classify -->|WiFi 匹配响应| Complete["完成 WiFi 事务"]
    Classify -->|主动请求/状态| Forward["转发给原 WiFi 并记录"]
    Classify -->|无效/歧义| Safe["不冒充响应；保守转发并记录"]
```

只有实际写往原 WiFi 的数据会进入物理链路抓包。HA 私有响应不会被标记成“原 WiFi 模块
发起的响应”，但 HA 请求本身仍可通过 `origin: ha_bypass` 识别。

## HA 命令旁路

```mermaid
sequenceDiagram
    participant H as Home Assistant
    participant E as UartProxyClimate
    participant P as UartProxy
    participant D as ProtocolAdapter
    participant Q as TransactionQueue
    participant A as 空调主板

    H->>E: 模式/温度/风速/摆风
    E->>P: ClimateCommand
    P->>D: build_climate_transaction()
    alt 协议状态尚未 ready
        D-->>P: NOT_READY
        P-->>E: INVALID
    else 可编码
        D-->>P: 完整 wire frame + request_key
        P->>Q: HA 事务入队
        alt 触及 WiFi 保留槽
            Q-->>P: BUSY
        else 接受
            Q-->>P: ACCEPTED
            P->>A: 空闲时发送
            A-->>P: 响应
            P->>D: classify_ac_frame()
            D-->>P: MATCH_ACTIVE_HA_RESPONSE
            P->>D: observe_ac_frame()
            D-->>E: 更新后的 ClimateStateSnapshot
            E-->>H: publish_state()
        end
    end
```

## 事务状态

```mermaid
stateDiagram-v2
    [*] --> QUEUED: 入队
    QUEUED --> DISPATCHING: UART 空闲
    DISPATCHING --> COMPLETED: 无需响应
    DISPATCHING --> WAITING_RESPONSE: 需要响应
    WAITING_RESPONSE --> COMPLETED: 匹配响应
    WAITING_RESPONSE --> TIMED_OUT: 到达 deadline
    COMPLETED --> [*]
    TIMED_OUT --> [*]
```

系统同时仅保存一个 `active_` 事务。超时比较能够跨越 `millis()` 回绕。

## 抓包上传

```mermaid
flowchart TD
    Wire["实际跨代理传输"] --> Classify["发起方、请求/响应分类"]
    Classify --> Split["按 128 bytes 切片"]
    Split --> Ring["CaptureRing：32 槽"]
    Ring --> Overflow{"队列满？"}
    Overflow -->|是| Gap["丢最旧；传播 dropped_before"]
    Overflow -->|否| Batch
    Gap --> Batch["取 1～8 条稳定批次"]
    Batch --> Json["JSON + Base64 + SHA-256"]
    Json --> Post["HTTPS POST worker"]
    Post --> Result{"结果"}
    Result -->|2xx| Release["释放批次，处理下一批"]
    Result -->|网络/408/425/429/5xx| Retry["指数退避，重发同一批次"]
    Result -->|其他 3xx/4xx| Probe["最大退避间隔，重发同一批次"]
    Retry --> Post
    Probe --> Post
```

服务端应使用 `batch_id` 或 `payload_sha256` 去重，并根据 `sequence`、`exchange_sequence`
和 `dropped_before` 判断证据连续性。
