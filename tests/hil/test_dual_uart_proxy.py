from __future__ import annotations

import hashlib
import os
import threading
import time

import pytest
import serial

from conftest import BAUD_RATE


def deterministic_payload(size: int, salt: bytes) -> bytes:
    output = bytearray()
    counter = 0
    while len(output) < size:
        output.extend(hashlib.sha256(salt + counter.to_bytes(4, "big")).digest())
        counter += 1
    return bytes(output[:size])


def _first_mismatch(expected: bytes, actual: bytes) -> int | None:
    for offset, (expected_byte, actual_byte) in enumerate(zip(expected, actual)):
        if expected_byte != actual_byte:
            return offset
    if len(expected) != len(actual):
        return min(len(expected), len(actual))
    return None


def _hex_context(data: bytes, offset: int, radius: int = 8) -> str:
    start = max(0, offset - radius)
    end = min(len(data), offset + radius)
    return f"[{start}:{end}] {data[start:end].hex(' ')}"


def _fail(reporter, direction: str, reason: str, details: list[str]) -> None:
    reporter.line("FAIL", f"{direction}: {reason}")
    for detail in details:
        reporter.line("DATA", detail)
    pytest.fail(f"{direction}: {reason} (details above)", pytrace=False)


@pytest.mark.hil
@pytest.mark.parametrize(
    ("source_index", "target_index", "direction", "salt", "wiring"),
    [
        (
            0,
            1,
            "wifi-to-ac",
            b"wifi-to-ac",
            "source TX -> DUT GPIO19; DUT GPIO1 -> target RX",
        ),
        (
            1,
            0,
            "ac-to-wifi",
            b"ac-to-wifi",
            "source TX -> DUT GPIO2; DUT GPIO4 -> target RX",
        ),
    ],
    ids=["wifi-to-ac", "ac-to-wifi"],
)
def test_bidirectional_transparent_relay(
    hil_ports,
    hil_iteration,
    source_index,
    target_index,
    direction,
    salt,
    wiring,
):
    case_name = f"{direction}/round-{hil_iteration}"
    try:
        size = int(os.getenv("HIL_STREAM_BYTES", "4096"))
    except ValueError:
        _fail(
            hil_ports.reporter,
            case_name,
            "invalid HIL_STREAM_BYTES",
            [f"value={os.getenv('HIL_STREAM_BYTES')!r}; expected a positive integer"],
        )
    if size <= 0:
        _fail(
            hil_ports.reporter,
            case_name,
            "invalid HIL_STREAM_BYTES",
            [f"value={size}; expected a positive integer"],
        )

    payload = deterministic_payload(size, salt + hil_iteration.to_bytes(4, "big"))
    source = hil_ports[source_index]
    target = hil_ports[target_index]
    reporter = hil_ports.reporter
    settings = hil_ports.settings

    for port in hil_ports:
        port.reset_input_buffer()
        port.reset_output_buffer()
    time.sleep(0.2)

    wire_seconds = size * 10 / BAUD_RATE
    overall_timeout = wire_seconds * 1.5 + settings.safety_margin
    reporter.line(
        "START",
        (
            f"{case_name}: {source.port} -> {target.port}, bytes={size}, "
            f"estimated_wire_time={wire_seconds:.2f}s, deadline={overall_timeout:.2f}s"
        ),
    )
    reporter.line("WIRE", f"{case_name}: {wiring}; both adapters must share DUT GND")

    received = bytearray()
    receive_lock = threading.Lock()
    stop_reader = threading.Event()
    reader_errors: list[Exception] = []
    receive_completed_at: list[float] = []

    def receive() -> None:
        try:
            while not stop_reader.is_set():
                chunk = target.read(settings.chunk_size)
                if chunk:
                    with receive_lock:
                        previous_size = len(received)
                        received.extend(chunk)
                        if (
                            previous_size < size <= len(received)
                            and not receive_completed_at
                        ):
                            receive_completed_at.append(time.monotonic())
        except (OSError, serial.SerialException) as error:
            reader_errors.append(error)
            stop_reader.set()

    reader = threading.Thread(target=receive, name=f"hil-{direction}-rx", daemon=True)
    started_at = time.monotonic()
    last_received_at = started_at
    last_received_count = 0
    next_progress_at = started_at + settings.progress_interval
    sent = 0
    failure_reason: str | None = None
    next_send_at = started_at
    reader.start()

    def observe_progress(now: float) -> str | None:
        nonlocal last_received_at, last_received_count, next_progress_at
        with receive_lock:
            received_count = len(received)

        if reader_errors:
            return f"target serial error: {reader_errors[0]}"
        if received_count != last_received_count:
            last_received_count = received_count
            last_received_at = now
        if received_count < size:
            if received_count == 0 and now - started_at >= settings.first_byte_timeout:
                return f"no first byte received within {settings.first_byte_timeout:.1f}s"
            if received_count > 0 and now - last_received_at >= settings.stall_timeout:
                return (
                    f"receive stalled for {settings.stall_timeout:.1f}s "
                    f"at {received_count}/{size} bytes"
                )
        if received_count > size:
            return f"target emitted {received_count - size} unexpected trailing bytes"
        if now - started_at >= overall_timeout:
            return f"overall deadline exceeded ({overall_timeout:.1f}s)"
        if now >= next_progress_at:
            reporter.line(
                "PROGRESS",
                (
                    f"{case_name}: sent={sent}/{size}, received={received_count}/{size} "
                    f"({received_count / size:.0%}), elapsed={now - started_at:.1f}s"
                ),
            )
            next_progress_at = now + settings.progress_interval
        return None

    try:
        while sent < size and not stop_reader.is_set():
            chunk = payload[sent : sent + settings.chunk_size]
            written = source.write(chunk)
            if written <= 0:
                failure_reason = "source serial port accepted zero bytes"
                break
            sent += written
            # USB serial drivers can buffer much faster than the configured UART.
            # Pace host writes to the actual 8N1 wire rate so this remains a
            # functional line-rate test instead of a USB-buffer pressure test.
            next_send_at += written * 10 / BAUD_RATE
            send_delay = next_send_at - time.monotonic()
            if send_delay > 0:
                time.sleep(send_delay)
            failure_reason = observe_progress(time.monotonic())
            if failure_reason is not None:
                break

        while failure_reason is None:
            now = time.monotonic()
            with receive_lock:
                received_count = len(received)

            if received_count >= size:
                failure_reason = observe_progress(now)
                if failure_reason is not None:
                    break
                if now - last_received_at >= settings.quiet_time:
                    break
                time.sleep(0.02)
                continue
            failure_reason = observe_progress(now)
            time.sleep(0.02)
    except (OSError, serial.SerialException) as error:
        failure_reason = f"source serial error: {error}"
    finally:
        stop_reader.set()
        reader.join(timeout=1.0)

    elapsed = time.monotonic() - started_at
    actual = bytes(received)
    if failure_reason is not None:
        _fail(
            reporter,
            case_name,
            failure_reason,
            [
                f"source={source.port}, target={target.port}",
                f"sent={sent}/{size}, received={len(actual)}/{size}, elapsed={elapsed:.2f}s",
                f"wiring={wiring}; common GND required",
            ],
        )

    mismatch = _first_mismatch(payload, actual)
    if mismatch is not None:
        _fail(
            reporter,
            case_name,
            f"payload differs at byte offset {mismatch}",
            [
                f"source={source.port}, target={target.port}",
                f"expected={_hex_context(payload, mismatch)}",
                f"received={_hex_context(actual, mismatch)}",
                f"sent={sent}/{size}, received={len(actual)}/{size}, elapsed={elapsed:.2f}s",
            ],
        )

    transfer_elapsed = (
        receive_completed_at[0] - started_at if receive_completed_at else elapsed
    )
    throughput = size / max(transfer_elapsed, 0.001)
    payload_capacity = BAUD_RATE / 10
    line_rate = throughput / payload_capacity
    if wire_seconds >= 1.0 and line_rate < settings.min_line_rate:
        _fail(
            reporter,
            case_name,
            (
                f"throughput below {settings.min_line_rate:.0%} of the "
                f"{BAUD_RATE}-baud 8N1 payload capacity"
            ),
            [
                f"source={source.port}, target={target.port}",
                (
                    f"bytes={size}, transfer_time={transfer_elapsed:.2f}s, "
                    f"throughput={throughput:.0f} B/s, line_rate={line_rate:.1%}"
                ),
            ],
        )

    reporter.line(
        "PASS",
        (
            f"{case_name}: bytes={size}, transfer_time={transfer_elapsed:.2f}s, "
            f"throughput={throughput:.0f} B/s, line_rate={line_rate:.1%}, "
            f"extra_bytes=0"
        ),
    )
