from __future__ import annotations

import esphome.codegen as cg
from esphome.components import button
import esphome.config_validation as cv

from . import (
    HonButtonAction,
    UartProxy,
    uart_proxy_ns,
    validate_hon_child,
)

DEPENDENCIES = ["uart_proxy"]
CONF_UART_PROXY_ID = "uart_proxy_id"

UartProxyHonButton = uart_proxy_ns.class_(
    "UartProxyHonButton", button.Button, cg.Component
)

ACTIONS = {
    "self_cleaning": HonButtonAction.SELF_CLEANING,
    "steri_cleaning": HonButtonAction.STERI_CLEANING,
    "reset_cleaning_time": HonButtonAction.RESET_CLEANING_TIME,
}

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_UART_PROXY_ID): cv.use_id(UartProxy),
            **{
                cv.Optional(name): button.button_schema(
                    UartProxyHonButton,
                    icon="mdi:spray-bottle",
                )
                for name in ACTIONS
            },
        }
    ),
    cv.has_at_least_one_key(*ACTIONS),
)

FINAL_VALIDATE_SCHEMA = lambda config: validate_hon_child(
    config, CONF_UART_PROXY_ID
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_UART_PROXY_ID])
    for name, action in ACTIONS.items():
        if name not in config:
            continue
        var = await button.new_button(config[name])
        await cg.register_component(var, {})
        cg.add(var.set_parent(parent))
        cg.add(var.set_action(action))
