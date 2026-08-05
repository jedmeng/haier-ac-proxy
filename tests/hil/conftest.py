from __future__ import annotations

import os
import sys
import threading
from dataclasses import dataclass

import pytest
import serial
from serial.tools import list_ports


BAUD_RATE = 9600


class HilReporter:
    def __init__(self, terminal) -> None:
        self._lock = threading.Lock()
        self._terminal = terminal

    def line(self, level: str, message: str) -> None:
        with self._lock:
            line = f"[HIL][{level}] {message}"
            if self._terminal is not None:
                self._terminal.write_line(line)
            else:
                sys.__stdout__.write(f"\n{line}\n")
                sys.__stdout__.flush()


@dataclass(frozen=True)
class HilSettings:
    safety_margin: float
    first_byte_timeout: float
    stall_timeout: float
    quiet_time: float
    chunk_size: int
    progress_interval: float
    min_line_rate: float


@dataclass(frozen=True)
class HilPorts:
    wifi: serial.Serial
    ac: serial.Serial
    reporter: HilReporter
    settings: HilSettings

    def __iter__(self):
        return iter((self.wifi, self.ac))

    def __getitem__(self, index: int) -> serial.Serial:
        return (self.wifi, self.ac)[index]


def _positive(value: str) -> float:
    parsed = float(value)
    if parsed <= 0:
        raise pytest.UsageError("HIL timeout values must be greater than zero")
    return parsed


def _positive_int(value: str) -> int:
    parsed = int(value)
    if parsed <= 0:
        raise pytest.UsageError("HIL chunk size must be greater than zero")
    return parsed


def _ratio(value: str) -> float:
    parsed = float(value)
    if not 0 < parsed <= 1:
        raise pytest.UsageError("HIL line-rate ratio must be greater than 0 and at most 1")
    return parsed


def _port_description(device: str) -> str:
    info = next((port for port in list_ports.comports() if port.device == device), None)
    if info is None:
        return "device metadata unavailable"
    usb_id = ""
    if info.vid is not None and info.pid is not None:
        usb_id = f", USB={info.vid:04X}:{info.pid:04X}"
    return f"{info.description or 'unknown device'}{usb_id}"


def pytest_addoption(parser):
    group = parser.getgroup("UART hardware-in-the-loop")
    group.addoption(
        "--hil-timeout",
        action="store",
        type=_positive,
        default=5.0,
        help="extra safety margin added to the calculated wire time (default: 5s)",
    )
    group.addoption(
        "--hil-first-byte-timeout",
        action="store",
        type=_positive,
        default=3.0,
        help="fail if no byte arrives within this time (default: 3s)",
    )
    group.addoption(
        "--hil-stall-timeout",
        action="store",
        type=_positive,
        default=3.0,
        help="fail if receive progress stops for this time (default: 3s)",
    )
    group.addoption(
        "--hil-quiet-time",
        action="store",
        type=_positive,
        default=0.3,
        help="listen for unexpected trailing bytes after a transfer (default: 0.3s)",
    )
    group.addoption(
        "--hil-chunk-size",
        action="store",
        type=_positive_int,
        default=int(os.getenv("HIL_CHUNK_BYTES", "64")),
        help="serial write/read chunk size (default: 64 bytes)",
    )
    group.addoption(
        "--hil-progress-interval",
        action="store",
        type=_positive,
        default=1.0,
        help="seconds between progress updates (default: 1s)",
    )
    group.addoption(
        "--hil-min-line-rate",
        action="store",
        type=_ratio,
        default=0.85,
        help="minimum payload throughput as a fraction of 9600-baud 8N1 capacity (default: 0.85)",
    )
    group.addoption(
        "--hil-iterations",
        action="store",
        type=_positive_int,
        default=_positive_int(os.getenv("HIL_ITERATIONS", "1")),
        help="number of distinct payloads tested in each direction (default: 1)",
    )


