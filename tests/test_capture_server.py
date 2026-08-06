from __future__ import annotations

import base64
import hashlib
import importlib.util
import json
import sys
from pathlib import Path


SCRIPT = Path(__file__).parents[1] / "scripts" / "capture_server.py"
SPEC = importlib.util.spec_from_file_location("capture_server", SCRIPT)
assert SPEC is not None and SPEC.loader is not None
capture_server = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = capture_server
SPEC.loader.exec_module(capture_server)


def encode_frame(frame_type: int, payload: bytes = b"", use_crc: bool = True) -> bytes:
    logical = bytearray([8 + len(payload), 0x40 if use_crc else 0])
    logical.extend(b"\0" * 5)
    logical.append(frame_type)
    logical.extend(payload)
    checksum = 0
    for value in logical:
        checksum = (checksum + value + (0x55 if value == 0xFF else 0)) & 0xFF
    crc = capture_server.crc16_arc(logical) if use_crc else None

    wire = bytearray(b"\xFF\xFF")
    for value in [*logical, checksum]:
        wire.append(value)
        if value == 0xFF:
            wire.append(0x55)
    if crc is not None:
        for value in crc.to_bytes(2, "big"):
            wire.append(value)
            if value == 0xFF:
                wire.append(0x55)
    return bytes(wire)


def test_decode_known_hon_status() -> None:
    payload = bytes.fromhex(
        "6D010000010002000000000041000000000000000000000000000000000000000000"
    )
    wire = encode_frame(0x02, payload)
    frame = capture_server.decode_frame(wire)
    title, details = capture_server.describe_frame(frame)
    assert title == "hOn 常规运行状态响应"
    assert "电源=关机" in details
    assert "室温=32.5°C" in details


def test_decode_hon_group_request_as_target_parameters() -> None:
    payload = bytes.fromhex("600109000500000100000000")
    wire = encode_frame(0x01, payload)
    frame = capture_server.decode_frame(wire)
    title, details = capture_server.describe_frame(frame)

    assert title == "设置 hOn 组合运行参数"
    assert details[:4] == [
        "电源=开机",
        "模式=自动",
        "目标温度=25°C",
        "风速=自动",
    ]
    assert "摆风=纵向未知(0x0)/横向中间" in details
    assert "目标湿度=30%" in details
    assert (
        "运行功能=健康关闭/电辅热关闭/强力关闭/静音关闭/"
        "睡眠关闭/童锁关闭/蜂鸣反馈开启"
    ) in details
    assert "控制保留数据=0000000000" in details


def test_decode_hon_big_data_exposes_all_defined_fields() -> None:
    payload = bytes.fromhex(
        "7D01"
        "09000500000100000000"
        "35005F00000300000000000000000000000000000000"
        "01DC487362006220001401050198"
    )
    wire = encode_frame(0x02, payload)
    frame = capture_server.decode_frame(wire)
    title, details = capture_server.describe_frame(frame)

    assert title == "hOn BigData 扩展状态响应"
    assert details == [
        "电源=开机",
        "模式=自动",
        "目标温度=25°C",
        "风速=自动",
        "摆风=纵向未知(0x0)/横向中间",
        "特殊模式=无",
        "人体感应模式=0",
        "目标湿度=30%",
        "温标=摄氏",
        "控制功能=显示关闭/十度恒温关闭/智能关闭/PMV舒适关闭/杀菌清洁关闭",
        "运行功能=健康关闭/电辅热关闭/强力关闭/静音关闭/睡眠关闭/童锁关闭/蜂鸣反馈开启",
        "空气功能=新风关闭/加湿关闭/PM2.5净化关闭/甲醛净化关闭",
        "维护功能=滤网更换=不需要/自清洁关闭/灯光关闭/节能关闭/清洁计时=累计",
        "控制保留数据=0000000000",
        "室温=26.5°C",
        "室内湿度=0%",
        "室外温度=31°C",
        "PM2.5等级=优",
        "空气质量=优",
        "人体感应结果=不可用",
        "空调类型=冷暖",
        "故障状态=无",
        "操作来源=ESP/Wi-Fi",
        "HomeKit运行模式=制冷",
        "错误确认=否",
        "传感器保留位=0x0/0x0",
        "累计清洁时间=0h",
        "室内PM2.5=0μg/m³",
        "室外PM2.5=0μg/m³",
        "甲醛=0μg/m³",
        "VOC=0μg/m³",
        "CO₂=0ppm",
        "传感器扩展数据=00000000",
        "当前功率=476W",
        "室内盘管温度=16°C",
        "室外出风温度=51°C",
        "室外盘管温度=34°C",
        "室外进风温度=-64°C（原始值0x00，可能未提供）",
        "室外除霜温度=34°C",
        "压缩机频率=32Hz",
        "压缩机电流=2A",
        "室外风机=运行",
        "除霜=关闭",
        "室外状态保留位=0x0",
        "压缩机=运行",
        "室内风机=运行",
        "四通阀=关闭",
        "室内电辅热=关闭",
        "电子膨胀阀开度=408/4095（9.96%）",
    ]


