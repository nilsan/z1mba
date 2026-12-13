#pragma once
// What z1mba believes about the machine, from two sources:
//  - the UDP announcement (once a second and on every change, state only), and
//  - the TCP status reply (tool, job, halt), polled on a schedule.
// The tracker merges them and says when to poll next: right away when the UDP
// state changes, then fast during a tool change, slower during a job, slow
// when idle, and seldom when the machine is gone. Plain C++, no ESPHome, so
// tests/test_z1_tracker.cpp drives it with made-up times.
//
// Times are milliseconds from millis(); differences are unsigned so they
// survive the 49-day wrap.
#include <cmath>
#include <cstdint>
#include <string>

#include "z1_bits.h"
#include "z1_job.h"
#include "z1_proto.h"

namespace z1lib {

struct TrackerConfig {
  uint32_t tool_poll_ms = 1000;      // in Tool, or a tool change on its way
  uint32_t job_poll_ms = 2000;       // a file is loaded
  uint32_t idle_poll_ms = 10000;
  uint32_t offline_poll_ms = 30000;  // no announcement and the last polls failed
  uint32_t announce_timeout_ms = 5000;
  uint8_t fails_offline = 3;         // failed polls in a row before "offline"
};

class Tracker {
 public:
  explicit Tracker(TrackerConfig cfg = {}) : cfg_(cfg) {}

  // A fixed address from the config. Without one, the first announcement sets it.
  void set_target(const std::string &ip, uint16_t port) {
    ip_ = ip;
    port_ = port;
    fixed_ = !ip.empty();
  }
  // Only take announcements from this machine name (empty: any Z1).
  void set_name_filter(const std::string &name) { name_filter_ = name; }

  // Returns false when the announcement was ignored (another machine).
  // With a machine name the name wins: a fixed address is only where to start,
  // and the tracker follows the machine to a new DHCP lease.
  bool on_announcement(uint32_t now, const Announcement &a) {
    if (!name_filter_.empty() && a.name != name_filter_) return false;
    const bool by_name = !name_filter_.empty();
    if (fixed_ && !by_name && a.ip != ip_) return false;
    name_ = a.name;
    if (!fixed_ || (by_name && (a.ip != ip_ || a.port != port_))) {
      ip_ = a.ip;
      port_ = a.port;
    }
    announced_ = true;
    last_announce_ = now;
    if (a.has_state) {
      if (!udp_known_ || a.state != udp_state_) {
        udp_state_ = a.state;
        udp_known_ = true;
        udp_changed_ = now;
        poll_now_ = true;  // the details (wanted tool, job) are one poll away
      }
    }
    return true;
  }

  void on_status(uint32_t now, const Status &reply) {
    Status st = reply;
    // The Wi-Fi board's canned fallback reply: keep the job fields we had.
    if (st.has_job && st.job_line == 1234 && st.job_percent == 50 && st.job_seconds == 1200 && have_status_) {
      st.has_job = status_.has_job;
      st.job_line = status_.job_line;
      st.job_percent = status_.job_percent;
      st.job_seconds = status_.job_seconds;
    }
    // A job started, or we are back after being away: which file it plays is
    // to be asked again. The line count belongs to one job.
    const bool back = !have_status_ || fails_ >= cfg_.fails_offline;
    if (st.has_job && (back || !status_.has_job)) {
      job_epoch_++;
      plan_.clear();
    }
    if (!st.has_job) plan_.clear();
    track_progress_(st);
    status_ = st;
    have_status_ = true;
    last_status_ = now;
    fails_ = 0;
  }

  void on_poll_failed(uint32_t /*now*/) {
    if (fails_ < 255) fails_++;
  }

  bool has_target() const { return !ip_.empty() && port_ != 0; }
  const std::string &ip() const { return ip_; }
  uint16_t port() const { return port_; }
  const std::string &name() const { return name_; }

  bool should_poll(uint32_t now) const {
    if (!has_target()) return false;
    if (!polled_) return true;
    if (poll_now_) return true;
    return now - last_poll_ >= interval(now);
  }
  void poll_started(uint32_t now) {
    polled_ = true;
    last_poll_ = now;
    poll_now_ = false;
  }

  uint32_t interval(uint32_t now) const {
    if (!online(now)) return cfg_.offline_poll_ms;
    const State s = state(now);
    if (s == State::TOOL || pending_tool(now) >= 0) return cfg_.tool_poll_ms;
    if (job_active(now) || s == State::RUN || s == State::HOME) return cfg_.job_poll_ms;
    return cfg_.idle_poll_ms;
  }

