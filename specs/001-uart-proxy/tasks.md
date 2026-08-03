# Tasks: ESP32-C3 UART 中继

**Input**: Design documents from `/specs/001-uart-proxy/`

**Prerequisites**: `plan.md`, `spec.md`, `research.md`, `data-model.md`, `contracts/`, `quickstart.md`

**Tests**: Host state-machine tests, ESPHome configuration tests, compile tests, and a dual-UART HIL
harness are required. Hardware-dependent execution may be deferred until matching hardware is available,
but the harness and acceptance assertions must be delivered.

## Phase 1: Setup

**Purpose**: Establish a reproducible ESPHome/PlatformIO/uv project.

- [x] T001 Create repository ignore, license, readme, uv metadata, and PlatformIO configuration in `.gitignore`, `LICENSE`, `README.md`, `pyproject.toml`, and `platformio.ini`
- [x] T002 Create the ESPHome external-component, examples, host-test, config-test, and HIL directory structure described in `specs/001-uart-proxy/plan.md`
- [x] T003 [P] Add shared formatting, compile-warning, and test settings to `platformio.ini` and `pyproject.toml`

---

## Phase 2: Foundational

**Purpose**: Define bounded models and hardware-independent interfaces used by every story.

- [x] T004 Write failing bounded-buffer, diagnostics, and fake-clock tests in `tests/host/test_core_primitives.cpp`
- [x] T005 Implement byte spans, fixed wire buffers, clocks, diagnostics, and common result enums in `components/uart_proxy/core_types.h` and `components/uart_proxy/diagnostics.h`
- [x] T006 Write failing adapter-registry and frame-codec tests in `tests/host/test_frame_codec.cpp` and `tests/host/test_protocol_adapters.cpp`
- [x] T007 Implement the protocol-neutral adapter contract, registry, and bounded Haier transport codec in `components/uart_proxy/protocol_adapter.h`, `components/uart_proxy/adapter_registry.h`, `components/uart_proxy/frame_codec.h`, and `components/uart_proxy/frame_codec.cpp`
- [x] T008 Create host UART/clock fakes and a component-free proxy harness in `tests/host/support/fake_uart.h`, `tests/host/support/fake_clock.h`, and `tests/host/support/proxy_harness.h`
- [x] T009 Add ESPHome hub schema, code generation, UART ownership, pin/logger checks, and cross-option validation in `components/uart_proxy/__init__.py`

**Checkpoint**: Core types and configuration boundary are ready.

---

## Phase 3: User Story 1 - 独立抓包与 HTTPS 上报 (Priority: P1)

**Goal**: Capture actual cross-proxy request/response transmissions without changing relay semantics
and submit bounded JSON batches to a configurable HTTPS endpoint.

**Independent Test**: Replay WiFi-initiated and air-initiated exchanges; verify initiator/role,
ordered raw records and gaps, then verify HTTPS retry behavior while relay output remains identical.

- [x] T010 [P] [US1] Write failing capture-ring and gap-propagation tests in `tests/host/test_capture_ring.cpp`
- [x] T011 [P] [US1] Write failing JSON-envelope and HTTP-result-policy tests in `tests/host/test_capture_upload.cpp`
- [x] T012 [US1] Implement capture records, sessions, request/response classification, fixed ring, and upload batch buffer in `components/uart_proxy/capture_record.h`, `components/uart_proxy/capture_exchange.h`, and `components/uart_proxy/capture_ring.h`
- [x] T013 [US1] Implement deterministic JSON envelope serialization and HTTP result classification in `components/uart_proxy/capture_uploader.h` and `components/uart_proxy/capture_uploader.cpp`
- [x] T014 [US1] Implement the ESP-IDF low-priority HTTPS worker with configurable URL, headers, TLS, timeouts, and retry policy in `components/uart_proxy/http_capture_uploader.h` and `components/uart_proxy/http_capture_uploader.cpp`
- [x] T015 [US1] Integrate fixed capture production and non-blocking uploader polling in `components/uart_proxy/capture_manager.h` and `components/uart_proxy/capture_manager.cpp`
- [x] T016 [US1] Add capture/upload schema and generated configuration wiring in `components/uart_proxy/__init__.py`
- [x] T017 [US1] Add the first-use transparent relay plus capture example in `examples/esp32-c3-capture-only.yaml`

**Checkpoint**: Capture and HTTPS submission work independently of protocol/control features.

---

## Phase 4: User Story 2 - 双向透明中继 (Priority: P2)

**Goal**: Relay arbitrary bytes in both directions with configurable hardware UARTs and no network
dependency.

**Independent Test**: Send fragmented, concatenated, binary-zero, malformed, and full-rate streams in
both directions and compare exact output.

- [x] T018 [P] [US2] Write failing transparent-relay, reset, and overflow tests in `tests/host/test_uart_proxy.cpp`
- [x] T019 [US2] Implement protocol-absent bidirectional streaming and protocol-present frame-aware routing in `components/uart_proxy/uart_proxy.h` and `components/uart_proxy/uart_proxy.cpp`
- [x] T020 [US2] Integrate ESPHome UART devices, setup priority, loop budget, watchdog-safe processing, and reset diagnostics in `components/uart_proxy/uart_proxy.h` and `components/uart_proxy/uart_proxy.cpp`
- [x] T021 [US2] Prove capture on/off output equivalence in `tests/host/test_uart_proxy.cpp`

**Checkpoint**: Original WiFi and air-conditioner communication survives network/API loss.

---

## Phase 5: User Story 3 - HA 旁路事务 (Priority: P3)

