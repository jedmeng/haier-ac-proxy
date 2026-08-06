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
    3: "健康除湿",
    4: "制热",
    5: "节能",
    6: "送风",
}
FAN_NAMES = {
    1: "高",
    2: "中",
    3: "低",
    5: "自动",
}
VERTICAL_SWING_NAMES = {
    0x01: "健康向上",
    0x02: "最上",
    0x03: "健康向下",
    0x04: "向上",
    0x06: "中间",
    0x08: "向下",
    0x0A: "最下",
    0x0C: "自动",
    0x0E: "特殊模式自动",
}
HORIZONTAL_SWING_NAMES = {
    0x00: "中间",
    0x03: "最左",
    0x04: "左",
    0x05: "右",
    0x06: "最右",
    0x07: "自动",
}
SPECIAL_MODE_NAMES = {
    0: "无",
    1: "老人",
    2: "儿童",
    3: "孕妇",
}
AIR_QUALITY_NAMES = {
    0: "优",
    1: "良",
    2: "中",
    3: "差",
}
HUMAN_SENSING_NAMES = {
    0: "不可用",
    1: "未检测到",
    2: "检测到一人",
    3: "检测到多人",
}
OPERATION_SOURCE_NAMES = {
    0: "其他",
    1: "遥控器",
    2: "按键",
    3: "ESP/Wi-Fi",
}
HOMEKIT_MODE_NAMES = {
    0: "制冷",
    1: "除湿",
    2: "制热",
    3: "送风",
}
COMPONENT_STATUS_NAMES = {
    0: "关闭",
    1: "运行",
    2: "信息不可用",
    3: "保留值",
}
DATA_PARAMETER_NAMES = {
    0x01: "电源",
    0x02: "目标温度",
    0x03: "纵向摆风",
    0x04: "运行模式",
    0x05: "风速",
    0x07: "温标",
    0x09: "显示",
    0x0A: "十度恒温",
    0x0B: "健康模式",
    0x0C: "横向摆风",
    0x0D: "自清洁",
    0x16: "蜂鸣反馈",
    0x17: "童锁",
    0x19: "静音",
    0x1A: "强力",
    0x1B: "睡眠",
}
HON_ALARM_NAMES = [
    "室外模块故障",
    "室外除霜传感器故障",
    "室外压缩机排气传感器故障",
    "室外 EEPROM 异常",
    "室内盘管传感器故障",
    "室内外通信故障",
    "电源过压保护",
    "面板与室内机通信故障",
    "室外压缩机过热保护",
    "室外环境传感器异常",
    "水满保护",
    "室内 EEPROM 故障",
    "室外出风传感器故障",
    "CBD 与模块通信故障",
    "室内直流风机故障",
    "室外直流风机故障",
    "门开关故障",
    "滤网清洁提醒",
    "缺水保护",
    "湿度传感器故障",
    "室内温度传感器故障",
    "机械手限位故障",
    "室内 PM2.5 传感器故障",
    "室外 PM2.5 传感器故障",
    "室内制热过载/高负荷告警",
    "室外交流电流保护",
    "室外压缩机运行异常",
    "室外直流电流保护",
    "室外空载故障",
    "CT 电流异常",
    "室内制冷防冻结保护",
    "高低压保护",
    "压缩机排气温度过高",
    "室外蒸发器传感器故障",
    "室外制冷过载",
    "水泵排水故障",
    "三相电源故障",
    "四通阀故障",
    "外部告警/刮板流量开关故障",
    "温度截止保护告警",
    "不同模式运行故障",
    "电子膨胀阀故障",
    "双热源 Tw 传感器故障",
    "与有线控制器通信故障",
    "室内机地址重复故障",
    "50Hz 过零检测故障",
    "室外机故障",
    "甲醛传感器故障",
    "VOC 传感器故障",
    "CO₂ 传感器故障",
    "防火墙故障",
]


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


@dataclass(frozen=True)
class DisplayItem:
    record: dict[str, Any]
    frame: Frame | None = None
    raw: bytes = b""
    reason: str = ""


