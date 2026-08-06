"""ESPHome 双 UART 空调代理：配置校验、跨组件约束与 C++ 代码生成。"""

from __future__ import annotations

import hashlib
import logging
from urllib.parse import urlparse

import esphome.codegen as cg
from esphome.components import esp32, uart
from esphome.components.esp32.const import KEY_ESP32, KEY_VARIANT, VARIANT_ESP32C3
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_PROTOCOL
from esphome.core import CORE
import esphome.final_validate as fv

CODEOWNERS = []
DEPENDENCIES = ["uart"]
MULTI_CONF = True

_LOGGER = logging.getLogger(__name__)

CONF_AC_UART_ID = "ac_uart_id"
CONF_ENABLED = "enabled"
CONF_WIFI_UART_ID = "wifi_uart_id"
CONF_QUEUE_CAPACITY = "queue_capacity"
CONF_WIFI_RESERVED_SLOTS = "wifi_reserved_slots"
CONF_INTER_BYTE_TIMEOUT = "inter_byte_timeout"
CONF_FRAME_TIMEOUT = "frame_timeout"
CONF_RESPONSE_TIMEOUT = "response_timeout"
CONF_PASSTHROUGH_GUARD_TIME = "passthrough_guard_time"
CONF_DIAGNOSTIC_UPDATE_INTERVAL = "diagnostic_update_interval"
CONF_POLLING = "polling"
CONF_REGULAR_STATUS_INTERVAL = "regular_status_interval"
CONF_EXTENDED_STATUS_INTERVAL = "extended_status_interval"
CONF_MANAGEMENT_INFO_INTERVAL = "management_info_interval"
CONF_ALARM_STATUS_INTERVAL = "alarm_status_interval"
CONF_CAPTURE = "capture"
CONF_SESSION_LABEL = "session_label"
CONF_LOG = "log"
CONF_LOG_MODE = "log_mode"
CONF_UPLOAD = "upload"
CONF_URL = "url"
CONF_HEADERS = "headers"
CONF_VERIFY_SSL = "verify_ssl"
CONF_CONNECT_TIMEOUT = "connect_timeout"
CONF_REQUEST_TIMEOUT = "request_timeout"
CONF_BATCH_RECORDS = "batch_records"
CONF_RETRY_INITIAL = "retry_initial"
CONF_RETRY_MAX = "retry_max"
CONF_MAX_ATTEMPTS = "max_attempts"
CONF_FILTERS = "filters"
CONF_PRIORITY = "priority"
CONF_MATCH = "match"
CONF_FRAME_TYPE = "frame_type"
CONF_SUBCOMMAND = "subcommand"
CONF_PAYLOAD = "payload"
CONF_OFFSET = "offset"
CONF_VALUE = "value"
CONF_MASK = "mask"
CONF_ACTION = "action"
CONF_MODIFY = "modify"

uart_proxy_ns = cg.esphome_ns.namespace("uart_proxy")
UartProxy = uart_proxy_ns.class_("UartProxy", cg.Component)
AdapterKey = uart_proxy_ns.enum("AdapterKey", True)
FilterAction = uart_proxy_ns.enum("FilterAction", True)
DiagnosticMetric = uart_proxy_ns.enum("DiagnosticMetric", True)
DiagnosticText = uart_proxy_ns.enum("DiagnosticText", True)
CaptureLogMode = uart_proxy_ns.enum("CaptureLogMode", True)
HonNumericMetric = uart_proxy_ns.enum("HonNumericMetric", True)
HonTextMetric = uart_proxy_ns.enum("HonTextMetric", True)
HonBinaryMetric = uart_proxy_ns.enum("HonBinaryMetric", True)
HonSwitchFeature = uart_proxy_ns.enum("HonSwitchFeature", True)
HonButtonAction = uart_proxy_ns.enum("HonButtonAction", True)
HonSelectFeature = uart_proxy_ns.enum("HonSelectFeature", True)
HonPollKind = uart_proxy_ns.enum("HonPollKind", True)

