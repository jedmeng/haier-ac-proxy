from __future__ import annotations

import os

import pytest
import serial


def pytest_addoption(parser):
    parser.addoption(
        "--hil-timeout",
        action="store",
        type=float,
        default=5.0,
        help="UART HIL round-trip timeout in seconds",
    )


@pytest.fixture(scope="session")
def hil_ports(request):
    wifi_port = os.getenv("HIL_WIFI_PORT")
    air_port = os.getenv("HIL_AIR_PORT")
    if not wifi_port or not air_port:
        pytest.skip("set HIL_WIFI_PORT and HIL_AIR_PORT to run hardware tests")
    timeout = request.config.getoption("--hil-timeout")
    with (
        serial.Serial(wifi_port, 9600, timeout=timeout) as wifi,
        serial.Serial(air_port, 9600, timeout=timeout) as air,
    ):
        wifi.reset_input_buffer()
        air.reset_input_buffer()
        yield wifi, air