@dataclass
class PendingExchange:
    device: str
    session: str
    sequence: int
    initiator: str
    items: list[DisplayItem]
    evidence_lost: bool = False

    @property
    def has_response(self) -> bool:
        return any(item.record.get("role") == "response" for item in self.items)

    @property
    def has_parsed_frame(self) -> bool:
        return any(
            item.frame is not None and describe_frame(item.frame)[0] is not None
            for item in self.items
        )

    @property
    def has_parsed_response(self) -> bool:
        return any(
            item.record.get("role") == "response"
            and item.frame is not None
            and describe_frame(item.frame)[0] is not None
            for item in self.items
        )


def hex_bytes(data: bytes) -> str:
    return data.hex().upper()


def record_monotonic_us(record: dict[str, Any]) -> int | None:
    try:
        value = int(record.get("monotonic_us"))
    except (TypeError, ValueError):
        return None
    return value if value >= 0 else None


def format_uptime(monotonic_us: int) -> str:
    hours, remainder = divmod(monotonic_us, 3_600_000_000)
    minutes, remainder = divmod(remainder, 60_000_000)
    seconds, microseconds = divmod(remainder, 1_000_000)
    return f"{hours:02d}:{minutes:02d}:{seconds:02d}.{microseconds // 1000:03d}"


def format_record_time(
    record: dict[str, Any], exchange_start_us: int | None = None
) -> str:
    monotonic_us = record_monotonic_us(record)
    if monotonic_us is None:
        return "time=?"
    result = format_uptime(monotonic_us)
    if exchange_start_us is not None:
        delta_ms = round((monotonic_us - exchange_start_us) / 1000)
        if delta_ms != 0:
            result += f" delta={delta_ms:+d}ms"
    return result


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


def switch_state(enabled: bool) -> str:
    return "开启" if enabled else "关闭"


def parse_hon_control(payload: bytes, exhaustive: bool = False) -> list[str]:
    if len(payload) < 12:
        return [f"控制数据过短（{len(payload)} 字节）"]
    control = payload[2:12]
    power = bool(control[5] & 0x01)
    target = 16 + control[0] + (0.5 if control[4] & 0x04 else 0)
    mode = MODE_NAMES.get((control[2] >> 5) & 0x07, f"未知({(control[2] >> 5) & 7})")
    fan = FAN_NAMES.get(control[2] & 0x07, f"未知({control[2] & 7})")
    result = [
        f"电源={'开机' if power else '关机'}",
        f"模式={mode}",
        f"目标温度={target:g}°C",
        f"风速={fan}",
    ]
    if exhaustive:
        vertical = control[1] & 0x0F
        horizontal = control[7] & 0x07
        special = (control[2] >> 3) & 0x03
        target_humidity = 30 + control[6]
        result.extend(
            [
                "摆风="
                f"纵向{VERTICAL_SWING_NAMES.get(vertical, f'未知(0x{vertical:X})')}/"
                f"横向{HORIZONTAL_SWING_NAMES.get(horizontal, f'未知(0x{horizontal:X})')}",
                f"特殊模式={SPECIAL_MODE_NAMES.get(special, f'未知({special})')}",
                f"人体感应模式={(control[7] >> 6) & 0x03}",
                f"目标湿度={target_humidity}%",
                f"温标={'华氏' if control[4] & 0x20 else '摄氏'}",
                "控制功能="
                f"显示{switch_state(bool(control[4] & 0x02))}/"
                f"十度恒温{switch_state(bool(control[4] & 0x01))}/"
                f"智能{switch_state(bool(control[4] & 0x08))}/"
                f"PMV舒适{switch_state(bool(control[4] & 0x10))}/"
                f"杀菌清洁{switch_state(bool(control[4] & 0x80))}",
                "运行功能="
                f"健康{switch_state(bool(control[5] & 0x02))}/"
                f"电辅热{switch_state(bool(control[5] & 0x04))}/"
                f"强力{switch_state(bool(control[5] & 0x08))}/"
                f"静音{switch_state(bool(control[5] & 0x10))}/"
                f"睡眠{switch_state(bool(control[5] & 0x20))}/"
                f"童锁{switch_state(bool(control[5] & 0x40))}/"
                f"蜂鸣反馈{'关闭' if control[5] & 0x80 else '开启'}",
                "空气功能="
                f"新风{switch_state(bool(control[9] & 0x01))}/"
                f"加湿{switch_state(bool(control[9] & 0x02))}/"
                f"PM2.5净化{switch_state(bool(control[9] & 0x04))}/"
                f"甲醛净化{switch_state(bool(control[9] & 0x08))}",
                "维护功能="
                f"滤网更换={'需要' if control[8] & 0x01 else '不需要'}/"
                f"自清洁{switch_state(bool(control[9] & 0x10))}/"
                f"灯光{switch_state(bool(control[9] & 0x20))}/"
                f"节能{switch_state(bool(control[9] & 0x40))}/"
                f"清洁计时={'清零' if control[9] & 0x80 else '累计'}",
                "控制保留数据="
                f"{control[1] & 0xF0:02X}{control[3]:02X}"
                f"{control[4] & 0x40:02X}{control[7] & 0x38:02X}"
                f"{control[8] & 0xFE:02X}",
            ]
        )
        return result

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
    return result