  bool online(uint32_t now) const {
    if (announced_ && now - last_announce_ < cfg_.announce_timeout_ms) return true;
    return have_status_ && fails_ < cfg_.fails_offline;
  }

  // The newer of the two sources wins.
  State state(uint32_t now) const {
    if (!online(now)) return State::UNKNOWN;
    const bool udp_fresh = udp_known_ && now - last_announce_ < cfg_.announce_timeout_ms;
    if (udp_fresh && (!have_status_ || (int32_t) (udp_changed_ - last_status_) > 0)) return udp_state_;
    if (have_status_) return status_.state;
    return udp_known_ ? udp_state_ : State::UNKNOWN;
  }

  // The tool in the spindle, -1 = none or measuring.
  int tool(uint32_t now) const { return online(now) && have_status_ && status_.has_tool ? status_.tool : -1; }
  float tool_length(uint32_t now) const {
    return online(now) && have_status_ ? status_.tool_length : NAN;
  }

  // The tool the machine wants next, or -1. The wanted field keeps its last
  // value after a change, so it only counts while it differs from the tool in
  // the spindle; -1 in the spindle means it is measuring the new bit, not
  // that another one is wanted (docs/Z1-PROTOCOL.md, "A tool change").
  int pending_tool(uint32_t now) const {
    if (!online(now) || !have_status_ || !status_.has_tool) return -1;
    const Status &s = status_;
    if (s.tool_wanted < 0 || s.tool < 0 || s.tool_wanted == s.tool) return -1;
    return s.tool_wanted;
  }

  bool tool_change(uint32_t now) const { return state(now) == State::TOOL; }
  bool job_active(uint32_t now) const { return online(now) && have_status_ && status_.has_job; }
  uint32_t job_seconds(uint32_t now) const { return job_active(now) ? status_.job_seconds : 0; }
  int job_percent(uint32_t now) const { return job_active(now) ? status_.job_percent : 0; }
  // What the job file says (lines, bits, tool changes), from the component's
  // JobFileClient. Each job (and each return after being offline) has a new
  // epoch; a plan only lands in the epoch it was asked for, so a late answer
  // can't stick to the next job.
  uint32_t job_epoch() const { return job_epoch_; }
  bool job_plan_wanted(uint32_t now) const { return job_active(now) && plan_.lines == 0; }
  void set_job_plan(uint32_t epoch, JobPlan plan) {
    if (epoch == job_epoch_ && have_status_ && status_.has_job) plan_ = std::move(plan);
  }
  const JobPlan &job_plan() const { return plan_; }
  uint32_t job_lines() const { return plan_.lines; }
  uint32_t job_line(uint32_t now) const { return job_active(now) ? status_.job_line : 0; }

  // What the job file's tool table says about a bit, or nullptr.
  const ToolInfo *tool_info(int number) const { return number < 0 ? nullptr : plan_.tool(number); }

  // Your fixed tool numbers, from the config (z1_bits.h); empty without one.
  BitList &bit_list() { return bits_; }
  const BitList &bit_list() const { return bits_; }
  BitCheck bit_check(int number) const { return bits_.check(number, tool_info(number)); }

  // The next tool change of the job: the first M6 after the line the job is on
  // that asks for another bit than the one in the spindle. tool -1: none
  // (no plan, or no more changes). seconds -1: not known yet (the rate is
  // taken from the job so far, like the time left).
  struct NextChange {
    int tool = -1;
    int seconds = -1;
  };
  NextChange next_change(uint32_t now) const {
    NextChange n;
    if (!job_active(now) || plan_.lines == 0) return n;
    const uint32_t line = status_.job_line;
    const int in = tool(now);
    for (const auto &c : plan_.changes) {
      if (c.line <= line || c.tool == in) continue;
      n.tool = c.tool;
      n.seconds = seconds_to_line(now, c.line);
      break;
    }
    return n;
  }
  // Seconds until the job gets to `target`, at the time per line so far; 0 when
  // it is there; -1 when not known yet.
  int seconds_to_line(uint32_t now, uint32_t target) const {
    const uint32_t line = job_line(now);
    if (line == 0 || status_.job_seconds < ETA_LINES_MIN_SECONDS) return -1;
    if (target <= line) return 0;
    return static_cast<int>(static_cast<uint64_t>(status_.job_seconds) * (target - line) / line);
  }

