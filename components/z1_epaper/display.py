"""z1_epaper: ESPHome's epaper_spi, with a fast refresh for the WeAct 2.9" black/white/red.

The panel's normal refresh takes about 19.5 s. The controller picks its drive
waveform by temperature, and the hottest one is the shortest: telling it the
panel is at 100 C before each refresh brings that to about 5.5 s, red included,
at the cost of a slightly less white white. Panel makers use the same trick for
their "fast refresh" modes; it changes nothing on the panel itself.

Everything else (options, pins, drawing) is epaper_spi's: this platform only
adds the model weact-2.9in-3c-fast and its option fast_refresh (default true;
false gives the normal refresh).
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components.epaper_spi import display as epaper
from esphome.components.epaper_spi.models.weact_bwr import WeActBWR

AUTO_LOAD = ["epaper_spi", "split_buffer"]
DEPENDENCIES = ["spi"]

CONF_FAST_REFRESH = "fast_refresh"


class WeActBWRFast(WeActBWR):
    def __init__(self, name, **defaults):
        super().__init__(name, **defaults)
        self.class_name = "EPaperWeAct3CFast"  # components/z1_epaper/epaper_weact_3c_fast.h

    def get_config_options(self) -> dict:
        return {cv.Optional(CONF_FAST_REFRESH, default=True): cv.boolean}

    async def to_code(self, var, config):
        cg.add(var.set_fast_refresh(config[CONF_FAST_REFRESH]))
        return config


WeActBWRFast("weact-2.9in-3c-fast", width=128, height=296, data_rate="10MHz", minimum_update_interval="1s")

CONFIG_SCHEMA = epaper.CONFIG_SCHEMA
FINAL_VALIDATE_SCHEMA = epaper.FINAL_VALIDATE_SCHEMA
to_code = epaper.to_code