PROTOCOLS = {
    # 协议在编译期静态选择；这里的字符串必须与 C++ AdapterKey 映射一致。
    "hon": AdapterKey.HON,
    "smartair2": AdapterKey.SMARTAIR2,
}
FILTER_ACTIONS = {
    "pass": FilterAction.PASS,
    "drop": FilterAction.DROP,
    "modify": FilterAction.MODIFY,
}
CAPTURE_LOG_MODES = {
    "full": CaptureLogMode.FULL,
    "compact": CaptureLogMode.COMPACT,
}
HON_POLL_KINDS = {
    CONF_REGULAR_STATUS_INTERVAL: HonPollKind.REGULAR_STATUS,
    CONF_EXTENDED_STATUS_INTERVAL: HonPollKind.EXTENDED_STATUS,
    CONF_MANAGEMENT_INFO_INTERVAL: HonPollKind.MANAGEMENT_INFO,
    CONF_ALARM_STATUS_INTERVAL: HonPollKind.ALARM_STATUS,
}
FORBIDDEN_HEADERS = {"host", "content-length", "content-type"}


def validate_hon_child(config, parent_key):
    """Ensure hOn-only entity platforms are attached to an hOn proxy."""
    path = fv.full_config.get().get_path_for_id(config[parent_key])[:-1]
    hub = fv.full_config.get().get_config_for_path(path)
    protocol = hub.get(CONF_PROTOCOL)
    if protocol is None or str(protocol).split("::")[-1].lower() != "hon":
        raise cv.Invalid("uart_proxy hOn entities require protocol: hon")
    return config


def _milliseconds(value) -> int:
    return int(value.total_milliseconds)

def _time_range(minimum_ms: int, maximum_ms: int):
    """创建毫秒范围校验器，避免超时配置破坏状态机的有界假设。"""
    def validate(value):
        milliseconds = _milliseconds(value)
        if milliseconds < minimum_ms or milliseconds > maximum_ms:
            raise cv.Invalid(
                f"time must be between {minimum_ms}ms and {maximum_ms}ms"
            )
        return value

    return validate

def _validate_upload_url(value):
    """抓包只允许出站 HTTP(S)，且限制 URL 长度以约束设备端字符串内存。"""
    value = cv.string_strict(value)
    parsed = urlparse(value)
    if parsed.scheme.lower() not in {"http", "https"} or not parsed.netloc:
        raise cv.Invalid(
            "capture upload URL must be an absolute http:// or https:// URL"
        )
    if len(value.encode("utf-8")) > 256:
        raise cv.Invalid("capture upload URL must not exceed 256 UTF-8 bytes")
    return value


def _validate_session_label(value):
    value = cv.string(value)
    if len(value.encode("utf-8")) > 48:
        raise cv.Invalid("session_label must not exceed 48 UTF-8 bytes")
    return value


def _validate_headers(value):
    """限制自定义 header，并保护由 HTTP 客户端统一管理的协议字段。"""
    value = cv.Schema({cv.string_strict: cv.string})(value)
    if len(value) > 8:
        raise cv.Invalid("at most 8 capture upload headers are supported")
    seen = set()
    for name in value:
        normalized = name.strip().lower()
        if not normalized or normalized in seen:
            raise cv.Invalid(f"duplicate or empty HTTP header: {name!r}")
        if normalized in FORBIDDEN_HEADERS:
            raise cv.Invalid(f"HTTP header {name!r} is managed by the component")
        seen.add(normalized)
    return value


BYTE_LIST = cv.All(cv.ensure_list(cv.hex_uint8_t), cv.Length(min=1, max=32))

PAYLOAD_MATCH_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_OFFSET): cv.int_range(min=0, max=511),
        cv.Required(CONF_VALUE): BYTE_LIST,
        cv.Optional(CONF_MASK): BYTE_LIST,
    }
)

WRITE_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_OFFSET): cv.int_range(min=0, max=511),
        cv.Required(CONF_VALUE): BYTE_LIST,
        cv.Optional(CONF_MASK): BYTE_LIST,
    }
)


def _validate_masked_bytes(config):
    # 未写 mask 等价于每个字节全匹配/全写入，减少常见规则的配置噪音。
    value = config[CONF_VALUE]
    mask = config.get(CONF_MASK)
    if mask is None:
        config[CONF_MASK] = [0xFF] * len(value)
    elif len(mask) != len(value):
        raise cv.Invalid("mask length must equal value length")
    return config