def test_all_recognized_control_requests_expose_their_data() -> None:
    cases = [
        (0x73, b"", "查询空调告警状态", ["请求数据=无"]),
        (0xFC, b"", "查询管理信息", ["请求数据=无"]),
        (
            0x01,
            bytes.fromhex("4D01"),
            "查询 hOn 常规运行状态",
            ["请求数据=无"],
        ),
        (
            0x01,
            bytes.fromhex("4DFE"),
            "查询 hOn BigData 扩展状态",
            ["请求数据=无"],
        ),
        (
            0x01,
            bytes.fromhex("5D050005"),
            "设置风速",
            [
                "风速=自动",
                "目标参数=风速(0x05)",
                "参数保留字节=0x00",
            ],
        ),
    ]

    for frame_type, payload, expected_title, expected_details in cases:
        frame = capture_server.decode_frame(encode_frame(frame_type, payload))
        title, details = capture_server.describe_frame(frame)
        assert title == expected_title
        assert details == expected_details


def test_all_recognized_non_status_responses_expose_their_data() -> None:
    cases = [
        (0x05, b"", "确认收到上一条消息", ["响应数据=无"]),
        (
            0xF7,
            bytes.fromhex("00000037"),
            "Wi-Fi 模块上报网络状态",
            ["网络=已连接", "信号质量=55%", "网络状态保留数据=0000"],
        ),
        (
            0xFD,
            bytes.fromhex("000000000000"),
            "管理信息响应",
            ["管理数据=000000000000"],
        ),
    ]

    for frame_type, payload, expected_title, expected_details in cases:
        frame = capture_server.decode_frame(encode_frame(frame_type, payload))
        title, details = capture_server.describe_frame(frame)
        assert title == expected_title
        assert details == expected_details


def test_alarm_response_exposes_bitmap_and_named_active_alarms() -> None:
    payload = bytes.fromhex("0F5A0000000000000001")
    frame = capture_server.decode_frame(encode_frame(0x74, payload))
    title, details = capture_server.describe_frame(frame)

    assert title == "空调告警状态响应"
    assert details == [
        "告警查询标识=0x0F5A",
        "告警位图=0000000000000001",
        "告警位数=64",
        "活动告警=0(室外模块故障)",
    ]


def make_record(
    sequence: int,
    exchange: int,
    initiator: str,
    role: str,
    direction: str,
) -> dict[str, object]:
    return {
        "sequence": sequence,
        "exchange_sequence": exchange,
        "initiator": initiator,
        "role": role,
        "direction": direction,
        "origin": "relay",
        "monotonic_us": sequence * 1_000,
        "dropped_before": 0,
        "flags": 0,
    }


def make_batch(batch_id: str, records: list[dict[str, object]]) -> bytes:
    document = {
        "schema_version": 2,
        "device_id": "device",
        "session_id": "session",
        "session_label": "haier-uart-capture",
        "batch_id": batch_id,
        "records": records,
    }
    canonical = json.dumps(document, separators=(",", ":")).encode()
    digest = hashlib.sha256(canonical).hexdigest()
    return canonical[:-1] + f',"payload_sha256":"{digest}"}}'.encode()

def test_poll_origin_is_displayed_as_proxy_direction() -> None:
    request = make_record(1, 1, "wifi_module", "request", "wifi_to_ac")
    request["origin"] = "proxy_poll"
    response = make_record(2, 1, "wifi_module", "response", "ac_to_wifi")
    response["origin"] = "proxy_poll"
    assert capture_server.CapturePrinter._direction(request) == "proxy>ac"
    assert capture_server.CapturePrinter._direction(response) == "ac>proxy"
    printer = capture_server.CapturePrinter()
    exchange = printer._exchange_for("device", "session", request)
    assert exchange.initiator == "proxy_poll"


def uploaded_record(
    sequence: int,
    exchange: int,
    initiator: str,
    role: str,
    direction: str,
    data: bytes,
) -> dict[str, object]:
    record = make_record(sequence, exchange, initiator, role, direction)
    record["data_base64"] = base64.b64encode(data).decode()
    return record


def test_unknown_frame_falls_back_to_raw() -> None:
    wire = encode_frame(0x99, b"\x12\x34")
    item = capture_server.DisplayItem(
        record=make_record(
            1, 1, "wifi_module", "request", "wifi_to_ac"
        ),
        frame=capture_server.decode_frame(wire),
    )
    output = "\n".join(capture_server.CapturePrinter._format_frame(item))
    assert "未知帧" in output
    assert f"raw={wire.hex().upper()}" in output


def test_formats_device_uptime_without_24_hour_wrap() -> None:
    timestamp = 27 * 3_600_000_000 + 2 * 60_000_000 + 3_004_005
    assert capture_server.format_uptime(timestamp) == "27:02:03.004"
    assert (
        capture_server.format_record_time(
            {"monotonic_us": timestamp}, timestamp - 12_345
        )
        == "27:02:03.004 delta=+12ms"
    )


