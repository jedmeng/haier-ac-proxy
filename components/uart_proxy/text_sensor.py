from __future__ import annotations

import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import DiagnosticText, UartProxy, uart_proxy_ns

DEPENDENCIES = ["uart_proxy"]
CONF_UART_PROXY_ID = "uart_proxy_id"

UartProxyTextSensor = uart_proxy_ns.class_(
    "UartProxyTextSensor", text_sensor.TextSensor, cg.PollingComponent
)

METRICS = {
    "proxy_state": DiagnosticText.PROXY_STATE,
    "active_transaction_origin": DiagnosticText.ACTIVE_ORIGIN,
    "protocol_adapter": DiagnosticText.PROTOCOL_ADAPTER,
    "climate_readiness": DiagnosticText.CLIMATE_READINESS,
    "last_error": DiagnosticText.LAST_ERROR,
    "last_reset_reason": DiagnosticText.LAST_RESET_REASON,
    "capture_session": DiagnosticText.CAPTURE_SESSION,
    "capture_upload_state": DiagnosticText.CAPTURE_UPLOAD_STATE,
}

DIAGNOSTIC_TEXT_SCHEMA = text_sensor.text_sensor_schema(
    UartProxyTextSensor,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_UART_PROXY_ID): cv.use_id(UartProxy),
            **{
                cv.Optional(name): DIAGNOSTIC_TEXT_SCHEMA
                for name in METRICS
            },
        }
    ),
    cv.has_at_least_one_key(*METRICS),
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_UART_PROXY_ID])
    for name, metric in METRICS.items():
        if name not in config:
            continue
        var = await text_sensor.new_text_sensor(config[name])
        await cg.register_component(var, {})
        cg.add(var.set_parent(parent))
        cg.add(var.set_metric(metric))
