#pragma once
// epaper_spi's WeAct black/white/red driver with a fast refresh, and a quick
// one for pictures without red: see display.py.
#include <vector>

#include "esphome/components/epaper_spi/epaper_weact_3c.h"

namespace esphome::epaper_spi {

class EPaperWeAct3CFast : public EPaperWeAct3C {
 public:
  using EPaperWeAct3C::EPaperWeAct3C;
  void set_fast_refresh(bool fast) { this->fast_refresh_ = fast; }
  void set_quick_refresh(bool quick) { this->quick_refresh_ = quick; }
  // At most this many quick refreshes in a row, then a full one; 0 no limit.
  void set_full_every(int quick_in_a_row) { this->quick_max_ = quick_in_a_row; }
  // How long a quick refresh drives a changed pixel, in frames (about 20 ms each).
  void set_quick_frames(int frames) { this->quick_frames_ = frames; }
  // Which of LUT1/LUT2 is black to white: the datasheet leaves the RAM bit order open.
  void set_quick_swap(bool swap) { this->quick_swap_ = swap; }
  // The next refresh is a full one.
  void request_full() { this->force_full_ = true; }

 protected:
  bool transfer_data() override;
  void refresh_screen(bool partial) override;
  void wait_idle_(uint32_t max_ms);

  bool fast_refresh_{true};
  bool quick_refresh_{true};
  int quick_max_{0};
  int quick_frames_{25};
  bool quick_swap_{false};
  bool force_full_{false};

  // What the panel shows: the black plane of the last picture, and whether it
  // had red. A quick refresh needs the old picture to drive only what changed.
  std::vector<uint8_t> shown_;
  bool shown_red_{true};
  int quick_count_{0};
  bool quick_{false};  // the refresh under way
};

}  // namespace esphome::epaper_spi
