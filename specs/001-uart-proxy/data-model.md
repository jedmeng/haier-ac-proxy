# Data Model: ESP32-C3 UART 中继

本项目没有数据库。以下实体是固定容量运行时对象、ESPHome 配置对象和 Home Assistant
状态投影。

## 1. `UartEndpoint`

表示代理的一侧 UART。

| Field | Type | Validation |
|---|---|---|
| `role` | `AC` / `WIFI_MODULE` | 每个角色恰好一个 |
| `uart_id` | ESPHome UART reference | 两端不能引用同一实例 |
| `tx_pin` / `rx_pin` | GPIO reference | 必须存在、彼此及两端不重复 |
| `baud_rate` | positive integer | 两端默认相同；不相同时发出明确警告 |
| `data_bits` | 5–8 | 由 ESPHome UART schema 验证 |
| `parity` | NONE/EVEN/ODD | 由 ESPHome UART schema 验证 |
| `stop_bits` | 1/2 | 由 ESPHome UART schema 验证 |
| `inverted` | boolean per pin | 显式配置 |
| `rx_buffer_size` | bytes | 至少 512 |

Relationships:

- `UartProxy` 恰好拥有两个 `UartEndpoint` 引用。
- `AC` 端点的输入供响应分类器和 WiFi 转发器使用。
- `WIFI_MODULE` 端点的输入供帧组装器使用。

## 2. `WireBuffer`

固定容量 512-byte 字节容器，存储一段完整 wire frame 或未知透传片段。

| Field | Type | Validation |
|---|---|---|
| `bytes` | `std::array<uint8_t, 512>` | 不允许扩容 |
| `size` | `uint16_t` | `0..512` |
| `first_byte_at` | monotonic timestamp | 首字节写入时设置 |
| `last_byte_at` | monotonic timestamp | 每次追加更新 |

State transitions:

```text
EMPTY → COLLECTING → COMPLETE
                  ├→ INVALID
                  ├→ TIMED_OUT
                  └→ OVERFLOW

COMPLETE / INVALID / TIMED_OUT / OVERFLOW → EMPTY
```

## 3. `ParsedFrame`

协议适配器对 wire frame 的无所有权视图。

| Field | Type | Meaning |
|---|---|---|
| `protocol` | adapter key | `hon` / `smartair2` / registered custom adapter |
| `frame_type` | `uint8_t` | Haier frame type |
| `subcommand` | optional `uint16_t` | payload 前两个协议字节（若适用） |
| `payload` | bounded span | 指向 `WireBuffer` 或工作缓冲 |
| `uses_crc` | boolean | 帧标志 |
| `checksum_valid` | boolean | checksum 结果 |
| `crc_valid` | boolean | 无 CRC 时为 not-applicable |
| `wire_size` | `uint16_t` | 编码后长度 |

Rules:

- `ParsedFrame` 不拥有内存，生命周期不得超过源 `WireBuffer`。
- 只有 checksum/CRC 均满足协议要求时才允许过滤或修改。
- 编码必须通过适配器生成新的 `WireBuffer`，不得就地破坏原始帧。

## 4. `FrameAssembler`

增量解析器，每个需要帧判定的方向一个实例。

| Field | Type | Default |
|---|---|---:|
| `state` | enum | `SEEK_SEPARATOR` |
| `buffer` | `WireBuffer` | empty |
| `inter_byte_timeout` | duration | 20 ms |
| `frame_timeout` | duration | 500 ms |
| `expected_wire_size` | optional size | unset |
| `escape_pending` | boolean | false |

State transitions:

```text
SEEK_SEPARATOR
  → READ_HEADER
  → READ_BODY
  → VALIDATE
     ├→ VALID_FRAME
     └→ INVALID_FRAME

任意收集状态 → TIMED_OUT / OVERFLOW → RAW_PASSTHROUGH
```

`VALID_FRAME`、`INVALID_FRAME` 和 `RAW_PASSTHROUGH` 均产生一次有界事件，然后立即复位。

## 5. `ProtocolAdapter`

协议插拔契约的运行时实例。

