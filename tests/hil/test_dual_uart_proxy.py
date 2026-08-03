from __future__ import annotations

import hashlib
import os

import pytest


def deterministic_payload(size: int, salt: bytes) -> bytes:
    output = bytearray()
    counter = 0
    while len(output) < size:
        output.extend(hashlib.sha256(salt + counter.to_bytes(4, "big")).digest())
        counter += 1
    return bytes(output[:size])


@pytest.mark.hil
@pytest.mark.parametrize(
    ("source_index", "target_index", "salt"),
    [(0, 1, b"wifi-to-air"), (1, 0, b"air-to-wifi")],
)
def test_bidirectional_transparent_relay(hil_ports, source_index, target_index, salt):
    size = int(os.getenv("HIL_STREAM_BYTES", str(1024 * 1024)))
    payload = deterministic_payload(size, salt)
    source = hil_ports[source_index]
    target = hil_ports[target_index]
    source.write(payload)
    source.flush()
    received = target.read(size)
    assert received == payload