PAYLOAD_MATCH_SCHEMA = cv.All(PAYLOAD_MATCH_SCHEMA, _validate_masked_bytes)
WRITE_SCHEMA = cv.All(WRITE_SCHEMA, _validate_masked_bytes)

MATCH_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_FRAME_TYPE): cv.hex_uint8_t,
        cv.Optional(CONF_SUBCOMMAND): cv.hex_uint16_t,
        cv.Optional(CONF_PAYLOAD): PAYLOAD_MATCH_SCHEMA,
    }
)

ACTION_SCHEMA = cv.Any(
    cv.one_of("pass", "drop", lower=True),
    cv.Schema(
        {
            cv.Required(CONF_MODIFY): cv.All(
                cv.ensure_list(WRITE_SCHEMA), cv.Length(min=1, max=8)
            )
        }
    ),
)

FILTER_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_ID): cv.string_strict,
        cv.Optional(CONF_PRIORITY, default=100): cv.int_range(min=0, max=65535),
        cv.Optional(CONF_ENABLED, default=True): cv.boolean,
        cv.Required(CONF_MATCH): MATCH_SCHEMA,
        cv.Required(CONF_ACTION): ACTION_SCHEMA,
    }
)

UPLOAD_SCHEMA = cv.Schema(
    {
        # 保持旧配置兼容：出现 upload: 时默认开启上传。显式关闭时 URL 可省略。
        cv.Optional(CONF_ENABLED, default=True): cv.boolean,
        cv.Optional(CONF_URL): _validate_upload_url,
        cv.Optional(CONF_HEADERS, default={}): _validate_headers,
        cv.Optional(CONF_VERIFY_SSL, default=True): cv.boolean,
        cv.Optional(CONF_CONNECT_TIMEOUT, default="3s"): cv.All(
            cv.positive_time_period_milliseconds,
            _time_range(1000, 15000),
        ),
        cv.Optional(CONF_REQUEST_TIMEOUT, default="5s"): cv.All(
            cv.positive_time_period_milliseconds,
            _time_range(1000, 30000),
        ),
        cv.Optional(CONF_BATCH_RECORDS, default=8): cv.int_range(min=1, max=8),
        cv.Optional(CONF_RETRY_INITIAL, default="1s"): cv.All(
            cv.positive_time_period_milliseconds,
            _time_range(1000, 60000),
        ),
        cv.Optional(CONF_RETRY_MAX, default="60s"): cv.All(
            cv.positive_time_period_milliseconds,
            _time_range(1000, 300000),
        ),
        cv.Optional(CONF_MAX_ATTEMPTS, default=5): cv.int_range(min=1, max=20),
    }
)

CAPTURE_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_ENABLED, default=False): cv.boolean,
        cv.Optional(CONF_SESSION_LABEL, default=""): _validate_session_label,
        cv.Optional(CONF_LOG, default=False): cv.boolean,
        cv.Optional(CONF_LOG_MODE, default="full"): cv.one_of(
            *CAPTURE_LOG_MODES, lower=True
        ),
        cv.Optional(CONF_UPLOAD): UPLOAD_SCHEMA,
    }
)

POLL_INTERVAL = cv.All(
    cv.positive_time_period_milliseconds,
    _time_range(0, 86400000),
)

HON_POLLING_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_ENABLED, default=True): cv.boolean,
        cv.Optional(CONF_REGULAR_STATUS_INTERVAL, default="10s"): POLL_INTERVAL,
        cv.Optional(CONF_EXTENDED_STATUS_INTERVAL, default="120s"): POLL_INTERVAL,
        cv.Optional(CONF_MANAGEMENT_INFO_INTERVAL, default="10s"): POLL_INTERVAL,
        cv.Optional(CONF_ALARM_STATUS_INTERVAL, default="10s"): POLL_INTERVAL,
    }
)


