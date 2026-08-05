#!/usr/bin/env python3
"""Receive and decode haier-ac-proxy capture uploads.

The server intentionally uses only the Python standard library so it can be
started with either ``python`` or ``uv run python``.
"""

from __future__ import annotations

import argparse
import base64
import binascii
import hashlib
import hmac
import json
import re
import signal
import sys
from dataclasses import dataclass
from http.server import BaseHTTPRequestHandler, HTTPServer
from typing import Any


CRC_FLAG = 0x40
ESCAPE_POST_BYTE = 0x55
MAX_BODY_BYTES = 64 * 1024
SPLIT_FLAG = 1 << 2
DIGEST_SUFFIX = re.compile(
    rb',"payload_sha256":"([0-9a-f]{64})"}\s*$'
)

DIRECTIONS = {
    ("wifi_module", "request"): "wifi_to_ac",
    ("wifi_module", "response"): "ac_to_wifi",
    ("air_conditioner", "request"): "ac_to_wifi",
    ("air_conditioner", "response"): "wifi_to_ac",
}

MODE_NAMES = {
    0: "自动",
    1: "制冷",
    2: "除湿",
    4: "制热",
    6: "送风",
}
FAN_NAMES = {
    1: "高",
    2: "中",
    3: "低",
    5: "自动",
}


class RequestError(ValueError):
    """A client error that should be returned as HTTP 400."""


class FrameError(ValueError):
    """Wire bytes are not one valid Haier frame."""


@dataclass(frozen=True)
class Frame:
    wire: bytes
    frame_type: int
    payload: bytes
    uses_crc: bool

    @property
    def subcommand(self) -> int | None:
        if len(self.payload) < 2:
            return None
        return int.from_bytes(self.payload[:2], "big")


@dataclass
class PendingStream:
    data: bytearray
    first_record: dict[str, Any] | None = None
    last_monotonic_us: int | None = None


def hex_bytes(data: bytes) -> str:
    return data.hex().upper()


def crc16_arc(data: bytes) -> int:
    crc = 0
    for value in data:
        crc ^= value
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def decode_frame(wire: bytes) -> Frame:
    if len(wire) < 10:
        raise FrameError("帧不完整")
    if wire[:2] != b"\xFF\xFF":
        raise FrameError("帧头不是 FFFF")

    logical = bytearray()
    index = 2
    while index < len(wire):
        value = wire[index]
        logical.append(value)
        index += 1
        if value == 0xFF:
            if index >= len(wire) or wire[index] != ESCAPE_POST_BYTE:
                raise FrameError("0xFF 转义错误")
            index += 1

    if len(logical) < 9:
        raise FrameError("逻辑帧不完整")
    length = logical[0]
    if length < 8 or length > 0xF1:
        raise FrameError(f"非法长度字段 {length}")
    uses_crc = bool(logical[1] & CRC_FLAG)
    expected = length + 1 + (2 if uses_crc else 0)
    if len(logical) != expected:
        raise FrameError(
            f"长度不一致：字段要求 {expected} 字节，实际 {len(logical)} 字节"
        )

    checksum_index = length
    checksum = 0
    for value in logical[:checksum_index]:
        checksum = (checksum + value) & 0xFF
        if value == 0xFF:
            checksum = (checksum + ESCAPE_POST_BYTE) & 0xFF
    if checksum != logical[checksum_index]:
        raise FrameError(
            f"checksum 错误：收到 {logical[checksum_index]:02X}，计算值 {checksum:02X}"
        )

    if uses_crc:
        expected_crc = int.from_bytes(logical[checksum_index + 1 : checksum_index + 3], "big")
        actual_crc = crc16_arc(bytes(logical[:checksum_index]))
        if expected_crc != actual_crc:
            raise FrameError(
                f"CRC 错误：收到 {expected_crc:04X}，计算值 {actual_crc:04X}"
            )

    payload = bytes(logical[8:checksum_index])
    return Frame(wire, logical[7], payload, uses_crc)


def frame_wire_length(data: bytes | bytearray) -> int | None:
    """Return a complete frame's wire length, or None when more bytes are needed."""
    if len(data) < 4 or data[:2] != b"\xFF\xFF":
        return None

    logical_count = 0
    length: int | None = None
    uses_crc = False
    index = 2
    while index < len(data):
        value = data[index]
        if logical_count == 0:
            length = value
            if length < 8 or length > 0xF1:
                return -1
        elif logical_count == 1:
            uses_crc = bool(value & CRC_FLAG)
        logical_count += 1
        index += 1
        if value == 0xFF:
            if index >= len(data):
                return None
            if data[index] != ESCAPE_POST_BYTE:
                return -1
            index += 1

        if length is not None:
            expected = length + 1 + (2 if uses_crc else 0)
            if logical_count == expected:
                return index
            if logical_count > expected:
                return -1
    return None


