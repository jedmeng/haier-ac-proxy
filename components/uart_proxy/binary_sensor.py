from __future__ import annotations

import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import (
    HonBinaryMetric,
    UartProxy,
    uart_proxy_ns,
    validate_hon_child,
)

DEPENDENCIES = ["uart_proxy"]
CONF_UART_PROXY_ID = "uart_proxy_id"

UartProxyHonBinarySensor = uart_proxy_ns.class_(
    "UartProxyHonBinarySensor", binary_sensor.BinarySensor, cg.PollingComponent
)

METRICS = {
    "intelligence": HonBinaryMetric.INTELLIGENCE,
    "pmv": HonBinaryMetric.PMV,
    "electric_heating": HonBinaryMetric.ELECTRIC_HEATING,
    "remote_lock": HonBinaryMetric.REMOTE_LOCK,
    "filter_replacement": HonBinaryMetric.FILTER_REPLACEMENT,
    "fresh_air": HonBinaryMetric.FRESH_AIR,
    "humidification": HonBinaryMetric.HUMIDIFICATION,
    "pm25_cleaning": HonBinaryMetric.PM25_CLEANING,
    "formaldehyde_cleaning": HonBinaryMetric.FORMALDEHYDE_CLEANING,
    "light": HonBinaryMetric.LIGHT,
    "energy_saving": HonBinaryMetric.ENERGY_SAVING,
    "error_confirmation": HonBinaryMetric.ERROR_CONFIRMATION,
}

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_UART_PROXY_ID): cv.use_id(UartProxy),
            **{
                cv.Optional(name): binary_sensor.binary_sensor_schema(
                    UartProxyHonBinarySensor,
                    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
                )
                for name in METRICS
            },
        }
    ),
    cv.has_at_least_one_key(*METRICS),
)

FINAL_VALIDATE_SCHEMA = lambda config: validate_hon_child(
    config, CONF_UART_PROXY_ID
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_UART_PROXY_ID])
    for name, metric in METRICS.items():
        if name not in config:
            continue
        var = await binary_sensor.new_binary_sensor(config[name])
        await cg.register_component(var, {})
        cg.add(var.set_parent(parent))
        cg.add(var.set_metric(metric))