  // How far the job is, 0-100, or -1 when that cannot be told.
  // With the file's line count: the line of the last move out of the total,
  // held below 100 until the job ends. Without it, the percentage, which counts
  // bytes read while the Z1 reads up to 224 lines ahead: on a short file it
  // reads 60-90 % from the first second and means nothing, on a long one it
  // follows the cutting. So that only counts when the first reading was low.
  int job_progress(uint32_t now) const {
    if (!job_active(now)) return -1;
    const uint32_t lines = plan_.lines;
    if (lines > 0) {
      const uint64_t pct = static_cast<uint64_t>(status_.job_line) * 100 / lines;
      return static_cast<int>(pct > 99 ? 99 : pct);
    }
    return prog_known_ && prog_p0_ <= PROGRESS_FIRST_MAX ? status_.job_percent : -1;
  }
  // Seconds left, or -1. The job clock stops during a tool change, so the wait
  // for the button does not count as cutting time. With the line count: the
  // time per line so far, times the lines left. Without it: the rate of the
  // percentage since the first reading, once it has run a while.
  int job_eta_seconds(uint32_t now) const {
    if (job_progress(now) < 0) return -1;
    const uint32_t lines = plan_.lines;
    if (lines > 0) {
      const uint32_t line = status_.job_line < lines ? status_.job_line : lines;
      if (line == 0 || status_.job_seconds < ETA_LINES_MIN_SECONDS) return -1;
      return static_cast<int>(static_cast<uint64_t>(status_.job_seconds) * (lines - line) / line);
    }
    const uint32_t dt = status_.job_seconds - prog_t0_;
    const int dp = status_.job_percent - prog_p0_;
    if (dt < ETA_MIN_SECONDS || dp < ETA_MIN_PERCENT) return -1;
    if (status_.job_percent >= 100) return 0;
    return static_cast<int>(static_cast<uint64_t>(100 - status_.job_percent) * dt / static_cast<uint32_t>(dp));
  }

  int halt(uint32_t now) const { return online(now) && have_status_ ? status_.halt : 0; }
  // Spindle rpm (0 when stopped, -1 unknown) and the feed and spindle overrides in % (100 = none).
  int spindle_rpm(uint32_t now) const {
    return online(now) && have_status_ && !std::isnan(status_.spindle_rpm) ? static_cast<int>(status_.spindle_rpm) : -1;
  }
  int feed_override(uint32_t now) const { return online(now) && have_status_ ? status_.feed_override : 100; }
  int spindle_override(uint32_t now) const { return online(now) && have_status_ ? status_.spindle_override : 100; }
  bool alarm(uint32_t now) const { return state(now) == State::ALARM || halt(now) > 0; }
  const Status &status() const { return status_; }

 private:
  static constexpr int PROGRESS_FIRST_MAX = 20;  // % at the first reading: the file is long enough
  static constexpr uint32_t ETA_MIN_SECONDS = 120;
  static constexpr int ETA_MIN_PERCENT = 2;
  static constexpr uint32_t ETA_LINES_MIN_SECONDS = 30;  // the first moves say little about the rest

  // The first reading of each job, which the rate is measured from.
  void track_progress_(const Status &st) {
    if (!st.has_job) {
      prog_known_ = false;
      return;
    }
    if (!prog_known_ || st.job_seconds < prog_t0_ || st.job_percent < prog_p0_) {
      prog_known_ = true;
      prog_t0_ = st.job_seconds;
      prog_p0_ = st.job_percent;
    }
  }

  uint32_t job_epoch_ = 0;
  JobPlan plan_;
  BitList bits_;
  bool prog_known_ = false;
  uint32_t prog_t0_ = 0;
  int prog_p0_ = 0;

  TrackerConfig cfg_;
  std::string ip_, name_, name_filter_;
  uint16_t port_ = 0;
  bool fixed_ = false;

  bool announced_ = false, udp_known_ = false;
  uint32_t last_announce_ = 0, udp_changed_ = 0;
  State udp_state_ = State::UNKNOWN;

  bool have_status_ = false;
  uint32_t last_status_ = 0;
  Status status_;
  uint8_t fails_ = 0;

  bool polled_ = false, poll_now_ = false;
  uint32_t last_poll_ = 0;
};

}  // namespace z1lib
