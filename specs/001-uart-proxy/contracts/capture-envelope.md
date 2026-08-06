# Contract: Capture Upload Envelope

本契约定义设备通过用户配置的 HTTP(S) URL 上报请求/响应记录的格式。项目只实现发送端，
不实现服务端收集、存储和协议分析。

## Batch shape

```json
{
  "schema_version": 2,
  "device_id": "0000a1b2c3d4e5f6",
  "boot_id": "019fc6a22e5d7b51",
  "session_id": "019fc6a464e67807",
  "session_label": "first-use-protocol-capture",
  "batch_id": "019fc6a464e67807:41-42",
  "first_sequence": 41,
  "last_sequence": 42,
  "records": [
    {
      "sequence": 41,
      "initiator": "wifi_module",
      "role": "request",
      "direction": "wifi_to_ac",
      "monotonic_us": 18348122,
      "duration_us": 0,
      "data_base64": "qrsQAw==",
      "dropped_before": 0,
      "flags": 0,
      "origin": "relay",
      "exchange_sequence": 7,
      "transaction_sequence": 12
    },
    {
      "sequence": 42,
      "initiator": "wifi_module",
      "role": "response",
      "direction": "ac_to_wifi",
      "monotonic_us": 18379201,
      "duration_us": 0,
      "data_base64": "qrsQBA==",
      "dropped_before": 0,
      "flags": 0,
      "origin": "relay",
      "exchange_sequence": 7,
      "transaction_sequence": 12
    }
  ],
  "payload_sha256": "lowercase-hex-sha256-of-canonical-payload"
}
```

示例 bytes 仅展示编码，不代表真实协议帧。

## 两类交换

| `initiator` | `role=request` 方向 | `role=response` 方向 |
|---|---|---|
| `wifi_module` | `wifi_to_ac` | `ac_to_wifi` |
| `air_conditioner` | `ac_to_wifi` | `wifi_to_ac` |

方向由 `initiator` 和 `role` 唯一推导。服务端应拒绝与上表不一致的组合。

## Field rules

| Field | Rule |
|---|---|
| `schema_version` | 必须为 integer `2` |
| IDs | 非空、批次内一致，供外部系统隔离会话 |
| `session_label` | 用户配置的可选标签，最多 48 UTF-8 bytes |
| `batch_id` | 同一 session 和序号区间必须稳定 |
| sequence range | 1–8 条记录，严格递增；允许通过 `dropped_before` 表示 gap |
| `initiator` | 仅 `wifi_module` / `air_conditioner` |
| `role` | 仅 `request` / `response` |
| `direction` | 仅 `wifi_to_ac` / `ac_to_wifi`，并与 initiator/role 一致 |
| `monotonic_us` | boot 内单调，不等同墙钟时间 |
| `data_base64` | 解码后 1–128 个实际跨代理传输的 wire bytes |
| `dropped_before` | 非负；大于零表示此记录前设备侧证据不完整 |
| `flags` | integer bitmask；未知 bit 必须可忽略 |
| `origin` | `relay` / `filter_modified` / `ha_bypass` / `proxy_poll` |
| `exchange_sequence` | 方向状态机推断的交换编号；同一请求/响应共享编号 |
| `transaction_sequence` | 0 表示没有代理事务关联；非零值关联帧代理 FIFO |
| `payload_sha256` | 对不含 digest/attempt 的规范化 payload 计算 |

`attempt`、认证 header 和 HTTP status 不得进入 canonical payload。

## 交换推断限制

协议未知时，固件用方向和固定 250 ms 空闲窗口判断发起方：

- 空闲后的第一笔传输决定 initiator；
- 反方向数据是 response；
- 已出现 response 后，原发起方再次发送会开启新 exchange；
- 静默超过 250 ms 后，下一笔传输可切换 initiator。

因此 `exchange_sequence` 是有界推断信息，不是协议解析结论。若响应结束后另一侧无空闲间隔
立即主动请求，服务端应结合帧内容和时间离线复核。

## HTTP request

- Method：`POST`
- URL：来自 `capture.upload.url`
- Content-Type：`application/json`
- 用户 headers：不得覆盖 Host、Content-Length、Content-Type
- Redirect：禁止
- Response body：不读取、不解析

## HTTP result handling

- `200..299`：成功，释放活动 batch。
- 网络错误、`408`、`425`、`429`、`500..599`：保留相同 batch，按有上限的指数退避持续
  重试；服务端恢复后自动继续上传。
- 其他 `400..499` 和 `300..399`：保留相同 batch，按最大退避间隔持续探测。
- 非法或缺失状态：按可重试网络错误处理。

外部端点可能收到重复 POST，应使用稳定 `batch_id` 和 `payload_sha256` 去重。

## Privacy and schema

- UART bytes 可能包含设备标识，应按敏感诊断数据处理。
- 日志不得输出认证 secret 或默认输出完整 raw payload。
- uploader 只能发起出站 POST，响应 body 不形成 UART 下行。
- 设备发送 `schema_version: 2`，记录模型由 `initiator`、`role`、`direction` 和
  `exchange_sequence` 组成。
