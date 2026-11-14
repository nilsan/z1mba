#include "epaper_weact_3c_fast.h"

namespace esphome::epaper_spi {

// The temperature the controller is told, in C: its shortest waveform. 100 and
// 127 gave the same 5.5 s on the WeAct 2.9".
static const uint8_t FAST_TEMPERATURE = 100;

void EPaperWeAct3CFast::refresh_screen(bool partial) {
  if (!this->fast_refresh_) {
    EPaperWeAct3C::refresh_screen(partial);
    return;
  }
  // SSD1680: RAM counters back to the start, write the temperature register
  // (0x1A), then the usual update but without reading the sensor: 0xD7 is
  // 0xF7 less "load temperature", so the LUT for the written one is used.
  this->cmd_data(0x4E, {0x00});
  this->cmd_data(0x4F, {0x00, 0x00});
  this->cmd_data(0x1A, {FAST_TEMPERATURE, 0x00});
  this->cmd_data(0x22, {0xD7});
  this->command(0x20);
}

}  // namespace esphome::epaper_spi
