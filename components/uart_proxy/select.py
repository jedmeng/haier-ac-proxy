from __future__ import annotations

import esphome.codegen as cg
from esphome.components import select
import esphome.config_validation as cv

from . import (
    HonSelectFeature,
    UartProxy,
    uart_proxy_ns,
    validate_hon_child,
)

DEPENDENCIES = ["uart_proxy"]
CONF_UART_PROXY_ID = "uart_proxy_id"

UartProxyHonSelect = uart_proxy_ns.class_(
    "UartProxyHonSelect", select.Select, cg.PollingComponent
)

FEATURES = {
    "vertical_airflow": (
        HonSelectFeature.VERTICAL_AIRFLOW,
        [
            "健康向上",
            "最上",
            "健康向下",
            "向上",
            "中间",
            "向下",
            "最下",
            "自动",
            "特殊模式自动",
        ],
    ),
    "horizontal_airflow": (
        HonSelectFeature.HORIZONTAL_AIRFLOW,
        ["中间", "最左", "左", "右", "最右", "自动"],
    ),
}

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_UART_PROXY_ID): cv.use_id(UartProxy),
            **{
                cv.Optional(name): select.select_schema(
                    UartProxyHonSelect,
                    icon="mdi:air-conditioner",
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
    for name, (feature, options) in FEATURES.items():
        if name not in config:
            continue
        var = await select.new_select(config[name], options=options)
        await cg.register_component(var, {})
        cg.add(var.set_parent(parent))
        cg.add(var.set_feature(feature))
