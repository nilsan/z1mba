#include "epaper_weact_3c_fast.h"

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <algorithm>

namespace esphome::epaper_spi {

static const char *const TAG = "z1_epaper";

// The temperature the controller is told, in C: its shortest waveform. 100 and
// 127 gave the same 5.5 s on the WeAct 2.9".
static const uint8_t FAST_TEMPERATURE = 100;

// SSD1680 waveform (command 0x32, 153 bytes): for each of the five LUTs, 12
// groups of four phases (2 bits each: 00 none, 01 VSH1, 10 VSL, 11 VSH2); then
// per group the phase lengths in frames (A, B, A/B repeat, C, D, C/D repeat,
// group repeat); then the frame rates and the gate scan. A pixel's LUT is
// picked by its two RAM bits, (0x26, 0x24): in a quick refresh 0x26 holds the
// old picture and 0x24 the new one (1 = white), so LUT1 is black to white and
// LUT2 white to black, and an unchanged pixel is not driven at all.
static const size_t LUT_SIZE = 153;
static const size_t LUT_TIMING = 60;  // the first group's phase lengths
static const uint8_t VSH1_A = 0x40, VSL_A = 0x80;  // phase A: VSH1 drives black, VSL white

void EPaperWeAct3CFast::wait_idle_(uint32_t max_ms) {
  const uint32_t start = millis();
  delay(1);
  while (!this->is_idle_() && millis() - start < max_ms) delay(1);
}

bool HOT EPaperWeAct3CFast::transfer_data() {
  const size_t half = this->buffer_length_ / 2u;
  bool red = false;
  for (size_t i = 0; i < half && !red; i++) red = this->buffer_[half + i] != 0;
  // Quick when neither the old picture nor the new one has red: the red RAM
  // can then hold the old picture. On the WeAct 2.9" they leave next to no
  // ghost, so a full refresh in between is only on request (full_every).
  this->quick_ = this->fast_refresh_ && this->quick_refresh_ && !this->force_full_ && !red && !this->shown_red_ &&
                 this->shown_.size() == half && (this->quick_max_ == 0 || this->quick_count_ < this->quick_max_);

  // The buffer holds 1 = black and 1 = red (EPaperBWR); the panel wants 1 =
  // white in 0x24, and 0 = red in 0x26 when invert_red is set.
  const uint8_t red_mask = this->invert_red_ ? 0xFF : 0x00;
  uint8_t chunk[MAX_TRANSFER_SIZE];
  auto send = [&](uint8_t command, auto byte_at) {
    this->command(command);
    this->start_data_();
    for (size_t i = 0; i < half; i += MAX_TRANSFER_SIZE) {
      const size_t n = std::min(MAX_TRANSFER_SIZE, half - i);
      for (size_t j = 0; j < n; j++) chunk[j] = byte_at(i + j);
      this->write_array(chunk, n);
    }
    this->disable();
  };
  this->set_window_();
  if (this->quick_) {
    send(0x26, [this](size_t i) { return this->shown_[i]; });
  } else {
    send(0x26, [this, half, red_mask](size_t i) { return static_cast<uint8_t>(this->buffer_[half + i] ^ red_mask); });
  }
  this->cmd_data(0x4E, {0x00});
  this->cmd_data(0x4F, {0x00, 0x00});
  send(0x24, [this](size_t i) { return static_cast<uint8_t>(this->buffer_[i] ^ 0xFF); });

  // What the panel will show.
  this->shown_.resize(half);
  for (size_t i = 0; i < half; i++) this->shown_[i] = this->buffer_[i] ^ 0xFF;
  this->shown_red_ = red;
  return true;
}

void EPaperWeAct3CFast::refresh_screen(bool partial) {
  if (!this->fast_refresh_) {
    EPaperWeAct3C::refresh_screen(partial);
    return;
  }
  this->cmd_data(0x4E, {0x00});
  this->cmd_data(0x4F, {0x00, 0x00});
  this->cmd_data(0x1A, {FAST_TEMPERATURE, 0x00});
  if (!this->quick_) {
    // The usual update, but without reading the sensor: 0xD7 is 0xF7 less
    // "load temperature", so the LUT for the written one is used.
    this->quick_count_ = 0;
    this->force_full_ = false;
    ESP_LOGD(TAG, "Full refresh");
    this->cmd_data(0x22, {0xD7});
    this->command(0x20);
    return;
  }
  this->quick_count_++;
  ESP_LOGD(TAG, "Quick refresh %d, %d frames", this->quick_count_, this->quick_frames_);
  // The panel's own voltages and VCOM from its OTP (0x91: load the LUT and
  // settings for the written temperature), then our waveform over its LUT.
  this->cmd_data(0x22, {0x91});
  this->command(0x20);
  this->wait_idle_(500);
  uint8_t lut[LUT_SIZE] = {};
  lut[1 * 12] = this->quick_swap_ ? VSH1_A : VSL_A;  // LUT1: black to white
  lut[2 * 12] = this->quick_swap_ ? VSL_A : VSH1_A;  // LUT2: white to black
  lut[LUT_TIMING] = static_cast<uint8_t>(std::clamp(this->quick_frames_, 1, 255));
  for (size_t i = 0; i < 6; i++) lut[144 + i] = 0x22;  // frame rate as the panel's own
  this->command(0x32);
  this->start_data_();
  this->write_array(lut, LUT_SIZE);
  this->disable();
  this->cmd_data(0x3C, {0x80});  // the border: leave it as it is
  // Clock and analog on, display with the LUT as written, then off.
  this->cmd_data(0x22, {0xC7});
  this->command(0x20);
}

}  // namespace esphome::epaper_spi
