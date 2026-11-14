#pragma once
// epaper_spi's WeAct black/white/red driver with a fast refresh: see display.py.
#include "esphome/components/epaper_spi/epaper_weact_3c.h"

namespace esphome::epaper_spi {

class EPaperWeAct3CFast : public EPaperWeAct3C {
 public:
  using EPaperWeAct3C::EPaperWeAct3C;
  void set_fast_refresh(bool fast) { this->fast_refresh_ = fast; }

 protected:
  void refresh_screen(bool partial) override;

  bool fast_refresh_{true};
};

}  // namespace esphome::epaper_spi
