"""z1: reads a Makera Z1 over the LAN (UDP announcements + TCP status polls).

Read-only: it sends the status query '?', and while a job runs it asks which file
plays and reads that file once (lines, bit names, tool changes). See docs/Z1-PROTOCOL.md.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor, sensor, text_sensor
from esphome.const import (
    CONF_ID,
    CONF_PORT,
    DEVICE_CLASS_CONNECTIVITY,
    DEVICE_CLASS_DURATION,
    DEVICE_CLASS_PROBLEM,
    DEVICE_CLASS_RUNNING,
    ENTITY_CATEGORY_DIAGNOSTIC,
    UNIT_MILLIMETER,
    UNIT_PERCENT,
    UNIT_SECOND,
)

DEPENDENCIES = ["network"]
AUTO_LOAD = ["sensor", "text_sensor", "binary_sensor"]

CONF_HOST = "host"
CONF_MACHINE_NAME = "machine_name"
CONF_STATE = "state"
CONF_HALT_REASON = "halt_reason"
CONF_MACHINE_IP = "machine_ip"
CONF_TOOL = "tool"
CONF_NEXT_TOOL = "next_tool"
CONF_TOOL_LENGTH = "tool_length"
CONF_JOB_TIME = "job_time"
CONF_JOB_PROGRESS = "job_progress"
CONF_TIME_LEFT = "time_left"
CONF_ONLINE = "online"
CONF_TOOL_CHANGE = "tool_change"
CONF_JOB_ACTIVE = "job_active"
CONF_ALARM = "alarm"
CONF_TOOL_NAME = "tool_name"
CONF_NEXT_TOOL_NAME = "next_tool_name"
CONF_NEXT_TOOL_CHANGE = "next_tool_change"
CONF_BIT_CHECK = "bit_check"
CONF_BITS = "bits"
CONF_BITS_FREE_BELOW = "bits_free_below"

# Your bit list's kinds, and the z1lib::BitType each one is.
BIT_KINDS = {
    "flat": "FLAT",
    "single-flute": "SINGLE_FLUTE",
    "ball": "BALL",
    "bull-nose": "BULL",
    "corn": "CORN",
    "v-bit": "VBIT",
    "chamfer": "CHAMFER",
    "drill": "DRILL",
    "thread-mill": "THREAD",
}
BIT_SCHEMA = cv.Schema(
    {
        cv.Required("t"): cv.int_range(min=1, max=8887),
        cv.Required("kind"): cv.one_of(*BIT_KINDS, lower=True),
        cv.Optional("d"): cv.positive_float,
        cv.Optional("angle"): cv.positive_float,
        cv.Optional("tip"): cv.positive_float,
        cv.Optional("name", default=""): cv.string,
    }
)


def _unique_numbers(bits):
    seen = set()
    for b in bits:
        if b["t"] in seen:
            raise cv.Invalid(f"T{b['t']} is listed twice")
        seen.add(b["t"])
    return bits


z1_ns = cg.esphome_ns.namespace("z1")
Z1Component = z1_ns.class_("Z1Component", cg.Component)

TEXT_SENSORS = {
    CONF_STATE: text_sensor.text_sensor_schema(icon="mdi:state-machine"),
    CONF_HALT_REASON: text_sensor.text_sensor_schema(icon="mdi:alert-octagon"),
    # From the job file's tool table (as the CAM named the bit); empty without one.
    CONF_TOOL_NAME: text_sensor.text_sensor_schema(icon="mdi:screwdriver"),
    CONF_NEXT_TOOL_NAME: text_sensor.text_sensor_schema(icon="mdi:swap-horizontal"),
    # The job's bits against your bit list: "OK", or what differs; empty without a list.
    CONF_BIT_CHECK: text_sensor.text_sensor_schema(icon="mdi:clipboard-check-outline"),
    CONF_MACHINE_IP: text_sensor.text_sensor_schema(
        icon="mdi:ip-network", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
    ),
}
SENSORS = {
    CONF_TOOL: sensor.sensor_schema(icon="mdi:screwdriver", accuracy_decimals=0),
    CONF_NEXT_TOOL: sensor.sensor_schema(icon="mdi:swap-horizontal", accuracy_decimals=0),
    CONF_TOOL_LENGTH: sensor.sensor_schema(
        unit_of_measurement=UNIT_MILLIMETER,
        accuracy_decimals=3,
        icon="mdi:ruler",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    CONF_JOB_TIME: sensor.sensor_schema(
        unit_of_measurement=UNIT_SECOND, device_class=DEVICE_CLASS_DURATION, accuracy_decimals=0
    ),
    # By lines once the job file is read; before that only for long files (z1_tracker.h).
    CONF_JOB_PROGRESS: sensor.sensor_schema(
        unit_of_measurement=UNIT_PERCENT, icon="mdi:progress-clock", accuracy_decimals=0
    ),
    CONF_TIME_LEFT: sensor.sensor_schema(
        unit_of_measurement=UNIT_SECOND, device_class=DEVICE_CLASS_DURATION, accuracy_decimals=0
    ),
    # Seconds to the next tool change of the job (0 while one is on); empty when unknown.
    CONF_NEXT_TOOL_CHANGE: sensor.sensor_schema(
        unit_of_measurement=UNIT_SECOND,
        device_class=DEVICE_CLASS_DURATION,
        accuracy_decimals=0,
        icon="mdi:timer-sand",
    ),
}
BINARY_SENSORS = {
    CONF_ONLINE: binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_CONNECTIVITY, entity_category=ENTITY_CATEGORY_DIAGNOSTIC
    ),
    CONF_TOOL_CHANGE: binary_sensor.binary_sensor_schema(icon="mdi:hand-back-right"),
    CONF_JOB_ACTIVE: binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_RUNNING),
    CONF_ALARM: binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_PROBLEM),
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Z1Component),
        # Without host, the first Z1 that announces itself is used.
        cv.Optional(CONF_HOST): cv.ipv4address,
        cv.Optional(CONF_PORT, default=2222): cv.port,
        # Only follow this machine (e.g. Makera_Z1_000000) when there is more than one.
        cv.Optional(CONF_MACHINE_NAME): cv.string_strict,
        # Your fixed tool numbers (README, "Bit list"): warns when a job's
        # T-number names another bit, and names bits the job file doesn't.
        cv.Optional(CONF_BITS): cv.All(cv.ensure_list(BIT_SCHEMA), _unique_numbers),
        # Numbers below this are for one-off bits: no "not in the bit list".
        cv.Optional(CONF_BITS_FREE_BELOW, default=0): cv.int_range(min=0, max=8888),
        **{cv.Optional(k): v for k, v in TEXT_SENSORS.items()},
        **{cv.Optional(k): v for k, v in SENSORS.items()},
        **{cv.Optional(k): v for k, v in BINARY_SENSORS.items()},
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    if CONF_HOST in config:
        cg.add(var.set_host(str(config[CONF_HOST]), config[CONF_PORT]))
    if CONF_MACHINE_NAME in config:
        cg.add(var.set_machine_name(config[CONF_MACHINE_NAME]))
    for b in config.get(CONF_BITS, []):
        kind = cg.RawExpression(f"::z1lib::BitType::{BIT_KINDS[b['kind']]}")
        cg.add(var.add_bit(b["t"], kind, b.get("d", 0.0), b.get("angle", 0.0), b.get("tip", 0.0), b["name"]))
    cg.add(var.set_bits_free_below(config[CONF_BITS_FREE_BELOW]))
    for key in TEXT_SENSORS:
        if key in config:
            ts = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(var, f"set_{key}_text_sensor")(ts))
    for key in SENSORS:
        if key in config:
            s = await sensor.new_sensor(config[key])
            cg.add(getattr(var, f"set_{key}_sensor")(s))
    for key in BINARY_SENSORS:
        if key in config:
            bs = await binary_sensor.new_binary_sensor(config[key])
            cg.add(getattr(var, f"set_{key}_binary_sensor")(bs))