def pytest_generate_tests(metafunc):
    if "hil_iteration" not in metafunc.fixturenames:
        return
    iterations = metafunc.config.getoption("--hil-iterations")
    metafunc.parametrize(
        "hil_iteration",
        range(1, iterations + 1),
        ids=[f"round-{iteration}" for iteration in range(1, iterations + 1)],
    )


def pytest_collection_modifyitems(config, items):
    # HIL failures print their own concise diagnostics before failing.
    if items and all(item.get_closest_marker("hil") is not None for item in items):
        config.option.tbstyle = "no"
        config.option.showlocals = False


@pytest.fixture(scope="session")
def hil_ports(request):
    reporter = HilReporter(request.config.pluginmanager.get_plugin("terminalreporter"))
    wifi_port = os.getenv("HIL_WIFI_PORT")
    ac_port = os.getenv("HIL_AC_PORT")
    if not wifi_port or not ac_port:
        pytest.skip("set HIL_WIFI_PORT and HIL_AC_PORT to run hardware tests")
    if wifi_port == ac_port:
        reporter.line("ERROR", "HIL_WIFI_PORT and HIL_AC_PORT must be different")
        pytest.fail("duplicate HIL serial ports (details above)", pytrace=False)

    settings = HilSettings(
        safety_margin=request.config.getoption("--hil-timeout"),
        first_byte_timeout=request.config.getoption("--hil-first-byte-timeout"),
        stall_timeout=request.config.getoption("--hil-stall-timeout"),
        quiet_time=request.config.getoption("--hil-quiet-time"),
        chunk_size=request.config.getoption("--hil-chunk-size"),
        progress_interval=request.config.getoption("--hil-progress-interval"),
        min_line_rate=request.config.getoption("--hil-min-line-rate"),
    )
    reporter.line(
        "PORT",
        (
            f"WiFi adapter: {wifi_port} ({_port_description(wifi_port)}); "
            "TX -> DUT GPIO19, RX <- DUT GPIO4"
        ),
    )
    reporter.line(
        "PORT",
        (
            f"AC adapter:   {ac_port} ({_port_description(ac_port)}); "
            "TX -> DUT GPIO2, RX <- DUT GPIO1"
        ),
    )
    missing_ports = [port for port in (wifi_port, ac_port) if not os.path.exists(port)]
    if missing_ports:
        reporter.line("ERROR", f"serial device not found: {', '.join(missing_ports)}")
        reporter.line(
            "DATA",
            "reconnect the adapter and update HIL_WIFI_PORT/HIL_AC_PORT from the current /dev/cu.* names",
        )
        pytest.fail("HIL serial device not found (details above)", pytrace=False)

    wifi: serial.Serial | None = None
    ac: serial.Serial | None = None
    open_error: Exception | None = None
    try:
        wifi = serial.Serial(
            wifi_port,
            BAUD_RATE,
            timeout=0.1,
            write_timeout=2.0,
            xonxoff=False,
            rtscts=False,
            dsrdtr=False,
        )
        ac = serial.Serial(
            ac_port,
            BAUD_RATE,
            timeout=0.1,
            write_timeout=2.0,
            xonxoff=False,
            rtscts=False,
            dsrdtr=False,
        )
    except (OSError, serial.SerialException) as error:
        if wifi is not None:
            wifi.close()
        if ac is not None:
            ac.close()
        open_error = error
    if open_error is not None:
        reporter.line("ERROR", f"cannot open HIL serial ports: {open_error}")
        pytest.fail("cannot open HIL serial ports (details above)", pytrace=False)

    assert wifi is not None and ac is not None
    try:
        wifi.reset_input_buffer()
        wifi.reset_output_buffer()
        ac.reset_input_buffer()
        ac.reset_output_buffer()
        yield HilPorts(wifi=wifi, ac=ac, reporter=reporter, settings=settings)
    finally:
        wifi.close()
        ac.close()