def parse_hon_sensors(payload: bytes) -> list[str]:
    sensors = payload[12:34]
    if len(sensors) < 18:
        return [
            f"传感器数据过短（{len(sensors)} 字节）",
            f"传感器原始数据={hex_bytes(sensors)}",
        ]

    quality = sensors[3]
    operation = sensors[5]
    outdoor_raw = sensors[2]
    outdoor = outdoor_raw - 64
    result = [
        f"室温={sensors[0] / 2:g}°C",
        f"室内湿度={sensors[1]}%",
        f"室外温度={outdoor:g}°C",
        f"PM2.5等级={AIR_QUALITY_NAMES[quality & 0x03]}",
        f"空气质量={AIR_QUALITY_NAMES[(quality >> 2) & 0x03]}",
        f"人体感应结果={HUMAN_SENSING_NAMES[(quality >> 4) & 0x03]}",
        f"空调类型={'单冷' if quality & 0x80 else '冷暖'}",
        f"故障状态={'无' if sensors[4] == 0 else f'0x{sensors[4]:02X}'}",
        f"操作来源={OPERATION_SOURCE_NAMES[operation & 0x03]}",
        f"HomeKit运行模式={HOMEKIT_MODE_NAMES[(operation >> 2) & 0x03]}",
        f"错误确认={'是' if operation & 0x80 else '否'}",
        f"传感器保留位=0x{((quality >> 6) & 0x01):X}/0x{((operation >> 4) & 0x07):X}",
        f"累计清洁时间={int.from_bytes(sensors[6:8], 'little')}h",
        f"室内PM2.5={int.from_bytes(sensors[8:10], 'little')}μg/m³",
        f"室外PM2.5={int.from_bytes(sensors[10:12], 'little')}μg/m³",
        f"甲醛={int.from_bytes(sensors[12:14], 'little')}μg/m³",
        f"VOC={int.from_bytes(sensors[14:16], 'little')}μg/m³",
        f"CO₂={int.from_bytes(sensors[16:18], 'little')}ppm",
    ]
    if outdoor_raw == 0:
        result[2] += "（原始值0x00，可能未提供）"
    result.append(f"传感器扩展数据={hex_bytes(sensors[18:22]) or '无'}")
    return result


def parse_hon_status(
    payload: bytes, include_trailing_extension: bool = True
) -> list[str]:
    result = parse_hon_control(payload, exhaustive=True)
    if len(payload) < 12:
        return result
    result.extend(parse_hon_sensors(payload))
    if include_trailing_extension and len(payload) > 34:
        result.append(f"状态扩展数据={hex_bytes(payload[34:])}")
    return result