**Goal**: Serialize original-WiFi frames and HA-origin commands through one bounded FIFO and correlate
air-conditioner responses.

**Independent Test**: Interleave 100 original and HA transactions; verify order, timeout, busy handling,
and response ownership.

- [x] T022 [P] [US3] Write failing reserved-slot, ordering, timeout, and ownership tests in `tests/host/test_transaction_queue.cpp`
- [x] T023 [US3] Implement fixed transaction queue, admission policy, active transaction state, and timeout recovery in `components/uart_proxy/transaction_queue.h`
- [x] T024 [US3] Integrate queue dispatch and selective air-to-WiFi response gating in `components/uart_proxy/uart_proxy.cpp`
- [x] T025 [US3] Add bypass success, timeout, busy, ambiguity, and unsolicited-status diagnostics in `components/uart_proxy/diagnostics.h`

**Checkpoint**: Bypass commands never interleave bytes with original traffic.

---

## Phase 6: User Story 4 - ESPHome/Home Assistant (Priority: P4)

**Goal**: Expose a standard climate entity plus diagnostics for explicitly selected hOn or SmartAir2
adapters.

**Independent Test**: Compile both protocol examples, simulate state frames and control calls, and verify
traits, generated requests, response-confirmed state, and absence of raw-command services.

- [x] T026 [P] [US4] Write failing hOn/SmartAir2 state and climate-command vector tests in `tests/host/test_protocol_adapters.cpp`
- [x] T027 [US4] Implement passive shadow state and hOn adapter in `components/uart_proxy/hon_adapter.h` and `components/uart_proxy/hon_adapter.cpp`
- [x] T028 [US4] Implement passive shadow state and SmartAir2 adapter in `components/uart_proxy/smartair2_adapter.h` and `components/uart_proxy/smartair2_adapter.cpp`
- [x] T029 [US4] Implement the ESPHome climate platform and code generation in `components/uart_proxy/climate.py`, `components/uart_proxy/uart_proxy_climate.h`, and `components/uart_proxy/uart_proxy_climate.cpp`
- [x] T030 [P] [US4] Implement numeric diagnostic sensors in `components/uart_proxy/sensor.py`
- [x] T031 [P] [US4] Implement state/error diagnostic text sensors in `components/uart_proxy/text_sensor.py`
- [x] T032 [US4] Add hOn observation and normal-use examples plus SmartAir2 example in `examples/esp32-c3-hon-with-capture.yaml`, `examples/esp32-c3-hon-normal.yaml`, and `examples/esp32-c3-smartair2.yaml`

**Checkpoint**: Home Assistant control is available only with an explicit adapter.

---

## Phase 7: User Story 5 - WiFi→空调拦截器 (Priority: P5)

**Goal**: Deterministically pass, drop, or fixed-length modify validated WiFi-origin frames.

**Independent Test**: Replay matching, non-matching, corrupt, fragmented, and overlapping-rule vectors;
verify first-match behavior and integrity-field regeneration.

- [x] T033 [P] [US5] Write failing filter-order, masked-match, drop, modify, and invalid-frame tests in `tests/host/test_interceptor.cpp`
- [x] T034 [US5] Implement immutable rules, masked matching/writes, first-match evaluation, and bounds checks in `components/uart_proxy/interceptor.h` and `components/uart_proxy/interceptor.cpp`
- [x] T035 [US5] Integrate safe adapter re-encoding and filter diagnostics into WiFi→air dispatch in `components/uart_proxy/uart_proxy.cpp`
- [x] T036 [US5] Add filter YAML schema/code generation and compile-time conflict validation in `components/uart_proxy/__init__.py`

**Checkpoint**: Only complete validated frames can be dropped or modified.

---

## Phase 8: Validation and Polish

- [x] T037 [P] Add valid/invalid ESPHome configuration fixtures and pytest validation in `tests/config/`
- [x] T038 [P] Add dual USB-UART HIL harness in `tests/hil/conftest.py` and `tests/hil/test_dual_uart_proxy.py`; use the user-configured external HTTPS endpoint for upload observation rather than implementing a collector
- [x] T039 Add ESP32-C3/ESP-IDF compile checks for all examples to `scripts/validate.py` and validate generated firmware
- [x] T040 Harden malformed lengths, queue/ring overflow, HTTP failure, network loss, and shutdown paths across `components/uart_proxy/`
- [x] T041 Document architecture, wiring, configuration phases, HTTPS envelope, security boundaries, and known limitations in `README.md`
- [x] T042 Run host/config/compile validation, record unavailable hardware-only checks, and reconcile `specs/001-uart-proxy/quickstart.md` (hardware HIL/soak remains an on-device acceptance gate)

---

## Dependencies & Execution Order

- Setup → Foundational → US1/US2 → US3 → US4 → US5 → Validation.
- US1 and US2 share the proxy core but remain independently testable.
- US3 requires frame routing from US2 and adapter contracts from Foundation.
- US4 requires US3 transaction ownership.
- US5 requires the codec and adapters but is independent of HA publishing.

## Parallel Opportunities

- T003 can run beside T001/T002 after paths are known.
- T010/T011, T030/T031, and T037/T038 touch separate files.
- Host tests and corresponding implementation files have independent task boundaries.

## Implementation Strategy

1. Deliver a compiling project with bounded, host-tested primitives.
2. Validate transparent relay and capture equivalence before enabling protocol semantics.
3. Add transaction ownership before Home Assistant controls.
4. Add adapters and filters behind explicit configuration.
5. Compile every example; retain HIL execution as an explicit hardware acceptance gate.