| Capability | Required behavior |
|---|---|
| Frame decode/encode | 解析与重新编码完整帧 |
| Request traits | 判断是否预期响应及允许的响应类型 |
| Response ownership | 原 WiFi、HA、主动上报、歧义 |
| State observation | 从原厂请求与空调响应更新影子状态 |
| Climate command | 从标准 climate call 生成旁路事务 |
| Climate traits | 报告适配器与设备共同支持的能力 |
| Safe mutation | 校验过滤器字段并重新编码 |
| Fingerprint evidence | 对旁路记录累计支持证据和反例，不改变转发 |

Implementations:

- `HonAdapter`
- `Smartair2Adapter`
- 第三方 adapter（通过注册表 key 加载）

新实现通过注册表 key 创建；中继核心不包含实现类型分支。

未配置 `ProtocolAdapter` 时，中继核心不组装已知协议帧，也不允许 climate、旁路事务或
拦截规则。`CaptureSession` 独立存在，不要求或创建适配器。

## 6. `Transaction`

FIFO 中的原子派发单位。

| Field | Type | Validation |
|---|---|---|
| `sequence` | monotonic `uint32_t` | 用于稳定排序和诊断 |
| `origin` | WIFI / HOME_ASSISTANT / RAW | 创建时固定 |
| `wire` | `WireBuffer` | 非空且不超过 512 |
| `expects_response` | boolean | 由适配器决定 |
| `request_key` | bounded correlation key | 由适配器生成 |
| `enqueued_at` | timestamp | 创建时设置 |
| `deadline` | timestamp | 派发时设置 |
| `state` | transaction state | 见下方 |
| `result` | result enum | 终态时设置 |

State transitions:

```text
CREATED
  → QUEUED
  → DISPATCHING
  → WAITING_RESPONSE ─┬→ COMPLETED
  │                   ├→ TIMED_OUT
  │                   └→ AMBIGUOUS_RESPONSE (继续等待)
  └→ COMPLETED_NO_RESPONSE

CREATED → REJECTED_BUSY / REJECTED_INVALID / REJECTED_NOT_READY
QUEUED  → CANCELLED_ON_SHUTDOWN
```

只有队首能进入 `DISPATCHING`。状态变化不改变 FIFO 中其他项目顺序。

## 7. `TransactionQueue`

固定容量 8 的环形 FIFO。

| Field | Type | Default |
|---|---|---:|
| `slots` | `std::array<Transaction, 8>` | compile-time storage |
| `head` / `tail` / `count` | bounded indices | 0 |
| `wifi_reserved_slots` | `uint8_t` | 2 |
| `next_sequence` | `uint32_t` | 1 |

Admission rules:

1. WiFi 和 RAW 可使用所有空闲槽。
2. HA 只有在 `free_slots > wifi_reserved_slots` 时可入队。
3. 满队列不覆盖队首或旧项。
4. 入队顺序按完整帧/HA call 成为可派发事务的时间确定。

## 8. `InterceptorRule`

编译期从 YAML 生成的不可变规则。

| Field | Type | Validation |
|---|---|---|
| `id` | identifier | 组件内唯一 |
| `priority` | `uint16_t` | 默认 100 |
| `declaration_order` | `uint8_t` | `0..31` |
| `enabled` | boolean | 默认 true |
| `protocol` | optional adapter key | 缺省为当前适配器 |
| `frame_type` | optional byte | 至少一个匹配条件 |
| `subcommand` | optional uint16 | 适配器必须支持 |
| `payload_match` | offset/value/mask | 区间不越界 |
| `action` | PASS/DROP/MODIFY | 恰好一个 |
| `modifications` | max 8 fixed writes | 仅 MODIFY；不得改变长度 |

Evaluation:

1. 按 `(priority, declaration_order)` 排序。
2. 第一条完整匹配的规则产生最终动作。
3. 无匹配等同 PASS。
4. MODIFY 使用独立工作缓冲；编码失败回退为拒绝本次动作并记录错误，不发送半帧。

## 9. `ClimateShadowState`

由协议适配器维护并投影到 ESPHome `Climate`。