def test_groups_request_and_response_with_raw_payload(capsys) -> None:
    printer = capture_server.CapturePrinter()
    request = encode_frame(0x01, bytes.fromhex("5D010001"))
    response_payload = bytes.fromhex(
        "5D0100000100020001000000400000000000"
    )
    response = encode_frame(0x02, response_payload)

    printer._feed_record(
        "device",
        "session",
        make_record(63, 12, "wifi_module", "request", "wifi_to_ac"),
        request,
    )
    assert capsys.readouterr().out == ""

    printer._feed_record(
        "device",
        "session",
        make_record(65, 12, "wifi_module", "response", "ac_to_wifi"),
        response,
    )
    printer._finish_completed_exchange("device", "session")
    output = capsys.readouterr().out

    assert "EX 12 · Wi-Fi 发起 · 完成" in output
    assert (
        "wifi>ac seq=63 type=0x01 cmd=0x5D01 payload=0x0001 len=17"
        in output
    )
    assert (
        "ac>wifi seq=65 type=0x02 cmd=0x5D01 len=31 "
        "payload=0x00000100020001000000400000000000"
        in output
    )
    assert "设置空调电源 | 电源=开机" in output
    assert "设置电源响应" in output
    assert (
        "00:00:00.063 wifi>ac seq=63"
        in output
    )
    assert (
        "00:00:00.065 delta=+2ms ac>wifi seq=65"
        in output
    )
    assert "等待响应" not in output


def test_keeps_unparsed_records_separate(capsys) -> None:
    printer = capture_server.CapturePrinter()
    raw_records = (
        (10, bytes.fromhex("0200000000004000")),
        (11, bytes.fromhex("0000000000000000")),
        (12, bytes.fromhex("0000000000000000")),
    )
    for sequence, data in raw_records:
        printer._feed_record(
            "device",
            "session",
            make_record(
                sequence, 2, "air_conditioner", "request", "ac_to_wifi"
            ),
            data,
        )

    printer._feed_record(
        "device",
        "session",
        make_record(14, 3, "wifi_module", "request", "wifi_to_ac"),
        encode_frame(0xFC),
    )
    output = capsys.readouterr().out

    assert "EX 2 · 空调发起 · 无法解析" in output
    assert (
        "ac>wifi seq=10 len=8 raw=0200000000004000 | 无法识别帧头"
        in output
    )
    assert (
        "00:00:00.010 ac>wifi seq=10"
        in output
    )
    assert (
        "ac>wifi seq=11 len=8 raw=0000000000000000 | 无法识别帧头"
        in output
    )
    assert (
        "ac>wifi seq=12 len=8 raw=0000000000000000 | 无法识别帧头"
        in output
    )


def test_does_not_print_exchange_until_response_is_known_lost(capsys) -> None:
    printer = capture_server.CapturePrinter()
    printer._feed_record(
        "device",
        "session",
        make_record(1, 1, "wifi_module", "request", "wifi_to_ac"),
        encode_frame(0xFC),
    )
    assert capsys.readouterr().out == ""

    printer._feed_record(
        "device",
        "session",
        make_record(2, 2, "wifi_module", "request", "wifi_to_ac"),
        encode_frame(0x73),
    )
    output = capsys.readouterr().out
    assert "EX 1 · Wi-Fi 发起 · 响应丢失" in output
    assert "等待响应" not in output


def test_process_hides_batches_and_announces_session_once(capsys) -> None:
    printer = capture_server.CapturePrinter()
    request = uploaded_record(
        1,
        1,
        "wifi_module",
        "request",
        "wifi_to_ac",
        encode_frame(0xFC),
    )
    response = uploaded_record(
        2,
        1,
        "wifi_module",
        "response",
        "ac_to_wifi",
        encode_frame(0xFD, bytes.fromhex("000000000000")),
    )

    assert printer.process(make_batch("session:1-1", [request]))
    first_output = capsys.readouterr().out
    assert first_output.count("[抓包会话]") == 1
    assert "收到批次" not in first_output
    assert "EX 1" not in first_output

    assert printer.process(make_batch("session:2-2", [response]))
    second_output = capsys.readouterr().out
    assert "[抓包会话]" not in second_output
    assert "收到批次" not in second_output
    assert "EX 1 · Wi-Fi 发起 · 完成" in second_output


def test_verify_device_canonical_digest() -> None:
    document = {
        "schema_version": 2,
        "device_id": "1",
        "boot_id": "2",
        "session_id": "3",
        "batch_id": "3:1-1",
        "records": [],
    }
    canonical = json.dumps(document, separators=(",", ":")).encode()
    digest = hashlib.sha256(canonical).hexdigest()
    raw = canonical[:-1] + f',"payload_sha256":"{digest}"}}'.encode()
    complete = json.loads(raw)
    capture_server.verify_digest(raw, complete)


def test_rejects_bad_checksum() -> None:
    wire = bytearray(encode_frame(0x73))
    wire[-3] ^= 1
    try:
        capture_server.decode_frame(bytes(wire))
    except capture_server.FrameError as error:
        assert "checksum 错误" in str(error)
    else:
        raise AssertionError("corrupt checksum was accepted")
