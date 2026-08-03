from __future__ import annotations

from pathlib import Path
import subprocess
import sys

import pytest

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "tests" / "config" / "fixtures"


def run_config(path: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, "-m", "esphome", "config", str(path)],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
    )


@pytest.mark.parametrize(
    "filename",
    [
        "valid-transparent.yaml",
    ],
)
def test_valid_config(filename: str):
    result = run_config(FIXTURES / filename)
    assert result.returncode == 0, result.stdout + result.stderr


@pytest.mark.parametrize(
    ("filename", "message"),
    [
        ("invalid-same-uart.yaml", "must reference different UARTs"),
        ("invalid-filter-without-protocol.yaml", "require an explicitly configured protocol"),
        ("invalid-capture-without-upload.yaml", "requires capture.upload"),
        ("invalid-capture-points.yaml", "[points] is an invalid option"),
        ("invalid-filter-mask.yaml", "mask length must equal value length"),
        (
            "invalid-business-uart-logger.yaml",
            "requires logger.hardware_uart to use USB_SERIAL_JTAG or USB_CDC",
        ),
    ],
)
def test_invalid_config(filename: str, message: str):
    result = run_config(FIXTURES / filename)
    output = result.stdout + result.stderr
    assert result.returncode != 0, output
    assert message in output