| Field | Type | Meaning |
|---|---|---|
| `ready` | boolean | 已取得生成控制帧所需的有效模板 |
| `power` | optional bool | 开关状态 |
| `mode` | optional climate mode | 当前工作模式 |
| `target_temperature` | optional float | 目标温度 |
| `current_temperature` | optional float | 室内温度 |
| `fan_mode` | optional enum | 风速 |
| `swing_mode` | optional enum | 摆风 |
| `preset` | optional enum | 预设 |
| `capabilities` | bit mask | 设备已确认能力 |
| `last_update` | timestamp | 最近有效状态 |

Rules:

- `ready == false` 时 HA control 返回 `NOT_READY`。
- 发布 traits 是配置允许集合与 `capabilities` 的交集。
- 超时不乐观更新最终状态；只有适配器观察到对应响应或后续有效状态才确认。

## 10. `DiagnosticsSnapshot`

单调计数器和当前状态，不保存原始帧。

Counters:

- 双向 RX/TX bytes、valid frames
- checksum/CRC/parser errors
- frame timeout/overflow
- FIFO high-water mark
- WiFi/RAW queue overflow
- filter pass/drop/modify/error
- HA success/timeout/busy/not-ready
- ambiguous/unmatched responses
- captured records/bytes、capture queue overflow/gap
- upload batches succeeded/retried/failed
- HTTP status classes、TLS/connect/request errors

Current values:

- active transaction origin/state
- queue depth
- selected adapter
- last error code
- last reset reason
- climate readiness
- capture session/state、capture queue depth
- upload state/last successful sequence/last HTTP status

Publishing is rate-limited to 1 Hz by default;内部计数更新不分配内存。

## 11. `CaptureSession`

一次明确开始和停止的抓包范围；重启后必须创建新 boot ID 和 session ID。

| Field | Type | Validation |
|---|---|---|
| `schema_version` | `uint8_t` | 当前固定为 2 |
| `device_id` | stable string/hash | 不含 WiFi 密钥；配置或芯片派生 |
| `boot_id` | random/fresh 128-bit ID | 每次启动不同 |
| `session_id` | random/fresh 128-bit ID | 每次 start 不同 |
| `label` | bounded UTF-8 string | 可选，最多 48 bytes |
| `started_monotonic_us` | `uint64_t` | 当前 boot 内单调 |
| `started_wall_time` | optional RFC3339 | 仅时间已同步时存在 |
| `state` | STOPPED/CAPTURING/PAUSED | 明确转换 |
| `next_sequence` | `uint64_t` | 从 1 单调递增 |

State transitions:

```text
STOPPED → CAPTURING → STOPPED
             ├→ PAUSED → CAPTURING
             └→ STOPPED (reboot/shutdown)
```

网络不可用时会话保持 `CAPTURING`；`PAUSED` 表示用户停止生产新记录。

## 12. `CaptureRecord`

实际数据即将写往对端时产生的固定容量记录。记录边界代表代理写入分块，不声称是协议帧边界。

| Field | Type | Validation |
|---|---|---|
| `sequence` | `uint64_t` | session 内严格递增 |
| `initiator` | WIFI_MODULE/AIR_CONDITIONER | 空闲后第一笔传输决定 |
| `role` | REQUEST/RESPONSE | 相对 initiator 的方向角色 |
| `direction` | WIFI_TO_AC / AC_TO_WIFI | 由 initiator + role 唯一确定 |
| `monotonic_us` | `uint64_t` | 本次实际写出前的单调时间 |
| `duration_us` | `uint32_t` | 本次 read/write 分块观察耗时 |
| `data` | fixed bytes[128] | `size` 个原始 wire bytes |
| `size` | `uint8_t` | 1..128 |
| `dropped_before` | `uint32_t` | 本记录前设备已丢弃的记录数 |
| `flags` | bit mask | SESSION_START/END、READ_SPLIT、CLOCK_SYNCED |
| `origin` | RELAY/FILTER_MODIFIED/HA_BYPASS | 实际传输的来源 |
| `exchange_sequence` | `uint32_t` | 请求/响应方向状态机生成 |
| `transaction_sequence` | optional `uint32_t` | TX 属于已组装事务时附加 |

Rules:

- 同一次 UART write 超过 128 bytes 时拆成连续记录并设置 `READ_SPLIT`。
- 只记录调用 UART write 前的最终数据；过滤丢弃的请求没有发送记录。
- 空闲超过 250 ms 后，下一笔传输重新决定 initiator。
- 看到 response 后，原 initiator 再次发送会开启新的 exchange sequence。
- 抓包只包含设备实际写往 UART 对端的业务 bytes；日志、密钥和网络凭据不得进入记录。