def parse_hon_big_data(payload: bytes) -> list[str]:
    if len(payload) < 48:
        return [
            f"BigData 数据过短（{max(0, len(payload) - 34)} 字节）",
            f"BigData 原始数据={hex_bytes(payload[34:])}",
        ]

    data = payload[34:48]

    def offset_temperature(raw: int, offset: int, step: float = 1.0) -> str:
        value = raw * step + offset
        suffix = "（原始值0x00，可能未提供）" if raw == 0 else ""
        return f"{value:g}°C{suffix}"

    outdoor_status = data[10]
    component_status = data[11]
    expansion = int.from_bytes(data[12:14], "big")
    result = [
        f"当前功率={int.from_bytes(data[0:2], 'big')}W",
        f"室内盘管温度={offset_temperature(data[2], -20, 0.5)}",
        f"室外出风温度={offset_temperature(data[3], -64)}",
        f"室外盘管温度={offset_temperature(data[4], -64)}",
        f"室外进风温度={offset_temperature(data[5], -64)}",
        f"室外除霜温度={offset_temperature(data[6], -64)}",
        f"压缩机频率={data[7]}Hz",
        f"压缩机电流={int.from_bytes(data[8:10], 'big') / 10:g}A",
        f"室外风机={COMPONENT_STATUS_NAMES[outdoor_status & 0x03]}",
        f"除霜={COMPONENT_STATUS_NAMES[(outdoor_status >> 2) & 0x03]}",
        f"室外状态保留位=0x{outdoor_status >> 4:X}",
        f"压缩机={COMPONENT_STATUS_NAMES[component_status & 0x03]}",
        f"室内风机={COMPONENT_STATUS_NAMES[(component_status >> 2) & 0x03]}",
        f"四通阀={COMPONENT_STATUS_NAMES[(component_status >> 4) & 0x03]}",
        f"室内电辅热={COMPONENT_STATUS_NAMES[(component_status >> 6) & 0x03]}",
        f"电子膨胀阀开度={expansion}/4095（{expansion / 4095 * 100:.2f}%）",
    ]
    if len(payload) > 48:
        result.append(f"BigData 扩展数据={hex_bytes(payload[48:])}")
    return result


def no_data_details(payload: bytes, role: str) -> list[str]:
    if not payload:
        return [f"{role}数据=无"]
    return [f"{role}扩展数据={hex_bytes(payload)}"]


def parse_alarm_status(payload: bytes) -> list[str]:
    if len(payload) < 2:
        return [
            f"告警数据长度不足（{len(payload)} 字节）",
            f"告警原始数据={hex_bytes(payload)}",
        ]

    alarm_data = payload[2:10]
    active: list[str] = []
    for byte_index in range(len(alarm_data) - 1, -1, -1):
        value = alarm_data[byte_index]
        for bit in range(8):
            if not value & (1 << bit):
                continue
            alarm_code = (len(alarm_data) - 1 - byte_index) * 8 + bit
            alarm_name = (
                HON_ALARM_NAMES[alarm_code]
                if alarm_code < len(HON_ALARM_NAMES)
                else "未知告警"
            )
            active.append(f"{alarm_code}({alarm_name})")

    result = [
        f"告警查询标识=0x{int.from_bytes(payload[:2], 'big'):04X}",
        f"告警位图={hex_bytes(alarm_data) or '无'}",
        f"告警位数={len(alarm_data) * 8}",
    ]
    if len(alarm_data) < 8:
        result.append(f"告警位图长度不足（应为 8 字节，实际 {len(alarm_data)} 字节）")
    if len(payload) > 10:
        result.append(f"告警扩展数据={hex_bytes(payload[10:])}")
    result.append(
        "活动告警=无" if not active else "活动告警=" + "、".join(active)
    )
    return result


def parse_single_parameter_request(command: int, payload: bytes) -> list[str]:
    parameter_id = command & 0xFF
    parameter_name = DATA_PARAMETER_NAMES.get(
        parameter_id, f"未知参数(0x{parameter_id:02X})"
    )
    data = payload[2:]
    parameter_detail = f"目标参数={parameter_name}(0x{parameter_id:02X})"
    result: list[str] = []
    if len(data) < 2:
        result.extend(
            [
                parameter_detail,
                f"参数数据长度不足（{len(data)} 字节）",
                f"参数原始数据={hex_bytes(data)}",
            ]
        )
        return result

    value = data[1]
    if parameter_id == 0x01:
        result.append(f"电源={'开机' if value else '关机'}")
    elif parameter_id == 0x02:
        result.append(f"目标温度={16 + value}°C")
    elif parameter_id == 0x03:
        result.append(
            f"纵向摆风={VERTICAL_SWING_NAMES.get(value, f'未知(0x{value:02X})')}"
        )
    elif parameter_id == 0x04:
        result.append(f"模式={MODE_NAMES.get(value, f'未知(0x{value:02X})')}")
    elif parameter_id == 0x05:
        result.append(f"风速={FAN_NAMES.get(value, f'未知(0x{value:02X})')}")
    elif parameter_id == 0x07:
        result.append(f"温标={'华氏' if value else '摄氏'}")
    elif parameter_id == 0x0C:
        result.append(
            f"横向摆风={HORIZONTAL_SWING_NAMES.get(value, f'未知(0x{value:02X})')}"
        )
    elif parameter_id == 0x16:
        result.append(f"蜂鸣反馈={'关闭' if value else '开启'}")
    elif parameter_id in DATA_PARAMETER_NAMES:
        result.append(f"{parameter_name}={switch_state(bool(value))}")
    else:
        result.append(f"目标值=0x{value:02X}")

    result.append(parameter_detail)
    result.append(f"参数保留字节=0x{data[0]:02X}")
    if len(data) > 2:
        result.append(f"请求扩展数据={hex_bytes(data[2:])}")
    return result


