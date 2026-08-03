from __future__ import annotations

import esphome.codegen as cg
from esphome.components import climate
import esphome.config_validation as cv
from esphome.const import CONF_ID
import esphome.final_validate as fv

from . import (
    CONF_PROTOCOL,
    UartProxy,
    uart_proxy_ns,
)

DEPENDENCIES = ["uart_proxy"]
CONF_UART_PROXY_ID = "uart_proxy_id"

UartProxyClimate = uart_proxy_ns.class_(
    "UartProxyClimate", climate.Climate, cg.Component
)

CONFIG_SCHEMA = (
    climate.climate_schema(UartProxyClimate)
    .extend(
        {
            cv.GenerateID(CONF_UART_PROXY_ID): cv.use_id(UartProxy),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)


def _final_validate(config):
    path = fv.full_config.get().get_path_for_id(config[CONF_UART_PROXY_ID])[:-1]
    hub = fv.full_config.get().get_config_for_path(path)
    if CONF_PROTOCOL not in hub:
        raise cv.Invalid("uart_proxy climate requires an explicit protocol adapter")
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await climate.register_climate(var, config)
    parent = await cg.get_variable(config[CONF_UART_PROXY_ID])
    cg.add(var.set_parent(parent))