def _validate_filter(config):
    """执行单条规则内部、仅靠字段 schema 无法表达的交叉校验。"""
    match = config[CONF_MATCH]
    if not match:
        raise cv.Invalid("each filter must contain at least one match field")
    action = config[CONF_ACTION]
    if isinstance(action, dict):
        writes = sorted(action[CONF_MODIFY], key=lambda item: item[CONF_OFFSET])
        previous_end = -1
        for write in writes:
            if write[CONF_OFFSET] < previous_end:
                raise cv.Invalid("modify writes in one rule must not overlap")
            previous_end = write[CONF_OFFSET] + len(write[CONF_VALUE])
    return config


def _validate_hub(config):
    """校验代理级资源、时序和能力组合关系。"""
    if config[CONF_AC_UART_ID] == config[CONF_WIFI_UART_ID]:
        raise cv.Invalid("ac_uart_id and wifi_uart_id must reference different UARTs")
    if config[CONF_WIFI_RESERVED_SLOTS] >= config[CONF_QUEUE_CAPACITY]:
        raise cv.Invalid("wifi_reserved_slots must be smaller than queue_capacity")
    if _milliseconds(config[CONF_FRAME_TIMEOUT]) <= _milliseconds(config[CONF_INTER_BYTE_TIMEOUT]):
        raise cv.Invalid("frame_timeout must be greater than inter_byte_timeout")
    if CONF_FILTERS in config and CONF_PROTOCOL not in config:
        raise cv.Invalid("filters require an explicitly configured protocol adapter")
    if CONF_POLLING in config:
        protocol = config.get(CONF_PROTOCOL)
        if protocol is None or str(protocol).split("::")[-1].lower() != "hon":
            raise cv.Invalid("polling requires protocol: hon")
    if CONF_CAPTURE in config:
        capture = config[CONF_CAPTURE]
        if CONF_UPLOAD in capture:
            upload = capture[CONF_UPLOAD]
            if upload[CONF_ENABLED] and CONF_URL not in upload:
                raise cv.Invalid("capture.upload.enabled requires capture.upload.url")
            if _milliseconds(upload[CONF_RETRY_MAX]) < _milliseconds(upload[CONF_RETRY_INITIAL]):
                raise cv.Invalid("retry_max must be greater than or equal to retry_initial")
            if upload[CONF_ENABLED]:
                scheme = urlparse(upload[CONF_URL]).scheme.lower()
                if scheme == "http":
                    _LOGGER.warning("Capture upload over HTTP is unencrypted")
                elif not upload[CONF_VERIFY_SSL]:
                    _LOGGER.warning("TLS certificate verification is disabled for capture upload")
    ids = [item[CONF_ID] for item in config.get(CONF_FILTERS, [])]
    if len(ids) != len(set(ids)):
        raise cv.Invalid("filter IDs must be unique")
    if _milliseconds(config[CONF_PASSTHROUGH_GUARD_TIME]) < 200:
        _LOGGER.warning(
            "passthrough_guard_time below 200ms may make unknown/raw request-response "
            "boundaries ambiguous"
        )
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(UartProxy),
            cv.Required(CONF_AC_UART_ID): cv.use_id(uart.UARTComponent),
            cv.Required(CONF_WIFI_UART_ID): cv.use_id(uart.UARTComponent),
            cv.Optional(CONF_PROTOCOL): cv.enum(PROTOCOLS, lower=True),
            cv.Optional(CONF_QUEUE_CAPACITY, default=8): cv.int_range(min=2, max=16),
            cv.Optional(CONF_WIFI_RESERVED_SLOTS, default=2): cv.int_range(min=1, max=15),
            cv.Optional(CONF_INTER_BYTE_TIMEOUT, default="20ms"): cv.All(
                cv.positive_time_period_milliseconds,
                _time_range(2, 200),
            ),
            cv.Optional(CONF_FRAME_TIMEOUT, default="500ms"): cv.All(
                cv.positive_time_period_milliseconds,
                _time_range(50, 2000),
            ),
            cv.Optional(CONF_RESPONSE_TIMEOUT, default="500ms"): cv.All(
                cv.positive_time_period_milliseconds,
                _time_range(100, 5000),
            ),
            cv.Optional(CONF_PASSTHROUGH_GUARD_TIME, default="250ms"): cv.All(
                cv.positive_time_period_milliseconds,
                _time_range(0, 5000),
            ),
            cv.Optional(CONF_DIAGNOSTIC_UPDATE_INTERVAL, default="1s"): cv.All(
                cv.positive_time_period_milliseconds,
                _time_range(250, 60000),
            ),
            cv.Optional(CONF_POLLING): HON_POLLING_SCHEMA,
            cv.Optional(CONF_FILTERS): cv.All(
                cv.ensure_list(cv.All(FILTER_SCHEMA, _validate_filter)),
                cv.Length(max=32),
            ),
            cv.Optional(CONF_CAPTURE): CAPTURE_SCHEMA,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
    cv.only_with_framework("esp-idf"),
    esp32.only_on_variant(supported=[VARIANT_ESP32C3]),
    _validate_hub,
)


