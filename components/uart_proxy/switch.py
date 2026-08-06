from __future__ import annotations

import esphome.codegen as cg
from esphome.components import switch
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import (
    HonSwitchFeature,
    UartProxy,
    uart_proxy_ns,
    validate_hon_child,
)

DEPENDENCIES = ["uart_proxy"]
CONF_UART_PROXY_ID = "uart_proxy_id"

UartProxyHonSwitch = uart_proxy_ns.class_(
    "UartProxyHonSwitch", switch.Switch, cg.PollingComponent
)

FEATURES = {
    "display": HonSwitchFeature.DISPLAY,
    "health_mode": HonSwitchFeature.HEALTH_MODE,
    "quiet_mode": HonSwitchFeature.QUIET_MODE,
    "beeper": HonSwitchFeature.BEEPER,
}

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_UART_PROXY_ID): cv.use_id(UartProxy),
            **{
                cv.Optional(name): switch.switch_schema(
                    UartProxyHonSwitch,
                    entity_category=ENTITY_CATEGORY_CONFIG,
                    default_restore_mode="DISABLED",
                )
                for name in FEATURES
            },
        }
    ),
    cv.has_at_least_one_key(*FEATURES),
)

FINAL_VALIDATE_SCHEMA = lambda config: validate_hon_child(
    config, CONF_UART_PROXY_ID
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_UART_PROXY_ID])
    for name, feature in FEATURES.items():
        if name not in config:
            continue
        var = await switch.new_switch(config[name])
        await cg.register_component(var, {})
        cg.add(var.set_parent(parent))
        cg.add(var.set_feature(feature))
