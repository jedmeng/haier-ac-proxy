#!/usr/bin/env python3
"""Run the reproducible host, configuration, firmware, and optional HIL gates."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
EXAMPLES = (
    "examples/esp32-c3-capture-only.yaml",
    "examples/esp32-c3-hon-with-capture.yaml",
    "examples/esp32-c3-hon-normal.yaml",
    "examples/esp32-c3-smartair2.yaml",
)


def run(label: str, command: list[str], environment: dict[str, str]) -> None:
    print(f"\n==> {label}", flush=True)
    subprocess.run(command, cwd=ROOT, env=environment, check=True)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--compile",
        action="store_true",
        help="also compile every ESP32-C3 example (downloads/builds ESP-IDF dependencies)",
    )
    parser.add_argument(
        "--hil",
        action="store_true",
        help="also run tests marked hil; requires HIL_WIFI_PORT and HIL_AIR_PORT",
    )
    args = parser.parse_args()

    environment = os.environ.copy()
    environment.setdefault("UV_CACHE_DIR", str(ROOT / ".uv-cache"))
    environment.setdefault("PLATFORMIO_CORE_DIR", str(ROOT / ".platformio"))
    environment.setdefault("PLATFORMIO_SETTING_ENABLE_TELEMETRY", "no")
    environment.setdefault("PLATFORMIO_SETTING_CHECK_PLATFORMIO_INTERVAL", "9999")
    environment.setdefault("CCACHE_DIR", str(ROOT / ".ccache"))

    run(
        "native core tests",
        [sys.executable, "-m", "platformio", "test", "-e", "native"],
        environment,
    )
    run(
        "ESPHome schema tests",
        [sys.executable, "-m", "pytest", "tests/config", "-q"],
        environment,
    )
    for example in EXAMPLES:
        run(
            f"ESPHome config: {example}",
            [sys.executable, "-m", "esphome", "-q", "config", example],
            environment,
        )
    if args.compile:
        for example in EXAMPLES:
            run(
                f"ESP32-C3 compile: {example}",
                [sys.executable, "-m", "esphome", "compile", example],
                environment,
            )
    if args.hil:
        run(
            "dual-UART hardware-in-the-loop",
            [sys.executable, "-m", "pytest", "tests/hil", "-m", "hil", "-q"],
            environment,
        )

    print("\nAll selected validation gates passed.", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