def _validate_uart_bus(bus_key):
    """从 ESPHome 完整配置反查 uart:，确保业务端口具备完整双向能力。"""
    def validate(config):
        uart_id = config[bus_key]
        path = fv.full_config.get().get_path_for_id(uart_id)[:-1]
        uart_config = fv.full_config.get().get_config_for_path(path)
        for pin_key in ("tx_pin", "rx_pin"):
            if pin_key not in uart_config:
                raise cv.Invalid(f"{bus_key} UART must configure {pin_key}")
        if uart_config.get("rx_buffer_size", 0) < 512:
            raise cv.Invalid(f"{bus_key} UART rx_buffer_size must be at least 512")
        return config

    return validate


def _final_validate(config):
    # final validation 可以看到 logger 与全部 uart:，用于捕获跨组件硬件冲突。
    if CORE.data[KEY_ESP32][KEY_VARIANT] != VARIANT_ESP32C3:
        raise cv.Invalid("uart_proxy requires an ESP32-C3 target")
    _validate_uart_bus(CONF_AC_UART_ID)(config)
    _validate_uart_bus(CONF_WIFI_UART_ID)(config)

    root_config = fv.full_config.get().get_config_for_path([])
    logger_config = root_config.get("logger")
    if logger_config is not None:
        # baud_rate: 0 表示完全不初始化硬件日志端口，适用于首批 PCB 上
        # GPIO19 已被业务 UART 占用、无法再使用 USB Serial/JTAG 的情况。
        logger_disabled = logger_config.get("baud_rate") == 0
        if not logger_disabled:
            logger_uart = str(logger_config.get("hardware_uart", "")).upper()
            if logger_uart not in {"USB_SERIAL_JTAG", "USB_CDC"}:
                raise cv.Invalid(
                    "ESP32-C3 dual-UART proxy requires logger.hardware_uart to use "
                    "USB_SERIAL_JTAG or USB_CDC, or logger.baud_rate: 0 to disable "
                    "hardware logging"
                )

    pin_owners = {}
    for bus_key in (CONF_AC_UART_ID, CONF_WIFI_UART_ID):
        path = fv.full_config.get().get_path_for_id(config[bus_key])[:-1]
        bus = fv.full_config.get().get_config_for_path(path)
        for role in ("tx_pin", "rx_pin"):
            pin = bus[role]
            number = pin.get("number") if isinstance(pin, dict) else pin
            if number in pin_owners:
                raise cv.Invalid(
                    f"GPIO{number} is shared by {pin_owners[number]} and {bus_key}.{role}"
                )
            pin_owners[number] = f"{bus_key}.{role}"
            if number in {2, 8, 9}:
                _LOGGER.warning(
                    "GPIO%s is a common ESP32-C3 strapping pin; verify board startup behavior",
                    number,
                )
            if number in {18, 19}:
                _LOGGER.warning(
                    "GPIO%s may conflict with native USB Serial/JTAG on ESP32-C3",
                    number,
                )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


def _filter_id(value: str) -> int:
    # 固件只保存 16 位稳定 ID，日志/抓包无需携带可变长度规则字符串。
    return int.from_bytes(hashlib.sha256(value.encode("utf-8")).digest()[:2], "big")


