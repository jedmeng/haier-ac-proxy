#!/usr/bin/env python3
"""Continuously transmit a UART byte pattern for oscilloscope inspection."""

from __future__ import annotations

import argparse
import termios
import time

import serial


def parse_pattern(value: str) -> bytes:
    normalized = (
        value.replace("0x", "")
        .replace("0X", "")
        .replace(",", " ")
        .replace(":", " ")
    )
    try:
        pattern = bytes.fromhex(normalized)
    except ValueError as error:
        raise argparse.ArgumentTypeError(
            "pattern must contain hexadecimal bytes, for example 55 or 55 AA 00 FF"
        ) from error
    if not pattern:
        raise argparse.ArgumentTypeError("pattern must contain at least one byte")
    return pattern


def parse_positive_int(value: str) -> int:
    parsed = int(value)
    if parsed <= 0:
        raise argparse.ArgumentTypeError("value must be greater than zero")
    return parsed


def parse_positive_float(value: str) -> float:
    parsed = float(value)
    if parsed <= 0:
        raise argparse.ArgumentTypeError("value must be greater than zero")
    return parsed


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Continuously send a UART pattern for oscilloscope inspection."
    )
    parser.add_argument("port", help="serial device, for example /dev/cu.usbserial-83330")
    parser.add_argument(
        "--baud",
        type=parse_positive_int,
        default=9600,
        help="UART baud rate (default: 9600)",
    )
    parser.add_argument(
        "--pattern",
        type=parse_pattern,
        default=parse_pattern("55"),
        help='hex bytes to repeat (default: "55")',
    )
    parser.add_argument(
        "--chunk-size",
        type=parse_positive_int,
        default=64,
        help="bytes submitted per write (default: 64)",
    )
    parser.add_argument(
        "--duration",
        type=parse_positive_float,
        help="stop after this many seconds; by default run until Ctrl-C",
    )
    args = parser.parse_args()

    repeats = (args.chunk_size + len(args.pattern) - 1) // len(args.pattern)
    chunk = (args.pattern * repeats)[: args.chunk_size]
    expected_bytes_per_second = args.baud / 10

    print(
        (
            f"Opening {args.port}: {args.baud} baud, 8N1, "
            f"pattern={args.pattern.hex(' ').upper()}, chunk={len(chunk)} bytes"
        ),
        flush=True,
    )
    print(
        (
            f"Expected payload rate: {expected_bytes_per_second:.0f} B/s. "
            "Probe adapter TX relative to GND; press Ctrl-C to stop."
        ),
        flush=True,
    )
    print(
        (
            "Safety: connect adapter TX only to a UART RX/high-impedance input. "
            "Never connect two TX outputs together."
        ),
        flush=True,
    )

    total = 0
    started_at = time.monotonic()
    next_report_at = started_at + 1.0
    next_send_at = started_at

    try:
        with serial.Serial(
            args.port,
            args.baud,
            bytesize=serial.EIGHTBITS,
            parity=serial.PARITY_NONE,
            stopbits=serial.STOPBITS_ONE,
            timeout=0.1,
            write_timeout=2.0,
            xonxoff=False,
            rtscts=False,
            dsrdtr=False,
        ) as uart:
            uart.reset_output_buffer()
            while True:
                now = time.monotonic()
                if args.duration is not None and now - started_at >= args.duration:
                    break

                written = uart.write(chunk)
                if written <= 0:
                    raise serial.SerialTimeoutException(
                        "serial adapter accepted zero bytes"
                    )
                total += written

                # Keep the host-side USB queue aligned with the configured 8N1
                # wire rate instead of turning this into a buffer pressure test.
                next_send_at += written * 10 / args.baud
                delay = next_send_at - time.monotonic()
                if delay > 0:
                    time.sleep(delay)

                now = time.monotonic()
                if now >= next_report_at:
                    elapsed = now - started_at
                    print(
                        (
                            f"TX active: bytes={total}, elapsed={elapsed:.1f}s, "
                            f"average={total / elapsed:.0f} B/s"
                        ),
                        flush=True,
                    )
                    next_report_at = now + 1.0
    except KeyboardInterrupt:
        print("\nStopped by user.", flush=True)
    except termios.error as error:
        if error.args and error.args[0] == 22:
            print(
                (
                    f"ERROR: macOS rejected the serial settings for {args.port} "
                    "(tcsetattr: Invalid argument)."
                ),
                flush=True,
            )
            print(
                (
                    "The USB-TTL adapter or its driver is not responding normally. "
                    "Disconnect it from the target circuit, unplug and reconnect it "
                    "directly (without a USB hub), confirm its new /dev/cu.* name, "
                    "then test the adapter standalone."
                ),
                flush=True,
            )
        else:
            print(f"ERROR: cannot configure {args.port}: {error}", flush=True)
        return 1
    except (OSError, serial.SerialException) as error:
        print(f"ERROR: cannot transmit on {args.port}: {error}", flush=True)
        return 1

    elapsed = time.monotonic() - started_at
    print(
        f"Finished: bytes={total}, elapsed={elapsed:.2f}s",
        flush=True,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
