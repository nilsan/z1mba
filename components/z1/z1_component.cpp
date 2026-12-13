#include "z1_component.h"

#include <cmath>

#include "esphome/components/network/util.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace z1 {

static const char *const TAG = "z1";

void Z1Component::setup() {}

void Z1Component::dump_config() {
  ESP_LOGCONFIG(TAG, "Makera Z1 (read-only status, job file line count)");
  if (this->tracker_.has_target()) {
    ESP_LOGCONFIG(TAG, "  Host: %s:%u", this->tracker_.ip().c_str(), this->tracker_.port());
  } else {
    ESP_LOGCONFIG(TAG, "  Host: found from its UDP %u announcement", ::z1lib::DISCOVERY_PORT);
  }
  if (!this->tracker_.bit_list().empty()) {
    ESP_LOGCONFIG(TAG, "  Bit list: %u tool numbers", (unsigned) this->tracker_.bit_list().size());
  }
}

void Z1Component::loop() {
  const uint32_t now = millis();
  if (!network::is_connected()) return;

  if (!this->udp_.is_open() && now - this->udp_retry_ >= 5000) {
    this->udp_retry_ = now;
    if (this->udp_.open(::z1lib::DISCOVERY_PORT)) {
      ESP_LOGD(TAG, "Listening for announcements on UDP %u", ::z1lib::DISCOVERY_PORT);
    } else {
      ESP_LOGW(TAG, "Could not open UDP %u", ::z1lib::DISCOVERY_PORT);
    }
  }
  this->udp_.poll([&](const std::string &text) {
    ::z1lib::Announcement a;
    if (!::z1lib::parse_announcement(text, a)) return;
    const bool first = this->tracker_.name().empty();
    const std::string was = this->tracker_.ip();
    if (!this->tracker_.on_announcement(now, a)) return;
    if (first) {
      ESP_LOGI(TAG, "Found %s at %s:%u", a.name.c_str(), a.ip.c_str(), a.port);
    } else if (this->tracker_.ip() != was) {
      ESP_LOGI(TAG, "%s moved from %s to %s", a.name.c_str(), was.c_str(), a.ip.c_str());
    }
  });

  if (this->client_.busy()) {
    switch (this->client_.poll(now)) {
      case ::z1lib::StatusClient::Result::OK:
        this->tracker_.on_status(now, this->client_.status());
        this->last_error_.clear();
        break;
      case ::z1lib::StatusClient::Result::FAILED:
        this->tracker_.on_poll_failed(now);
        if (this->client_.error() != this->last_error_) {
          ESP_LOGW(TAG, "Status poll to %s failed: %s", this->tracker_.ip().c_str(), this->client_.error().c_str());
          this->last_error_ = this->client_.error();
        }
        break;
      default:
        break;
    }
  } else if (this->tracker_.should_poll(now)) {
    this->tracker_.poll_started(now);
    if (!this->client_.start(this->tracker_.ip(), this->tracker_.port(), now)) this->tracker_.on_poll_failed(now);
  }

  this->job_file_(now);
  this->publish_(now);
}

