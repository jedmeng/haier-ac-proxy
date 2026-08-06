from __future__ import annotations

import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_CARBON_DIOXIDE,
    DEVICE_CLASS_CURRENT,
    DEVICE_CLASS_FREQUENCY,
    DEVICE_CLASS_HUMIDITY,
    DEVICE_CLASS_PM25,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_VOLATILE_ORGANIC_COMPOUNDS,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    UNIT_AMPERE,
    UNIT_CELSIUS,
    UNIT_HERTZ,
    UNIT_HOUR,
    UNIT_MICROGRAMS_PER_CUBIC_METER,
    UNIT_PARTS_PER_MILLION,
    UNIT_PERCENT,
    UNIT_WATT,
)

from . import (
    DiagnosticMetric,
    HonNumericMetric,
    UartProxy,
    uart_proxy_ns,
    validate_hon_child,
)

DEPENDENCIES = ["uart_proxy"]
CONF_UART_PROXY_ID = "uart_proxy_id"

UartProxySensor = uart_proxy_ns.class_(
    "UartProxySensor", sensor.Sensor, cg.PollingComponent
)
UartProxyHonSensor = uart_proxy_ns.class_(
    "UartProxyHonSensor", sensor.Sensor, cg.PollingComponent
)

METRICS = {
    "queue_depth": DiagnosticMetric.QUEUE_DEPTH,
    "queue_high_water_mark": DiagnosticMetric.QUEUE_HIGH_WATER,
    "wifi_rx_bytes": DiagnosticMetric.WIFI_RX_BYTES,
    "wifi_tx_bytes": DiagnosticMetric.WIFI_TX_BYTES,
    "ac_rx_bytes": DiagnosticMetric.AC_RX_BYTES,
    "ac_tx_bytes": DiagnosticMetric.AC_TX_BYTES,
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


def hon_sensor_schema(
    *,
    unit=None,
    accuracy=0,
    device_class=None,
    diagnostic=False,
    icon=None,
):
    kwargs = {
        "accuracy_decimals": accuracy,
        "state_class": STATE_CLASS_MEASUREMENT,
    }
    if unit is not None:
        kwargs["unit_of_measurement"] = unit
    if device_class is not None:
        kwargs["device_class"] = device_class
    if diagnostic:
        kwargs["entity_category"] = ENTITY_CATEGORY_DIAGNOSTIC
    if icon is not None:
        kwargs["icon"] = icon
    return sensor.sensor_schema(UartProxyHonSensor, **kwargs)


HON_METRICS = {
    "target_humidity": (
        HonNumericMetric.TARGET_HUMIDITY,
        hon_sensor_schema(
            unit=UNIT_PERCENT,
            device_class=DEVICE_CLASS_HUMIDITY,
            icon="mdi:water-percent",
        ),
    ),
    "room_temperature": (
        HonNumericMetric.ROOM_TEMPERATURE,
        hon_sensor_schema(
            unit=UNIT_CELSIUS,
            accuracy=1,
            device_class=DEVICE_CLASS_TEMPERATURE,
        ),
    ),
    "room_humidity": (
        HonNumericMetric.ROOM_HUMIDITY,
        hon_sensor_schema(
            unit=UNIT_PERCENT,
            device_class=DEVICE_CLASS_HUMIDITY,
        ),
    ),
    "outdoor_temperature": (
        HonNumericMetric.OUTDOOR_TEMPERATURE,
        hon_sensor_schema(
            unit=UNIT_CELSIUS,
            device_class=DEVICE_CLASS_TEMPERATURE,
        ),
    ),
    "total_cleaning_time": (
        HonNumericMetric.TOTAL_CLEANING_TIME,
        hon_sensor_schema(
            unit=UNIT_HOUR,
            diagnostic=True,
            icon="mdi:timer-outline",
        ),
    ),
    "indoor_pm25": (
        HonNumericMetric.INDOOR_PM25,
        hon_sensor_schema(
            unit=UNIT_MICROGRAMS_PER_CUBIC_METER,
            device_class=DEVICE_CLASS_PM25,
        ),
    ),
    "outdoor_pm25": (
        HonNumericMetric.OUTDOOR_PM25,
        hon_sensor_schema(
            unit=UNIT_MICROGRAMS_PER_CUBIC_METER,
            device_class=DEVICE_CLASS_PM25,
        ),
    ),
    "formaldehyde": (
        HonNumericMetric.FORMALDEHYDE,
        hon_sensor_schema(
            unit=UNIT_MICROGRAMS_PER_CUBIC_METER,
            icon="mdi:molecule",
        ),
    ),
    "voc": (
        HonNumericMetric.VOC,
        hon_sensor_schema(
            unit=UNIT_MICROGRAMS_PER_CUBIC_METER,
            device_class=DEVICE_CLASS_VOLATILE_ORGANIC_COMPOUNDS,
        ),
    ),
    "co2": (
        HonNumericMetric.CO2,
        hon_sensor_schema(
            unit=UNIT_PARTS_PER_MILLION,
            device_class=DEVICE_CLASS_CARBON_DIOXIDE,
        ),
    ),
    "power": (
        HonNumericMetric.POWER,
        hon_sensor_schema(
            unit=UNIT_WATT,
            device_class=DEVICE_CLASS_POWER,
            diagnostic=True,
        ),
    ),
    "indoor_coil_temperature": (
        HonNumericMetric.INDOOR_COIL_TEMPERATURE,
        hon_sensor_schema(
            unit=UNIT_CELSIUS,
            accuracy=1,
            device_class=DEVICE_CLASS_TEMPERATURE,
            diagnostic=True,
        ),
    ),
    "outdoor_out_air_temperature": (
        HonNumericMetric.OUTDOOR_OUT_AIR_TEMPERATURE,
        hon_sensor_schema(
            unit=UNIT_CELSIUS,
            device_class=DEVICE_CLASS_TEMPERATURE,
            diagnostic=True,
        ),
    ),
    "outdoor_coil_temperature": (
        HonNumericMetric.OUTDOOR_COIL_TEMPERATURE,
        hon_sensor_schema(
            unit=UNIT_CELSIUS,
            device_class=DEVICE_CLASS_TEMPERATURE,
            diagnostic=True,
        ),
    ),
    "outdoor_in_air_temperature": (
        HonNumericMetric.OUTDOOR_IN_AIR_TEMPERATURE,
        hon_sensor_schema(
            unit=UNIT_CELSIUS,
            device_class=DEVICE_CLASS_TEMPERATURE,
            diagnostic=True,
        ),
    ),
    "outdoor_defrost_temperature": (
        HonNumericMetric.OUTDOOR_DEFROST_TEMPERATURE,
        hon_sensor_schema(
            unit=UNIT_CELSIUS,
            device_class=DEVICE_CLASS_TEMPERATURE,
            diagnostic=True,
        ),
    ),
    "compressor_frequency": (
        HonNumericMetric.COMPRESSOR_FREQUENCY,
        hon_sensor_schema(
            unit=UNIT_HERTZ,
            device_class=DEVICE_CLASS_FREQUENCY,
            diagnostic=True,
        ),
    ),
    "compressor_current": (
        HonNumericMetric.COMPRESSOR_CURRENT,
        hon_sensor_schema(
            unit=UNIT_AMPERE,
            accuracy=1,
            device_class=DEVICE_CLASS_CURRENT,
            diagnostic=True,
        ),
    ),
    "expansion_valve_raw": (
        HonNumericMetric.EXPANSION_VALVE_RAW,
        hon_sensor_schema(
            diagnostic=True,
            icon="mdi:valve",
        ),
    ),
    "expansion_valve_percent": (
        HonNumericMetric.EXPANSION_VALVE_PERCENT,
        hon_sensor_schema(
            unit=UNIT_PERCENT,
            accuracy=2,
            diagnostic=True,
            icon="mdi:valve",
        ),
    ),
    "active_alarm_count": (
        HonNumericMetric.ACTIVE_ALARM_COUNT,
        hon_sensor_schema(
            diagnostic=True,
            icon="mdi:alert-circle-outline",
        ),
    ),
    "network_signal_quality": (
        HonNumericMetric.NETWORK_SIGNAL_QUALITY,
        hon_sensor_schema(
            unit=UNIT_PERCENT,
            diagnostic=True,
            icon="mdi:wifi",
        ),
    ),
}

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_UART_PROXY_ID): cv.use_id(UartProxy),
            **{
                cv.Optional(name): DIAGNOSTIC_SENSOR_SCHEMA
                for name in METRICS
            },
            **{
                cv.Optional(name): schema
                for name, (_, schema) in HON_METRICS.items()
            },
        }
    ),
    cv.has_at_least_one_key(*METRICS, *HON_METRICS),
)


def _final_validate(config):
    if any(name in config for name in HON_METRICS):
        validate_hon_child(config, CONF_UART_PROXY_ID)
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    parent = await cg.get_variable(config[CONF_UART_PROXY_ID])
    for name, metric in METRICS.items():
        if name not in config:
            continue
        var = await sensor.new_sensor(config[name])
        await cg.register_component(var, {})
        cg.add(var.set_parent(parent))
        cg.add(var.set_metric(metric))
    for name, (metric, _) in HON_METRICS.items():
        if name not in config:
            continue
        var = await sensor.new_sensor(config[name])
        await cg.register_component(var, {})
        cg.add(var.set_parent(parent))
        cg.add(var.set_metric(metric))
