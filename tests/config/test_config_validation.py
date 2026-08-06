from __future__ import annotations

from pathlib import Path
import re
import subprocess
import sys

import pytest

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "tests" / "config" / "fixtures"
CONFIGS = ROOT / "configs"


def run_config(path: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, "-m", "esphome", "config", str(path)],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
    )


def test_configs_only_include_common():
    include_pattern = re.compile(r"!include\s+([^\s#]+)")
    for path in CONFIGS.glob("*.yaml"):
        if path.name in {"common-esp32-c3.yaml", "secrets.yaml", "secrets.example.yaml"}:
            continue
        includes = include_pattern.findall(path.read_text(encoding="utf-8"))
        assert includes == ["common-esp32-c3.yaml"], (
            f"{path.name} must include only common-esp32-c3.yaml, got {includes}"
        )


@pytest.mark.parametrize(
    "filename",
    [
        "valid-transparent.yaml",
        "valid-http-capture.yaml",
        "valid-log-only-capture.yaml",
        "valid-disabled-upload.yaml",
        "valid-hon-entities.yaml",
    ],
)
def test_valid_config(filename: str):
    result = run_config(FIXTURES / filename)
    assert result.returncode == 0, result.stdout + result.stderr


@pytest.mark.parametrize(
    ("filename", "message"),
    [
        ("invalid-same-uart.yaml", "must reference different UARTs"),
        ("invalid-legacy-air-uart-id.yaml", "[air_uart_id] is an invalid option"),
        ("invalid-filter-without-protocol.yaml", "require an explicitly configured protocol"),
        ("invalid-polling-with-smartair2.yaml", "polling requires protocol: hon"),
        (
            "invalid-capture-without-upload.yaml",
            "capture.upload.enabled requires capture.upload.url",
        ),
        ("invalid-capture-points.yaml", "[points] is an invalid option"),
        ("invalid-capture-log-mode.yaml", "valid options are 'full', 'compact'"),
        (
            "invalid-upload-scheme.yaml",
            "must be an absolute http:// or https:// URL",
        ),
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