// Which file the job plays and its line count, once per job (and again after
// being offline), so progress and time left can go by lines.
void Z1Component::job_file_(uint32_t now) {
  auto &t = this->tracker_;
  if (this->job_.busy()) {
    switch (this->job_.poll(now)) {
      case ::z1lib::JobFileClient::Result::OK:
        if (this->job_.downloaded()) {
          this->job_plan_ = this->job_.take_plan();
          this->job_md5_ = this->job_.md5();
        }
        ESP_LOGI(TAG, "Job file %s: %u lines, %u bits named, %u tool changes%s", this->job_.path().c_str(),
                 (unsigned) this->job_plan_.lines, (unsigned) this->job_plan_.tools.size(),
                 (unsigned) this->job_plan_.changes.size(), this->job_.downloaded() ? "" : " (read before)");
        for (const auto &tool : this->job_plan_.tools)
          ESP_LOGD(TAG, "  T%d: %s (%s)", tool.number, ::z1lib::bit_label(tool).c_str(), tool.name.c_str());
        t.set_job_plan(this->job_epoch_asked_, this->job_plan_);
        this->bit_check_ = t.bit_list().check_job(this->job_plan_);
        if (!this->bit_check_.empty() && this->bit_check_ != "OK")
          ESP_LOGW(TAG, "Bit list: %s", this->bit_check_.c_str());
        this->job_epoch_done_ = this->job_epoch_asked_;
        break;
      case ::z1lib::JobFileClient::Result::IDLE:
        ESP_LOGD(TAG, "Job file: the Z1 says nothing is playing; asking again soon");
        this->job_backoff_ = 5000;
        break;
      case ::z1lib::JobFileClient::Result::FAILED:
        ESP_LOGW(TAG, "Job file %s: %s", this->job_.path().c_str(), this->job_.error().c_str());
        if (this->job_.give_up()) {
          this->job_epoch_done_ = this->job_epoch_asked_;  // progress stays on the percentage
        } else {
          this->job_backoff_ = this->job_.refused() ? 15000 : 30000;  // don't fight Studio
        }
        break;
      default:
        break;
    }
    return;
  }
  if (!t.job_plan_wanted(now) || t.job_epoch() == this->job_epoch_done_) return;
  if (this->job_backoff_ && now - this->job_tried_at_ < this->job_backoff_) return;
  this->job_epoch_asked_ = t.job_epoch();
  this->job_tried_at_ = now;
  this->job_backoff_ = 0;
  if (!this->job_.start(t.ip(), t.port(), now, this->job_md5_)) {
    ESP_LOGW(TAG, "Job file: %s", this->job_.error().c_str());
    this->job_backoff_ = 30000;
  }
}

static void pub(sensor::Sensor *s, float v) {
  if (s == nullptr) return;
  const float old = s->get_raw_state();
  if (std::isnan(v) && std::isnan(old)) return;
  if (s->has_state() && v == old) return;
  s->publish_state(v);
}
static void pub(text_sensor::TextSensor *s, const std::string &v) {
  if (s != nullptr && (!s->has_state() || s->get_raw_state() != v)) s->publish_state(v);
}
static void pub(binary_sensor::BinarySensor *s, bool v) {
  if (s != nullptr && (!s->has_state() || s->state != v)) s->publish_state(v);
}

void Z1Component::publish_(uint32_t now) {
  const auto &t = this->tracker_;
  const bool online = t.online(now);
  pub(this->online_bs_, online);
  pub(this->state_ts_, online ? ::z1lib::state_name(t.state(now)) : "Offline");
  pub(this->halt_ts_, ::z1lib::halt_reason(t.halt(now)));
  pub(this->ip_ts_, t.ip());
  const int tool = t.tool(now), next = t.pending_tool(now);
  pub(this->tool_s_, tool >= 0 ? (float) tool : NAN);
  pub(this->next_tool_s_, next >= 0 ? (float) next : NAN);
  pub(this->tool_length_s_, t.tool_length(now));
  pub(this->job_time_s_, t.job_active(now) ? (float) t.job_seconds(now) : NAN);
  const int progress = t.job_progress(now), left = t.job_eta_seconds(now);
  pub(this->job_progress_s_, progress >= 0 ? (float) progress : NAN);
  pub(this->time_left_s_, left >= 0 ? (float) left : NAN);
  pub(this->tool_change_bs_, t.tool_change(now));
  // The bits' names from the job file's tool table; empty when it has none.
  const auto *in = t.tool_info(tool);
  const auto next_change = t.next_change(now);
  const int named_next = next >= 0 ? next : next_change.tool;
  const auto *coming = t.tool_info(named_next);
  pub(this->tool_name_ts_, in != nullptr ? in->name : "");
  pub(this->next_tool_name_ts_, coming != nullptr ? coming->name : "");
  if (!t.job_active(now)) this->bit_check_.clear();
  pub(this->bit_check_ts_, this->bit_check_);
  pub(this->next_change_s_, next >= 0 ? 0.0f : next_change.seconds >= 0 ? (float) next_change.seconds : NAN);
  // One log line per change of what matters at the machine.
  const std::string summary = std::string(online ? ::z1lib::state_name(t.state(now)) : "Offline") +
                              " tool " + std::to_string(tool) + " next " + std::to_string(next) +
                              (t.job_active(now) ? " job" : "");
  if (summary != this->last_summary_) {
    ESP_LOGI(TAG, "%s", summary.c_str());
    this->last_summary_ = summary;
  }
  pub(this->job_active_bs_, t.job_active(now));
  pub(this->alarm_bs_, t.alarm(now));
}

}  // namespace z1
}  // namespace esphome