## 13. `CaptureRing`

32 槽固定环形队列，单生产者为 UART loop。网络 worker 只在取得固定 batch buffer 所有权
后复制并提交队首，避免网络事务持有可被生产者覆盖的槽引用。

| Field | Type | Default |
|---|---|---:|
| `slots` | `std::array<CaptureRecord, 32>` | compile-time |
| `head` / `tail` / `count` | bounded indices | 0 |
| `pending_dropped` | saturating `uint32_t` | 0 |
| `high_water_mark` | `uint8_t` | 0 |

Rules:

1. 入队和复制有固定上限，不等待消费者。
2. worker 在无活动 batch 时一次复制并移除最多 8 条到独立 `UploadBatchBuffer`；重试只
   使用该 buffer。
3. ring 满时移除最旧记录，把 `removed.dropped_before + 1` 累加到新的队首后再写入最新
   记录，使 gap 标记停留在实际缺口之后的第一条保留记录。
4. 如果移除后暂时没有队首，则把丢失数放入 `pending_dropped`，由下一条记录吸收。
5. 活动 batch 永不被生产者覆盖；HTTP 2xx 后清空 batch，其他所有结果都按有上限的退避
   持续重试，服务器恢复后自动继续。
6. 重启清空 RAM 队列和 batch buffer；新 boot/session ID 防止主机错误拼接。

## 14. `UploadBatch`

通过 HTTP(S) JSON POST 提交的稳定 envelope。

| Field | Type | Validation |
|---|---|---|
| `schema_version` | integer | 2 |
| `device_id` / `boot_id` / `session_id` | IDs | 与记录会话一致 |
| `batch_id` | deterministic ID | 由 session 和序号范围派生 |
| `first_sequence` / `last_sequence` | `uint64_t` | 覆盖连续队列切片 |
| `records` | 1..8 fixed record copies | 存于独立 `UploadBatchBuffer` |
| `payload_sha256` | 32-byte digest | 对 canonical envelope payload |
| `attempt` | bounded integer | 不进入摘要 |

HTTP result:

- 任意 `2xx`：本次 POST 成功，设备可释放活动 batch。
- 网络错误、`408`、`425`、`429`、任意 `5xx`：保留相同 batch ID 和 payload，按有上限的
  指数退避持续重试，服务端恢复后自动继续。
- 其他 `4xx`：保留相同 batch ID 和 payload，按 `retry_max` 周期持续探测。
- `3xx`：不跟随重定向，保留相同 batch 并按 `retry_max` 周期持续探测，避免 token 被
  转发到未知 host。
- 响应 body 始终忽略，不进入任何设备状态机。

`UploadBatchBuffer` 恰好一个、容量 8。它将网络生命周期与 capture ring 解耦，额外静态
内存计入 20 KiB 预算；不在提交时进行堆分配。

## 15. `HttpCaptureUploader`

设备端 HTTP(S) 上报器，与 UART/协议核心隔离。

| Operation | Contract |
|---|---|
| `configure()` | 校验 HTTP(S) URL、headers/secrets、TLS、超时、批大小和退避 |
| `ready()` | 非阻塞返回当前能否接受 batch |
| `submit(batch)` | 在低优先级 worker 启动 HTTP(S) POST，不持有可变 UART buffer |
| `poll()` | 返回 PENDING/SUCCEEDED/RETRYABLE/SLOW_RETRY |
| `cancel()` | 停止网络事务，不改变抓包会话 |
| `diagnostics()` | 只暴露状态和计数，不回显 secret |

配置字段：

- `url`：必须是绝对 `http://` 或 `https://` URL。
- `headers`：固定 header map；值可引用 ESPHome secret。
- `verify_ssl`：默认 true，仅用于 HTTPS；false 必须产生高可见度警告。
- `connect_timeout` / `request_timeout`：分别有上限。
- `retry_initial` / `retry_max` / `max_attempts`：有界退避。
- `batch_records`：1–8。

项目不定义或实现 URL 对端；自动化测试可启动临时 HTTP(S) 测试端点验证请求。
