# 协议适配器开发

## 插件模型

本项目采用静态编译协议插件：

- 固件构建时决定包含哪些适配器；
- 启动时将适配器对象加入固定容量注册表；
- YAML 选择一个已编译适配器；
- 不支持运行时从网络下载或加载协议代码。

这种方式使协议错误与 UART、网络和内存边界隔离，也符合嵌入式固件的可预测性要求。

## ProtocolAdapter 契约

新协议需要继承 `ProtocolAdapter` 并实现：

```cpp
class DomesticAdapter final : public ProtocolAdapter {
 public:
  AdapterKey key() const override;
  const char *key_name() const override;

  void observe_wifi_frame(const ParsedFrame &frame) override;
  void observe_air_frame(const ParsedFrame &frame) override;

  ResponseDisposition classify_air_frame(
      const ParsedFrame &air_frame,
      const ActiveTransactionView *active) const override;

  CommandResult build_climate_transaction(
      const ClimateCommand &command,
      WireBuffer &out,
      uint16_t &request_key) const override;

  ClimateStateSnapshot climate_state() const override;
};
```

如果第三种协议不使用当前海尔帧格式，还应覆盖 `decode_wire()`，并在适配器内部使用自己的
编解码器。不要为了新协议修改 `UartProxy` 的通用收发分支。

## 接口语义

### observe_wifi_frame

观察原 WiFi 发出的有效帧。可用于保存请求模板、设备能力或序号，但不能发送数据。

### observe_air_frame

观察空调发出的有效帧，并更新 `ClimateStateSnapshot`。只有状态证据充分时才把
`snapshot.ready` 置为 true。

### classify_request

返回请求是否等待响应、预期响应类型和关联键。默认实现适合 hOn/SmartAir2 的常见
request/response 形式，新协议可覆盖。

### classify_air_frame

必须保守判断空调帧属于：

- 当前原 WiFi 事务；
- 当前 HA 事务；
- 主动状态上报；
- 无关、歧义或无效数据。

无法证明属于 HA 时，不应返回 `MATCH_ACTIVE_HA_RESPONSE`，否则可能吞掉原 WiFi 应看到的数据。

### build_climate_transaction

把统一命令编码为一条完整 wire frame：

- 不允许直接写 UART；
- 不允许入队；
- 不允许等待响应；
- 输出必须包含协议要求的长度、转义和完整性字段；
- 缺少必要模板或状态时返回 `NOT_READY`。

## 注册步骤

1. 新建 `domestic_adapter.h/.cpp`。
2. 编写帧、状态观察和命令构造测试。
3. 在 `UartProxy` 中持有适配器对象。
4. 在构造函数中调用 `adapter_registry_.add(&domestic_adapter_)`。
5. 扩展 Python `PROTOCOLS` 映射和 C++ `AdapterKey`。
6. 增加一份示例 YAML。
7. 运行完整验证和真实设备抓包回归。

## 推荐测试向量

至少覆盖：

- 最短帧、最大帧和转义字节；
- checksum/CRC 损坏；
- 半帧、粘包、帧间超时；
- 请求与响应正确关联；
- 主动状态上报不被误判为 HA 响应；
- 未准备状态下拒绝 HA 控制；
- 每个 climate 字段的单独和组合命令；
- 相同输入在抓包开/关时产生相同代理结果；
- 原 WiFi 与 HA 连续抢占时仍保持 FIFO 和保留槽。

## 禁止的实现方式

- 在适配器中访问 `uart::UARTDevice`；
- 在适配器中执行 HTTP、MQTT 或 Home Assistant 发布；
- 在热路径中使用无界 `std::vector`、`std::queue` 或等待锁；
- 为“可能是某协议”的无效帧伪造响应；
- 在运行时下载解释脚本或动态协议代码；
- 修改 payload 后绕过统一编码器直接拼接旧 checksum/CRC。
