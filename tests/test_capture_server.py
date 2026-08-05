from __future__ import annotations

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


def test_unknown_frame_falls_back_to_raw(capsys) -> None:
    wire = encode_frame(0x99, b"\x12\x34")
    printer = capture_server.CapturePrinter()
    printer._print_frame(
        {
            "sequence": 1,
            "exchange_sequence": 1,
            "direction": "wifi_to_ac",
            "origin": "relay",
        },
        capture_server.decode_frame(wire),
    )
    output = capsys.readouterr().out
    assert "[未知帧]" in output
    assert f"raw={wire.hex().upper()}" in output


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
