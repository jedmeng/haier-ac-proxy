from __future__ import annotations

import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import DiagnosticMetric, UartProxy, uart_proxy_ns

DEPENDENCIES = ["uart_proxy"]
CONF_UART_PROXY_ID = "uart_proxy_id"

UartProxySensor = uart_proxy_ns.class_(
    "UartProxySensor", sensor.Sensor, cg.PollingComponent
)

METRICS = {
    "queue_depth": DiagnosticMetric.QUEUE_DEPTH,
    "queue_high_water_mark": DiagnosticMetric.QUEUE_HIGH_WATER,
    "wifi_rx_bytes": DiagnosticMetric.WIFI_RX_BYTES,
    "wifi_tx_bytes": DiagnosticMetric.WIFI_TX_BYTES,
    "air_rx_bytes": DiagnosticMetric.AIR_RX_BYTES,
    "air_tx_bytes": DiagnosticMetric.AIR_TX_BYTES,
    "valid_frames": DiagnosticMetric.VALID_FRAMES,
    "frame_errors": DiagnosticMetric.FRAME_ERRORS,
    "fifo_overflows": DiagnosticMetric.FIFO_OVERFLOWS,
    "filter_passes": DiagnosticMetric.FILTER_PASSES,
    "filter_drops": DiagnosticMetric.FILTER_DROPS,
    "filter_modifications": DiagnosticMetric.FILTER_MODIFICATIONS,
    "ha_successes": DiagnosticMetric.HA_SUCCESSES,
    "ha_timeouts": DiagnosticMetric.HA_TIMEOUTS,
    "ha_busy_rejections": DiagnosticMetric.HA_BUSY,
    "capture_records": DiagnosticMetric.CAPTURE_RECORDS,
    "capture_bytes": DiagnosticMetric.CAPTURE_BYTES,
    "capture_queue_depth": DiagnosticMetric.CAPTURE_QUEUE_DEPTH,
    "capture_dropped_records": DiagnosticMetric.CAPTURE_DROPPED_RECORDS,
    "capture_batches_succeeded": DiagnosticMetric.CAPTURE_BATCHES_SUCCEEDED,
    "capture_upload_retries": DiagnosticMetric.CAPTURE_UPLOAD_RETRIES,
}

DIAGNOSTIC_SENSOR_SCHEMA = sensor.sensor_schema(
    UartProxySensor,
    accuracy_decimals=0,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_UART_PROXY_ID): cv.use_id(UartProxy),
            **{
                cv.Optional(name): DIAGNOSTIC_SENSOR_SCHEMA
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
        var = await sensor.new_sensor(config[name])
        await cg.register_component(var, {})
        cg.add(var.set_parent(parent))
        cg.add(var.set_metric(metric))