async def to_code(config):
    """把校验通过的 YAML 映射为无歧义的 C++ setter 调用。"""
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    ac_uart = await cg.get_variable(config[CONF_AC_UART_ID])
    wifi_uart = await cg.get_variable(config[CONF_WIFI_UART_ID])
    cg.add(var.set_ac_uart(ac_uart))
    cg.add(var.set_wifi_uart(wifi_uart))

    if CONF_PROTOCOL in config:
        cg.add(var.set_protocol(config[CONF_PROTOCOL]))
    cg.add(var.set_queue_capacity(config[CONF_QUEUE_CAPACITY]))
    cg.add(var.set_wifi_reserved_slots(config[CONF_WIFI_RESERVED_SLOTS]))
    cg.add(var.set_inter_byte_timeout(_milliseconds(config[CONF_INTER_BYTE_TIMEOUT])))
    cg.add(var.set_frame_timeout(_milliseconds(config[CONF_FRAME_TIMEOUT])))
    cg.add(var.set_response_timeout(_milliseconds(config[CONF_RESPONSE_TIMEOUT])))
    cg.add(var.set_passthrough_guard_time(_milliseconds(config[CONF_PASSTHROUGH_GUARD_TIME])))
    cg.add(
        var.set_diagnostic_update_interval(
            _milliseconds(config[CONF_DIAGNOSTIC_UPDATE_INTERVAL])
        )
    )
    polling = config.get(CONF_POLLING)
    if polling is not None:
        cg.add(var.set_hon_polling_enabled(polling[CONF_ENABLED]))
        for interval_key, kind in HON_POLL_KINDS.items():
            cg.add(
                var.set_hon_poll_interval(
                    kind, _milliseconds(polling[interval_key])
                )
            )

    for order, rule in enumerate(config.get(CONF_FILTERS, [])):
        # 规则使用 begin/set/commit 分步构造，避免 codegen 直接生成大型聚合初始化器。
        match = rule[CONF_MATCH]
        action_config = rule[CONF_ACTION]
        action_name = "modify" if isinstance(action_config, dict) else action_config
        cg.add(
            var.begin_filter(
                _filter_id(rule[CONF_ID]),
                rule[CONF_PRIORITY],
                order,
                rule[CONF_ENABLED],
                match.get(CONF_FRAME_TYPE, -1),
                match.get(CONF_SUBCOMMAND, -1),
                FILTER_ACTIONS[action_name],
            )
        )
        if CONF_PAYLOAD in match:
            payload = match[CONF_PAYLOAD]
            cg.add(
                var.set_filter_payload_match(
                    payload[CONF_OFFSET], payload[CONF_VALUE], payload[CONF_MASK]
                )
            )
        if isinstance(action_config, dict):
            for write in action_config[CONF_MODIFY]:
                cg.add(
                    var.add_filter_write(
                        write[CONF_OFFSET], write[CONF_VALUE], write[CONF_MASK]
                    )
                )
        cg.add(var.commit_filter())

    capture = config.get(CONF_CAPTURE)
    if capture is not None:
        cg.add(var.set_capture_enabled(capture[CONF_ENABLED]))
        cg.add(var.set_capture_log_enabled(capture[CONF_LOG]))
        cg.add(var.set_capture_log_mode(CAPTURE_LOG_MODES[capture[CONF_LOG_MODE]]))
        cg.add(var.set_capture_session_label(capture[CONF_SESSION_LABEL]))
        if CONF_UPLOAD in capture:
            upload = capture[CONF_UPLOAD]
            cg.add(var.set_capture_upload_enabled(upload[CONF_ENABLED]))
            if upload[CONF_ENABLED]:
                cg.add(var.set_capture_batch_records(upload[CONF_BATCH_RECORDS]))
                cg.add(var.set_capture_url(upload[CONF_URL]))
                cg.add(var.set_capture_verify_ssl(upload[CONF_VERIFY_SSL]))
                cg.add(var.set_capture_connect_timeout(_milliseconds(upload[CONF_CONNECT_TIMEOUT])))
                cg.add(var.set_capture_request_timeout(_milliseconds(upload[CONF_REQUEST_TIMEOUT])))
                cg.add(
                    var.set_capture_retry(
                        upload[CONF_MAX_ATTEMPTS],
                        _milliseconds(upload[CONF_RETRY_INITIAL]),
                        _milliseconds(upload[CONF_RETRY_MAX]),
                    )
                )
                for name, value in upload[CONF_HEADERS].items():
                    cg.add(var.add_capture_header(name, value))
