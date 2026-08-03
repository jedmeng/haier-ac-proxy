# Contract: WiFi→Air Interceptor Rules

## Evaluation semantics

- 仅对当前协议适配器确认有效的 WiFi→空调完整帧求值。
- 未配置 `protocol` 时整个拦截器未注册；所有规则配置均在 schema 阶段拒绝。
- 抓包开启或关闭不参与规则匹配、优先级、动作或错误回退。
- 排序键为 `priority` 升序，然后 YAML 声明顺序升序。
- 第一条匹配规则产生最终动作并终止本次求值。
- 无匹配等同 `pass`。
- 无效、未知和超时片段永不匹配，进入原样透传。
- 修改动作只能覆盖 payload 中的既有字节，不能插入、删除或改变 payload 长度。

## YAML shape

```yaml
filters:
  - id: minimum_cooling_temperature
    priority: 10
    enabled: true
    match:
      frame_type: 0x01
      subcommand: 0x4D01
      payload:
        offset: 4
        value: [0x00]
        mask: [0xF0]
    action:
      modify:
        - offset: 4
          value: [0x04]
          mask: [0x0F]

  - id: block_factory_self_clean
    priority: 20
    match:
      subcommand: 0x4D09
    action: drop
```

上述数值仅展示 schema，不代表实际 hOn/SmartAir2 命令值。

## Match fields

| Field | Required | Validation |
|---|---|---|
| `frame_type` | no | byte `0x00..0xFF` |
| `subcommand` | no | uint16；适配器必须声明支持 |
| `payload.offset` | no | `0..511`，必须与 value 同时出现 |
| `payload.value` | no | 1–32 bytes |
| `payload.mask` | no | 与 value 等长；缺省为全 `0xFF` |

每条规则至少包含一个 match field。

Masked comparison:

```text
(actual[i] & mask[i]) == (value[i] & mask[i])
```

## Actions

### `pass`

发送未经修改的原始 wire bytes，保留原转义和完整性字段。

### `drop`

不向空调写入任何字节；事务以 `FILTERED_DROP` 完成，不等待响应。

### `modify`

`modify` 包含 1–8 个 payload writes：

| Field | Validation |
|---|---|
| `offset` | 修改后不得越过 payload |
| `value` | 1–32 bytes |
| `mask` | 可选，与 value 等长 |

Masked write:

```text
new[i] = (old[i] & ~mask[i]) | (value[i] & mask[i])
```

修改在独立工作缓冲完成；适配器重新计算长度、转义、checksum 和 CRC。任何写入越界或编码
失败均使该动作失败，原帧和半成品都不发送，并增加 `filter_error`。

## Static conflicts

配置阶段拒绝：

- 重复 `id`
- 超过 32 条规则
- MODIFY 没有 writes
- 同一 MODIFY 内重叠 writes
- value/mask 长度不一致
- 协议适配器不支持的字段
- 空 match