def parse_hon_status(payload: bytes) -> list[str]:
    if len(payload) < 13:
        return [f"状态数据过短（{len(payload)} 字节）"]

    control = payload[2:12]
    power = bool(control[5] & 0x01)
    target = 16 + control[0] + (0.5 if control[4] & 0x04 else 0)
    mode = MODE_NAMES.get((control[2] >> 5) & 0x07, f"未知({(control[2] >> 5) & 7})")
    fan = FAN_NAMES.get(control[2] & 0x07, f"未知({control[2] & 7})")
    current = payload[12] / 2
    result = [
        f"电源={'开机' if power else '关机'}",
        f"模式={mode}",
        f"目标温度={target:g}°C",
        f"风速={fan}",
        f"室温={current:g}°C",
    ]

    enabled = []
    for mask, name in (
        (0x02, "健康"),
        (0x04, "电辅热"),
        (0x08, "强力"),
        (0x10, "静音"),
        (0x20, "睡眠"),
        (0x40, "童锁"),
        (0x80, "蜂鸣"),
    ):
        if control[5] & mask:
            enabled.append(name)
    if enabled:
        result.append("功能=" + "/".join(enabled))

    # The observed hOn status has 32 bytes after the subcommand. These sensor
    # positions are useful when present, but zero often means unsupported.
    sensors = payload[12:34]
    if len(sensors) >= 4 and sensors[3]:
        result.append(f"故障状态=0x{sensors[3]:02X}")
    return result


def describe_frame(frame: Frame) -> tuple[str | None, list[str]]:
    payload = frame.payload
    command = frame.subcommand

    if frame.frame_type == 0x73 and not payload:
        return "查询空调告警状态", []
    if frame.frame_type == 0x74:
        if len(payload) >= 2:
            alarms = payload[2:]
            active = [f"{i}:{bit}" for i, value in enumerate(alarms) for bit in range(8) if value & (1 << bit)]
            return (
                "空调告警状态响应",
                ["无活动告警"] if not active else ["活动告警位=" + ",".join(active)],
            )
        return "空调告警状态响应", ["告警数据长度不足"]
    if frame.frame_type == 0xF7:
        if len(payload) == 4:
            connected = payload[1] == 0
            return "Wi-Fi 模块上报网络状态", [
                f"网络={'已连接' if connected else f'状态码 0x{payload[1]:02X}'}",
                f"信号质量={payload[3]}%",
            ]
        return "Wi-Fi 模块上报网络状态", [f"未识别的数据长度={len(payload)}"]
    if frame.frame_type == 0x05 and not payload:
        return "确认收到上一条消息", []
    if frame.frame_type == 0xFC:
        return "查询管理信息", []
    if frame.frame_type == 0xFD:
        return "管理信息响应", [f"管理数据={hex_bytes(payload)}"] if payload else []

    if frame.frame_type == 0x01:
        if command == 0x4D01:
            return "查询 hOn 常规运行状态", []
        if command == 0x4DFE:
            return "查询 hOn BigData 扩展状态", []
        if command == 0x5D01:
            if len(payload) >= 4:
                return "设置空调电源", [f"电源={'开机' if payload[3] else '关机'}"]
            return "设置空调电源", ["命令数据长度不足"]
        if command == 0x6001:
            details = parse_hon_status(b"\x6D\x01" + payload[2:])
            return "设置 hOn 组合运行参数", details

    if frame.frame_type in (0x02, 0x06):
        if command == 0x6D01:
            return "hOn 常规运行状态响应", parse_hon_status(payload)
        if command == 0x7D01:
            details = parse_hon_status(payload)
            if len(payload) >= 48:
                big_data = payload[34:48]
                power_watts = int.from_bytes(big_data[:2], "big")
                coil_temperature = big_data[2] / 2 - 20
                details.extend(
                    [
                        f"当前功率={power_watts}W",
                        f"室内盘管温度={coil_temperature:g}°C",
                        f"压缩机频率={big_data[5]}Hz",
                        f"压缩机电流={big_data[6]}A",
                    ]
                )
            return "hOn BigData 扩展状态响应", details
        if command == 0x5D01:
            return "设置电源响应", parse_hon_status(payload)
        if command == 0x6001:
            return "设置组合参数响应", parse_hon_status(payload)

    return None, []


