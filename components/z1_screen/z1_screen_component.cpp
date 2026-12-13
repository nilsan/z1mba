#include "z1_screen_component.h"

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/components/z1/z1_screen_samples.h"

namespace esphome {
namespace z1_screen {

static const char *const TAG = "z1_screen";

// A redraw the display never got to is asked for again after this long. With
// a busy check (e-paper) that should not happen; without one it is the retry.
static const uint32_t REQUEST_TIMEOUT_MS = 10000;

namespace {

// z1_screen.h's Canvas on an ESPHome display. Red is the accent; a
// two-colour e-paper turns it into black by itself.
struct Canvas {
  display::Display &it;
  font::Font *const *fonts;

  static Color colour(::z1lib::Ink i) {
    switch (i) {
      case ::z1lib::Ink::PAPER: return Color(255, 255, 255);
      case ::z1lib::Ink::ACCENT: return Color(255, 0, 0);
      default: return Color(0, 0, 0);
    }
  }
  font::Font *font(::z1lib::Size s) const { return fonts[static_cast<int>(s)]; }

  int width() { return it.get_width(); }
  int height() { return it.get_height(); }
  void fill(::z1lib::Ink i) { it.fill(colour(i)); }
  void box(::z1lib::Box b, ::z1lib::Ink i) { it.filled_rectangle(b.x, b.y, b.w, b.h, colour(i)); }
  void vline(int x, int y, int h, ::z1lib::Ink i) { it.vertical_line(x, y, h, colour(i)); }
  void triangle(int x0, int y0, int x1, int y1, int x2, int y2, ::z1lib::Ink i) {
    it.filled_triangle(x0, y0, x1, y1, x2, y2, colour(i));
  }
  void disc(int cx, int cy, int r, ::z1lib::Ink i) { it.filled_circle(cx, cy, r, colour(i)); }
  int text_height(::z1lib::Size s) { return font(s)->get_height(); }
  int text_width(::z1lib::Size s, const std::string &t) {
    int w = 0, x_offset = 0, baseline = 0, h = 0;
    font(s)->measure(t.c_str(), &w, &x_offset, &baseline, &h);
    return w;
  }
  void text(int x, int y, ::z1lib::Size s, ::z1lib::Ink i, ::z1lib::Align a, const std::string &t) {
    const auto align = a == ::z1lib::Align::LEFT    ? display::TextAlign::TOP_LEFT
                       : a == ::z1lib::Align::RIGHT ? display::TextAlign::TOP_RIGHT
                                                    : display::TextAlign::TOP_CENTER;
    it.print(x, y, font(s), colour(i), align, t.c_str());
  }
};

}  // namespace

void Z1Screen::set_display(display::Display *d) {
  this->display_ = d;
  d->set_writer([this](display::Display &it) { this->draw_(it); });
}

void Z1Screen::setup() {
  // "Job done" stays until the next job, also across a restart of the ESP.
  this->done_pref_ = global_preferences->make_preference<::z1lib::DoneRecord>(fnv1_hash("z1_screen_done"));
  ::z1lib::DoneRecord saved;
  if (this->done_pref_.load(&saved) && saved.valid == 1) {
    this->journal_.restore(saved, millis());
    ESP_LOGI(TAG, "Last job from before the restart: %d min%s", (int) saved.minutes, saved.stopped ? ", stopped" : "");
  }
}

void Z1Screen::loop() {
  const uint32_t now = millis();
  if (now - this->last_check_ < 250) return;
  this->last_check_ = now;
  if (this->tour_ms_ > 0) {
    this->tour_(now);
    return;
  }
  if (this->requested_ && now - this->requested_at_ < REQUEST_TIMEOUT_MS) return;

  // Every check, not only when drawing: the journal notices a job ending.
  const ::z1lib::View v = this->journal_.observe(this->z1_->tracker(), now, this->clock_seconds_(), this->minute_step_);
  this->current_ = v;
  if (this->journal_.take_changed()) {
    const ::z1lib::DoneRecord r = this->journal_.record();
    this->done_pref_.save(&r);
    global_preferences->sync();  // twice a job: at its end and at the next one's start
  }
  if (!this->refresher_.due(v, now)) return;
  if (this->busy_ && this->busy_()) return;  // ask again once it is done
  this->next_ = v;
  this->requested_ = true;
  this->requested_at_ = now;
  this->display_->update();
}

void Z1Screen::tour_(uint32_t now) {
  const bool busy = this->busy_ && this->busy_();
  if (this->tour_drawing_) {
    if (busy && now - this->requested_at_ < REQUEST_TIMEOUT_MS) return;
    this->tour_drawing_ = false;  // drawn: hold it from now
    this->tour_shown_at_ = now;
    return;
  }
  if (busy || (this->drawn_once_ && now - this->tour_shown_at_ < this->tour_ms_)) return;
  const auto &all = ::z1lib::samples::states();
  if (this->drawn_once_) this->tour_index_ = (this->tour_index_ + 1) % all.size();
  ESP_LOGI(TAG, "Tour %u/%u: %s", (unsigned) (this->tour_index_ + 1), (unsigned) all.size(),
           all[this->tour_index_].first.c_str());
  this->tour_drawing_ = true;
  this->drawn_once_ = true;
  this->requested_at_ = now;
  this->display_->update();
}

void Z1Screen::draw_(display::Display &it) {
  // Draws what loop() asked for, or the current view when the display redraws
  // by itself (at boot).
  const uint32_t now = millis();
  if (this->tour_ms_ > 0) {
    Canvas c{it, this->fonts_};
    ::z1lib::draw(c, ::z1lib::compose(::z1lib::samples::states()[this->tour_index_].second));
    return;
  }
  const ::z1lib::View v = this->requested_ ? this->next_ : this->current_;
  Canvas c{it, this->fonts_};
  ::z1lib::draw(c, ::z1lib::compose(v));
  this->refresher_.drawn(v, now);
  this->requested_ = false;
  ESP_LOGD(TAG, "Drew %dx%d", it.get_width(), it.get_height());
}

int32_t Z1Screen::clock_seconds_() const {
  if (this->clock_ == nullptr) return -1;
  const ESPTime t = this->clock_->now();
  if (!t.is_valid()) return -1;
  return t.hour * 3600 + t.minute * 60 + t.second;
}

void Z1Screen::dump_config() {
  ESP_LOGCONFIG(TAG, "z1 screen:");
  if (this->display_ != nullptr) {
    ESP_LOGCONFIG(TAG, "  Size: %dx%d", this->display_->get_width(), this->display_->get_height());
  }
}

}  // namespace z1_screen
}  // namespace esphome