def describe_frame(frame: Frame) -> tuple[str | None, list[str]]:
    payload = frame.payload
    command = frame.subcommand

    if frame.frame_type == 0x73:
        return "查询空调告警状态", no_data_details(payload, "请求")
    if frame.frame_type == 0x74:
        return "空调告警状态响应", parse_alarm_status(payload)
    if frame.frame_type == 0xF7:
        if len(payload) == 4:
            connected = payload[1] == 0
            return "Wi-Fi 模块上报网络状态", [
                f"网络={'已连接' if connected else f'状态码 0x{payload[1]:02X}'}",
                f"信号质量={payload[3]}%",
                f"网络状态保留数据={payload[0]:02X}{payload[2]:02X}",
            ]
        return "Wi-Fi 模块上报网络状态", [
            f"未识别的数据长度={len(payload)}",
            f"网络状态原始数据={hex_bytes(payload)}",
        ]
    if frame.frame_type == 0x05:
        return "确认收到上一条消息", no_data_details(payload, "响应")
    if frame.frame_type == 0xFC:
        return "查询管理信息", no_data_details(payload, "请求")
    if frame.frame_type == 0xFD:
        return "管理信息响应", [
            f"管理数据={hex_bytes(payload) if payload else '无'}"
        ]

    if frame.frame_type == 0x01:
        if command == 0x4D01:
            return "查询 hOn 常规运行状态", no_data_details(payload[2:], "请求")
        if command == 0x4DFE:
            return "查询 hOn BigData 扩展状态", no_data_details(payload[2:], "请求")
        if command is not None and command >> 8 == 0x5D:
            parameter_name = DATA_PARAMETER_NAMES.get(command & 0xFF)
            title = (
                (
                    "设置空调电源"
                    if command & 0xFF == 0x01
                    else f"设置{parameter_name}"
                )
                if parameter_name is not None
                else "设置 hOn 单项参数"
            )
            return title, parse_single_parameter_request(command, payload)
        if command == 0x6001:
            details = parse_hon_control(payload, exhaustive=True)
            if len(payload) > 12:
                details.append(f"请求扩展数据={hex_bytes(payload[12:])}")
            return "设置 hOn 组合运行参数", details

    if frame.frame_type in (0x02, 0x06):
        if command == 0x6D01:
            return "hOn 常规运行状态响应", parse_hon_status(payload)
        if command == 0x7D01:
            details = parse_hon_status(payload, include_trailing_extension=False)
            details.extend(parse_hon_big_data(payload))
            return "hOn BigData 扩展状态响应", details
        if command is not None and command >> 8 == 0x5D:
            parameter_name = DATA_PARAMETER_NAMES.get(command & 0xFF)
            title = (
                f"设置{parameter_name}响应"
                if parameter_name is not None
                else "设置 hOn 单项参数响应"
            )
            return title, parse_hon_status(payload)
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
        self._exchanges: dict[tuple[str, str, int], PendingExchange] = {}
        self._current_exchanges: dict[tuple[str, str], int] = {}
        self._announced_sessions: set[tuple[str, str]] = set()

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
        session_key = (device, session)
        if session_key not in self._announced_sessions:
            print(
                f"\n[抓包会话] device={device} session={session} label={label}",
                flush=True,
            )
            self._announced_sessions.add(session_key)
        for value in records:
            record, data = validate_record(value)
            self._feed_record(device, session, record, data)

        self._finish_completed_exchange(device, session)
        self._seen_batches.add(batch_id)
        return True

    def close(self) -> None:
        for device, session in list(self._current_exchanges):
            self._flush_exchange_streams(device, session)
            self._finish_current_exchange(device, session)

    def _feed_record(
        self, device: str, session: str, record: dict[str, Any], data: bytes
    ) -> None:
        record["_device"] = device
        record["_session"] = session
        self._select_exchange(device, session, record)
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
            self._collect_raw(
                stream.first_record or record, bytes(stream.data), "帧间超时"
            )
            stream.data.clear()
            stream.first_record = None

        if not stream.data:
            stream.first_record = record
        stream.data.extend(data)
        stream.last_monotonic_us = timestamp
        self._drain_stream(stream, record)

        exchange = self._exchange_for(device, session, record)
        if int(record.get("dropped_before", 0)) > 0:
            exchange.evidence_lost = True

        if int(record.get("flags", 0)) & (1 << 1):
            self._flush_exchange_streams(device, session)
            self._finish_current_exchange(device, session)

    def _select_exchange(
        self, device: str, session: str, record: dict[str, Any]
    ) -> None:
        session_key = (device, session)
        sequence = int(record.get("exchange_sequence", 0))
        current = self._current_exchanges.get(session_key)
        if current is not None and int(record.get("dropped_before", 0)) > 0:
            previous = self._exchanges.get((device, session, current))
            if previous is not None:
                previous.evidence_lost = True
        if current is not None and current != sequence:
            self._flush_exchange_streams(device, session)
            self._finish_current_exchange(device, session)
        self._current_exchanges[session_key] = sequence
        self._exchange_for(device, session, record)

    def _exchange_for(
        self, device: str, session: str, record: dict[str, Any]
    ) -> PendingExchange:
        sequence = int(record.get("exchange_sequence", 0))
        key = (device, session, sequence)
        exchange = self._exchanges.get(key)
        if exchange is None:
            origin = str(record.get("origin", ""))
            initiator = (
                origin
                if origin in {"ha_bypass", "proxy_poll"}
                else str(record.get("initiator", "?"))
            )
            exchange = PendingExchange(
                device=device,
                session=session,
                sequence=sequence,
                initiator=initiator,
                items=[],
            )
            self._exchanges[key] = exchange
        return exchange

    def _flush_exchange_streams(self, device: str, session: str) -> None:
        for (stream_device, stream_session, _direction), stream in self._streams.items():
            if (
                stream_device != device
                or stream_session != session
                or not stream.data
                or stream.first_record is None
            ):
                continue
            self._collect_raw(
                stream.first_record, bytes(stream.data), "帧间超时"
            )
            stream.data.clear()
            stream.first_record = None

    def _finish_completed_exchange(self, device: str, session: str) -> None:
        session_key = (device, session)
        sequence = self._current_exchanges.get(session_key)
        if sequence is None:
            return
        exchange = self._exchanges.get((device, session, sequence))
        if exchange is None or not exchange.has_response:
            return
        pending = any(
            stream.data
            and stream.first_record is not None
            and int(stream.first_record.get("exchange_sequence", 0)) == sequence
            for (stream_device, stream_session, _direction), stream in self._streams.items()
            if stream_device == device and stream_session == session
        )
        if not pending:
            self._finish_current_exchange(device, session)

    def _finish_current_exchange(self, device: str, session: str) -> None:
        session_key = (device, session)
        sequence = self._current_exchanges.pop(session_key, None)
        if sequence is None:
            return
        exchange = self._exchanges.pop((device, session, sequence), None)
        if exchange is not None and exchange.items:
            self._render_exchange(exchange)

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
                        self._collect_raw(
                            stream.first_record or current_record,
                            bytes(stream.data),
                            "无法识别帧头",
                        )
                        stream.data.clear()
                        stream.first_record = None
                    return
                raw = bytes(stream.data[:next_header])
                del stream.data[:next_header]
                self._collect_raw(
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
                self._collect_raw(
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
                self._collect_raw(metadata, wire, str(error))
            else:
                self._collect_frame(metadata, frame)
            stream.first_record = current_record if stream.data else None

    @staticmethod
    def _direction(record: dict[str, Any]) -> str:
        direction = {
            "wifi_to_ac": "wifi>ac",
            "ac_to_wifi": "ac>wifi",
        }.get(str(record.get("direction")), str(record.get("direction", "?")))
        if record.get("origin") in {"ha_bypass", "proxy_poll"}:
            direction = "proxy>ac" if direction == "wifi>ac" else "ac>proxy"
        return direction

    def _collect_frame(self, record: dict[str, Any], frame: Frame) -> None:
        exchange = self._exchange_for(
            str(record.get("_device", "?")),
            str(record.get("_session", "?")),
            record,
        )
        exchange.items.append(DisplayItem(record=record, frame=frame))

    def _collect_raw(
        self, record: dict[str, Any], data: bytes, reason: str
    ) -> None:
        exchange = self._exchange_for(
            str(record.get("_device", "?")),
            str(record.get("_session", "?")),
            record,
        )
        exchange.items.append(DisplayItem(record=record, raw=data, reason=reason))

    @staticmethod
    def _format_frame(
        item: DisplayItem, exchange_start_us: int | None = None
    ) -> list[str]:
        record = item.record
        frame = item.frame
        assert frame is not None
        title, details = describe_frame(frame)
        direction = CapturePrinter._direction(record)
        role = str(record.get("role", "request"))
        command = (
            f" cmd=0x{frame.subcommand:04X}" if frame.subcommand is not None else ""
        )
        payload = frame.payload[2:] if frame.subcommand is not None else frame.payload
        payload_field = f" payload=0x{hex_bytes(payload)}" if payload else ""
        prefix = (
            f"{format_record_time(record, exchange_start_us)} "
            f"{direction} seq={record.get('sequence', '?')} "
            f"type=0x{frame.frame_type:02X}{command}"
        )
        if title is None:
            return [
                f"{prefix} len={len(frame.wire)} "
                f"raw={hex_bytes(frame.wire)} | 未知帧"
            ]
        if role == "response":
            metadata = f"{prefix} len={len(frame.wire)}{payload_field}"
        else:
            metadata = f"{prefix}{payload_field} len={len(frame.wire)}"
        description = title
        if details:
            description += " | " + "；".join(details)
        return [metadata, description]

    @staticmethod
    def _format_raw(
        item: DisplayItem, exchange_start_us: int | None = None
    ) -> str:
        record = item.record
        return (
            f"{format_record_time(record, exchange_start_us)} "
            f"{CapturePrinter._direction(record)} "
            f"seq={record.get('sequence', '?')} len={len(item.raw)} "
            f"raw={hex_bytes(item.raw)} | {item.reason}"
        )

    @staticmethod
    def _exchange_status(exchange: PendingExchange) -> str:
        if exchange.has_response:
            return "完成" if exchange.has_parsed_response else "响应无法解析"
        if not exchange.has_parsed_frame:
            return "无法解析"
        if exchange.evidence_lost:
            return "响应可能丢失"
        return "响应丢失"

    @staticmethod
    def _render_exchange(exchange: PendingExchange) -> None:
        initiator = {
            "wifi_module": "Wi-Fi 发起",
            "air_conditioner": "空调发起",
            "ha_bypass": "Home Assistant 发起",
            "proxy_poll": "代理轮询发起",
        }.get(exchange.initiator, exchange.initiator)
        status = CapturePrinter._exchange_status(exchange)
        timestamps = [
            value
            for item in exchange.items
            if (value := record_monotonic_us(item.record)) is not None
        ]
        exchange_start_us = min(timestamps) if timestamps else None
        print(
            f"\n──────────────── EX {exchange.sequence} · "
            f"{initiator} · {status} ────────────────────",
            flush=True,
        )
        previous_role: str | None = None
        reported_gaps: set[int] = set()
        for item in sorted(
            exchange.items, key=lambda value: int(value.record.get("sequence", 0))
        ):
            role = str(item.record.get("role", "?"))
            if previous_role is not None and role != previous_role:
                print(flush=True)
            sequence = int(item.record.get("sequence", 0))
            dropped = int(item.record.get("dropped_before", 0))
            if dropped > 0 and sequence not in reported_gaps:
                print(
                    f"[抓包缺口] {format_record_time(item.record, exchange_start_us)} "
                    f"seq={sequence} 前丢失 {dropped} 条记录",
                    flush=True,
                )
                reported_gaps.add(sequence)
            if item.frame is not None:
                for line in CapturePrinter._format_frame(item, exchange_start_us):
                    print(line, flush=True)
            else:
                print(
                    CapturePrinter._format_raw(item, exchange_start_us),
                    flush=True,
                )
            previous_role = role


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
        printer.close()
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
