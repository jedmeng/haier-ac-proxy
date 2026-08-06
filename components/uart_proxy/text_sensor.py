from __future__ import annotations

import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import (
    DiagnosticText,
    HonTextMetric,
    UartProxy,
    uart_proxy_ns,
    validate_hon_child,
)

DEPENDENCIES = ["uart_proxy"]
CONF_UART_PROXY_ID = "uart_proxy_id"

UartProxyTextSensor = uart_proxy_ns.class_(
    "UartProxyTextSensor", text_sensor.TextSensor, cg.PollingComponent
)
UartProxyHonTextSensor = uart_proxy_ns.class_(
    "UartProxyHonTextSensor", text_sensor.TextSensor, cg.PollingComponent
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

HON_TEXT_METRICS = {
    "protocol_mode": HonTextMetric.PROTOCOL_MODE,
    "special_mode": HonTextMetric.SPECIAL_MODE,
    "vertical_airflow": HonTextMetric.VERTICAL_AIRFLOW,
    "horizontal_airflow": HonTextMetric.HORIZONTAL_AIRFLOW,
    "human_sensing_mode": HonTextMetric.HUMAN_SENSING_MODE,
    "temperature_scale": HonTextMetric.TEMPERATURE_SCALE,
    "pm25_level": HonTextMetric.PM25_LEVEL,
    "air_quality": HonTextMetric.AIR_QUALITY,
    "human_presence": HonTextMetric.HUMAN_PRESENCE,
    "ac_type": HonTextMetric.AC_TYPE,
    "error_status": HonTextMetric.ERROR_STATUS,
    "operation_source": HonTextMetric.OPERATION_SOURCE,
    "homekit_mode": HonTextMetric.HOMEKIT_MODE,
    "cleaning_status": HonTextMetric.CLEANING_STATUS,
    "outdoor_fan_status": HonTextMetric.OUTDOOR_FAN_STATUS,
    "defrost_status": HonTextMetric.DEFROST_STATUS,
    "compressor_status": HonTextMetric.COMPRESSOR_STATUS,
    "indoor_fan_status": HonTextMetric.INDOOR_FAN_STATUS,
    "four_way_valve_status": HonTextMetric.FOUR_WAY_VALVE_STATUS,
    "indoor_electric_heating_status": HonTextMetric.INDOOR_ELECTRIC_HEATING_STATUS,
    "active_alarms": HonTextMetric.ACTIVE_ALARMS,
    "alarm_bitmap": HonTextMetric.ALARM_BITMAP,
    "control_reserved": HonTextMetric.CONTROL_RESERVED,
    "sensor_reserved": HonTextMetric.SENSOR_RESERVED,
    "sensor_extension": HonTextMetric.SENSOR_EXTENSION,
    "big_data_reserved": HonTextMetric.BIG_DATA_RESERVED,
    "management_data": HonTextMetric.MANAGEMENT_DATA,
    "network_state": HonTextMetric.NETWORK_STATE,
    "network_reserved": HonTextMetric.NETWORK_RESERVED,
}

HON_TEXT_SCHEMA = text_sensor.text_sensor_schema(UartProxyHonTextSensor)
HON_DIAGNOSTIC_TEXT_SCHEMA = text_sensor.text_sensor_schema(
    UartProxyHonTextSensor,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
)
HON_PRIMARY_TEXTS = {
    "air_quality",
    "human_presence",
    "cleaning_status",
    "active_alarms",
}

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_UART_PROXY_ID): cv.use_id(UartProxy),
            **{
                cv.Optional(name): DIAGNOSTIC_TEXT_SCHEMA
                for name in METRICS
            },
            **{
                cv.Optional(name): (
                    HON_TEXT_SCHEMA
                    if name in HON_PRIMARY_TEXTS
                    else HON_DIAGNOSTIC_TEXT_SCHEMA
                )
                for name in HON_TEXT_METRICS
            },
        }
    ),
    cv.has_at_least_one_key(*METRICS, *HON_TEXT_METRICS),
)


def _final_validate(config):
    if any(name in config for name in HON_TEXT_METRICS):
        validate_hon_child(config, CONF_UART_PROXY_ID)
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    parent = await cg.get_variable(config[CONF_UART_PROXY_ID])
    for name, metric in METRICS.items():
        if name not in config:
            continue
        var = await text_sensor.new_text_sensor(config[name])
        await cg.register_component(var, {})
        cg.add(var.set_parent(parent))
        cg.add(var.set_metric(metric))
    for name, metric in HON_TEXT_METRICS.items():
        if name not in config:
            continue
        var = await text_sensor.new_text_sensor(config[name])
        await cg.register_component(var, {})
        cg.add(var.set_parent(parent))
        cg.add(var.set_metric(metric))