def verify_digest(raw_body: bytes, document: dict[str, Any]) -> None:
    supplied = document.get("payload_sha256")
    if not isinstance(supplied, str):
        raise RequestError("缺少 payload_sha256")
    match = DIGEST_SUFFIX.search(raw_body)
    if match is None:
        raise RequestError("payload_sha256 不是设备规范化 JSON 的最后一个字段")
    canonical = raw_body[: match.start()] + b"}"
    calculated = hashlib.sha256(canonical).hexdigest()
    if not hmac.compare_digest(supplied, calculated):
        raise RequestError(
            f"payload_sha256 不匹配：收到 {supplied}，计算值 {calculated}"
        )


def validate_record(record: Any) -> tuple[dict[str, Any], bytes]:
    if not isinstance(record, dict):
        raise RequestError("records 中包含非对象值")
    initiator = record.get("initiator")
    role = record.get("role")
    expected_direction = DIRECTIONS.get((initiator, role))
    if expected_direction is None:
        raise RequestError(f"非法 initiator/role：{initiator}/{role}")
    if record.get("direction") != expected_direction:
        raise RequestError(
            f"direction 与 initiator/role 不一致：应为 {expected_direction}"
        )
    encoded = record.get("data_base64")
    if not isinstance(encoded, str):
        raise RequestError("记录缺少 data_base64")
    try:
        data = base64.b64decode(encoded, validate=True)
    except (binascii.Error, ValueError) as error:
        raise RequestError(f"data_base64 非法：{error}") from error
    if not 1 <= len(data) <= 128:
        raise RequestError(f"记录数据长度必须为 1..128，实际 {len(data)}")
    return record, data


class CapturePrinter:
    def __init__(self) -> None:
        self._seen_batches: set[str] = set()
        self._streams: dict[tuple[str, str, str], PendingStream] = {}

    def process(self, raw_body: bytes) -> bool:
        try:
            document = json.loads(raw_body)
        except (UnicodeDecodeError, json.JSONDecodeError) as error:
            raise RequestError(f"JSON 非法：{error}") from error
        if not isinstance(document, dict) or document.get("schema_version") != 2:
            raise RequestError("仅支持 schema_version=2")
        verify_digest(raw_body, document)

        batch_id = document.get("batch_id")
        if not isinstance(batch_id, str) or not batch_id:
            raise RequestError("缺少 batch_id")
        if batch_id in self._seen_batches:
            print(f"[重复批次] batch={batch_id}，已忽略", flush=True)
            return False

        records = document.get("records")
        if not isinstance(records, list) or not 1 <= len(records) <= 8:
            raise RequestError("records 数量必须为 1..8")

        device = str(document.get("device_id", "?"))
        session = str(document.get("session_id", "?"))
        label = document.get("session_label") or "-"
        print(
            f"\n[收到批次] device={device} session={session} "
            f"label={label} batch={batch_id} records={len(records)}",
            flush=True,
        )
        for value in records:
            record, data = validate_record(value)
            self._feed_record(device, session, record, data)

        self._seen_batches.add(batch_id)
        return True

    def _feed_record(
        self, device: str, session: str, record: dict[str, Any], data: bytes
    ) -> None:
        direction = str(record["direction"])
        key = (device, session, direction)
        stream = self._streams.setdefault(key, PendingStream(bytearray()))
        timestamp = int(record.get("monotonic_us", 0))

        # A UART idle gap means an old incomplete candidate cannot belong to
        # this transmission. Keep split records together even across batches.
        if (
            stream.data
            and stream.last_monotonic_us is not None
            and timestamp - stream.last_monotonic_us > 20_000
        ):
            self._print_raw(stream.first_record or record, bytes(stream.data), "帧间超时")
            stream.data.clear()
            stream.first_record = None

        if not stream.data:
            stream.first_record = record
        stream.data.extend(data)
        stream.last_monotonic_us = timestamp
        self._drain_stream(stream, record)

    def _drain_stream(
        self, stream: PendingStream, current_record: dict[str, Any]
    ) -> None:
        while stream.data:
            if stream.data[:2] != b"\xFF\xFF":
                next_header = stream.data.find(b"\xFF\xFF", 1)
                if next_header < 0:
                    # A non-split record is a complete UART transmission, so
                    # it is safe to report it immediately as unknown raw data.
                    if not int(current_record.get("flags", 0)) & SPLIT_FLAG:
                        self._print_raw(
                            stream.first_record or current_record,
                            bytes(stream.data),
                            "无法识别帧头",
                        )
                        stream.data.clear()
                        stream.first_record = None
                    return
                raw = bytes(stream.data[:next_header])
                del stream.data[:next_header]
                self._print_raw(
                    stream.first_record or current_record, raw, "帧前存在原始数据"
                )
                stream.first_record = current_record
                continue

            length = frame_wire_length(stream.data)
            if length is None:
                return
            if length < 0:
                raw = bytes(stream.data)
                stream.data.clear()
                self._print_raw(
                    stream.first_record or current_record, raw, "非法 Haier 帧"
                )
                stream.first_record = None
                return

            wire = bytes(stream.data[:length])
            del stream.data[:length]
            metadata = stream.first_record or current_record
            try:
                frame = decode_frame(wire)
            except FrameError as error:
                self._print_raw(metadata, wire, str(error))
            else:
                self._print_frame(metadata, frame)
            stream.first_record = current_record if stream.data else None

    @staticmethod
    def _prefix(record: dict[str, Any]) -> str:
        direction = {
            "wifi_to_ac": "wifi>ac",
            "ac_to_wifi": "ac>wifi",
        }.get(str(record.get("direction")), str(record.get("direction", "?")))
        if record.get("origin") == "ha_bypass":
            direction = "proxy>ac" if direction == "wifi>ac" else "ac>proxy"
        return (
            f"seq={record.get('sequence', '?')} "
            f"ex={record.get('exchange_sequence', '?')} {direction}"
        )

    def _print_frame(self, record: dict[str, Any], frame: Frame) -> None:
        title, details = describe_frame(frame)
        command = (
            f" cmd=0x{frame.subcommand:04X}" if frame.subcommand is not None else ""
        )
        if title is None:
            print(
                f"[未知帧] {self._prefix(record)} type=0x{frame.frame_type:02X}"
                f"{command} len={len(frame.wire)} raw={hex_bytes(frame.wire)}",
                flush=True,
            )
            return
        suffix = "；".join(details)
        if suffix:
            suffix = " | " + suffix
        print(
            f"[已解析] {self._prefix(record)} type=0x{frame.frame_type:02X}"
            f"{command} len={len(frame.wire)} | {title}{suffix}",
            flush=True,
        )

    def _print_raw(
        self, record: dict[str, Any], data: bytes, reason: str
    ) -> None:
        print(
            f"[原始数据] {self._prefix(record)} len={len(data)} "
            f"reason={reason} raw={hex_bytes(data)}",
            flush=True,
        )


