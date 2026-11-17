"""z1_epaper: ESPHome's epaper_spi, with a fast refresh for the WeAct 2.9" black/white/red.

The panel's normal refresh takes about 19.5 s. The controller picks its drive
waveform by temperature, and the hottest one is the shortest: telling it the
panel is at 100 C before each refresh brings that to about 5.5 s, red included,
at the cost of a slightly less white white. Panel makers use the same trick for
their "fast refresh" modes; it changes nothing on the panel itself.

A quick refresh, for a picture without red after one without red: the
controller is given the old picture in its red RAM and a short waveform that
drives only the pixels that changed, black to white or white to black. No
flash, 1.15 s in all on the WeAct 2.9" (5.5 s for a full one). It leaves next
to no ghost there. quick_refresh: false turns it off; full_every: a full
refresh after this many quick ones in a row (default 0: never); quick_frames:
how long a changed pixel is driven, in frames of about 20 ms (default 25).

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
CONF_QUICK_REFRESH = "quick_refresh"
CONF_QUICK_FRAMES = "quick_frames"
CONF_FULL_EVERY = "full_every"


class WeActBWRFast(WeActBWR):
    def __init__(self, name, **defaults):
        super().__init__(name, **defaults)
        self.class_name = "EPaperWeAct3CFast"  # components/z1_epaper/epaper_weact_3c_fast.h

    def get_config_options(self) -> dict:
        return {
            cv.Optional(CONF_FAST_REFRESH, default=True): cv.boolean,
            cv.Optional(CONF_QUICK_REFRESH, default=True): cv.boolean,
            cv.Optional(CONF_FULL_EVERY, default=0): cv.int_range(min=0, max=1000),
            cv.Optional(CONF_QUICK_FRAMES, default=25): cv.int_range(min=1, max=255),
        }

    async def to_code(self, var, config):
        cg.add(var.set_fast_refresh(config[CONF_FAST_REFRESH]))
        cg.add(var.set_quick_refresh(config[CONF_QUICK_REFRESH]))
        cg.add(var.set_full_every(config[CONF_FULL_EVERY]))
        cg.add(var.set_quick_frames(config[CONF_QUICK_FRAMES]))
        return config


WeActBWRFast("weact-2.9in-3c-fast", width=128, height=296, data_rate="10MHz", minimum_update_interval="1s")

CONFIG_SCHEMA = epaper.CONFIG_SCHEMA
FINAL_VALIDATE_SCHEMA = epaper.FINAL_VALIDATE_SCHEMA
to_code = epaper.to_code
