# Contract: Protocol Adapter

## Purpose

协议适配器隔离公共中继核心与 hOn、SmartAir2 及其他协议的命令语义。适配器不得
修改 `UartProxy`、FIFO、抓包器、拦截器或 Home Assistant 平台代码。抓包上报不调用适配器；
协议选择只来自 ESPHome 配置。

## C++ contract

以下是行为契约，不是最终头文件的逐字实现。

```cpp
class ProtocolAdapter {
 public:
  virtual AdapterKey key() const = 0;
  virtual AdapterMetadata metadata() const = 0;

  virtual DecodeResult decode_wire(
      ByteSpan wire,
      ParsedFrame &out) const = 0;

  virtual EncodeResult encode_frame(
      const ParsedFrame &frame,
      MutableByteSpan destination,
      size_t &written) const = 0;

  virtual RequestTraits classify_request(
      const ParsedFrame &request) const = 0;

  virtual ResponseDisposition classify_air_frame(
      const ParsedFrame &air_frame,
      const ActiveTransaction *active) const = 0;

  virtual void observe_wifi_frame(const ParsedFrame &frame) = 0;
  virtual void observe_air_frame(const ParsedFrame &frame) = 0;

  virtual CommandResult build_climate_transaction(
      const ClimateCommand &command,
      TransactionDraft &out) const = 0;

  virtual MutationResult apply_mutations(
      const ParsedFrame &source,
      Span<const PayloadWrite> writes,
      MutableByteSpan destination,
      size_t &written) const = 0;

  virtual ClimateTraitsSnapshot climate_traits() const = 0;
  virtual ClimateStateSnapshot climate_state() const = 0;
};
```

`AdapterMetadata` 至少声明协议 key、适配器版本、最大帧长、响应关联能力和可用过滤字段。
中继核心只使用该元数据，不按具体类型分支。

## Result enums

### `DecodeResult`

- `VALID`: 完整且 checksum/CRC 有效。
- `INCOMPLETE`: 需要更多字节。
- `NOT_THIS_PROTOCOL`: 无法按当前适配器识别。
- `INVALID_HEADER`
- `INVALID_LENGTH`
- `INVALID_CHECKSUM`
- `INVALID_CRC`
- `OUTPUT_TOO_SMALL`

### `ResponseDisposition`

- `MATCH_ACTIVE_WIFI_RESPONSE`: 完成原 WiFi 事务；帧继续转发给原 WiFi。
- `MATCH_ACTIVE_HA_RESPONSE`: 完成 HA 事务；帧由代理消费，不转发给原 WiFi。
- `UNSOLICITED_STATUS`: 更新 climate 状态并原样转发给原 WiFi。
- `UNRELATED`: 原样转发；不完成活动事务。
- `AMBIGUOUS`: 原样转发；活动事务继续等待直至明确响应或超时。
- `INVALID`: 按 raw/invalid 策略原样转发。

## Memory and timing guarantees

- 方法不得保留传入 span。
- 解码、分类和匹配不得分配堆内存。
- 所有方法对最多 512-byte 输入执行有界循环。
- `build_climate_transaction` 只能写入调用方提供的固定缓冲区。
- 适配器不得自行读写 UART、排队、等待或发布 ESPHome 状态。

## Registration

适配器对象由 ESPHome 代码生成层静态创建，并放入固定容量注册表：

```text
"hon"        → HonAdapter
"smartair2"  → Smartair2Adapter
"domestic_custom" → 第三方 external component 注册的 adapter
```

内建 `uart_proxy.protocol` 的未知 key 在 ESPHome 配置阶段失败，不生成固件。第三方组件调用
`AdapterRegistry::add()` 后，通过 `UartProxy::use_protocol_adapter()` 或
`set_protocol_adapter()` 选用自己的静态对象；注册表最多 8 项且不分配堆内存。
省略 `protocol` 时不启用任何适配器；抓包上报仍可独立配置。

## Compatibility tests

每个适配器必须通过：

1. 上游有效帧向量 decode/encode 往返一致。
2. checksum、CRC、转义和最大长度边界。
3. 原 WiFi 请求/响应关联。
4. HA 请求/响应消费，不泄漏到 WiFi。
5. 主动状态上报不会被误判为 HA 响应。
6. climate command → valid frame → simulated response → published state。
7. 不修改核心代码即可由测试注册第三个 fake adapter。
8. 抓包开关和 HTTP 响应不影响适配器状态或触发 UART 写入。