def make_handler(
    printer: CapturePrinter, endpoint: str, authorization: str | None
) -> type[BaseHTTPRequestHandler]:
    class CaptureHandler(BaseHTTPRequestHandler):
        server_version = "HaierCaptureServer/1.0"

        def do_POST(self) -> None:
            if self.path != endpoint:
                self.send_error(404, "Not Found")
                return
            if authorization is not None and self.headers.get("Authorization") != authorization:
                self.send_error(401, "Unauthorized")
                return
            if self.headers.get_content_type() != "application/json":
                self.send_error(415, "Content-Type must be application/json")
                return
            try:
                length = int(self.headers.get("Content-Length", ""))
            except ValueError:
                self.send_error(400, "Invalid Content-Length")
                return
            if not 1 <= length <= MAX_BODY_BYTES:
                self.send_error(413, "Request body is too large")
                return
            raw_body = self.rfile.read(length)
            try:
                printer.process(raw_body)
            except RequestError as error:
                print(f"[拒绝请求] {error}", file=sys.stderr, flush=True)
                self.send_error(400, str(error))
                return
            self.send_response(204)
            self.end_headers()

        def log_message(self, format: str, *args: Any) -> None:
            # Packet output is more useful than the default per-request access log.
            return

    return CaptureHandler


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="接收 haier-ac-proxy HTTP 抓包上报并解析打印 hOn 数据包"
    )
    parser.add_argument("--host", default="0.0.0.0", help="监听地址，默认 0.0.0.0")
    parser.add_argument("--port", type=int, default=8080, help="监听端口，默认 8080")
    parser.add_argument(
        "--path", default="/v2/uart-exchanges", help="POST 路径"
    )
    parser.add_argument(
        "--authorization",
        help='可选：要求 Authorization 完全匹配，例如 "Bearer secret"',
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    if not args.path.startswith("/"):
        print("ERROR: --path 必须以 / 开头", file=sys.stderr)
        return 2
    if not 1 <= args.port <= 65535:
        print("ERROR: --port 必须在 1..65535 范围内", file=sys.stderr)
        return 2

    printer = CapturePrinter()
    server = HTTPServer(
        (args.host, args.port),
        make_handler(printer, args.path, args.authorization),
    )

    def stop_on_signal(_signum: int, _frame: Any) -> None:
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, stop_on_signal)
    print(
        f"抓包服务器已启动：http://{args.host}:{args.port}{args.path}\n"
        "等待 ESP32 上报，按 Ctrl-C 停止。",
        flush=True,
    )
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n正在停止服务器……", flush=True)
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
