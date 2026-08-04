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
    ac_port = os.getenv("HIL_AC_PORT")
    if not wifi_port or not ac_port:
        pytest.skip("set HIL_WIFI_PORT and HIL_AC_PORT to run hardware tests")
    timeout = request.config.getoption("--hil-timeout")
    with (
        serial.Serial(wifi_port, 9600, timeout=timeout) as wifi,
        serial.Serial(ac_port, 9600, timeout=timeout) as ac,
    ):
        wifi.reset_input_buffer()
        ac.reset_input_buffer()
        yield wifi, ac
