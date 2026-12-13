#pragma once
// What the screen shows, where, and when to redraw it, for a screen of any
// size. Plain C++ like the other headers here: it draws through a Canvas (see
// draw() below), which is ESPHome's display on the device (components/z1_screen)
// and a recorder in the native tests.
//
//   View      the facts the screen shows, from the Tracker (make_view) and from
//             what happened before (Journal: job done, when a change began)
//   Content   the words for a View: a state band, the big bit, detail lines
//   draw()    lays Content out on the canvas from its width and height
//   Refresher decides when a changed View is worth an e-paper refresh
//
// The design, for a screen read from across the room:
//  - the screen says what the machine is doing by its look alone: a white band
//    when idle, a black band when it runs or waits for you, red when it is
//    critical (an alarm) or done;
//  - the big text is the bit (white in a black box, to load, at a tool change),
//    or how long the job took;
//  - black text on white for everything else: small white text on black, and
//    red on black, are hard to read on e-paper;
//  - the lines beside it say what is useful in that state: time left and when
//    it will be done, which bit comes out, what comes after;
//  - red only for what matters most: an alarm, a finished job, a bit that is
//    not what your bit list says. A three-colour e-paper redraws black and
//    white in about a second without a flash (components/z1_epaper), but red
//    takes a full 5.5 s refresh, so red is kept for when it is worth it.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

#include "z1_tracker.h"

namespace z1lib {

// Bit changes marked along the progress bar; a job with more gets a plain bar.
static constexpr int MAX_MARKS = 12;
using Marks = std::array<uint16_t, MAX_MARKS>;

enum class Mode : uint8_t { OFFLINE, SLEEP, IDLE, DONE, JOB, PAUSED, TOOL_CHANGE, ALARM };

struct View {
  Mode mode = Mode::OFFLINE;
  State state = State::UNKNOWN;
  int tool = -1;          // in the spindle; -1 none, or measuring the new one
  int wanted = -1;        // the bit to load, at a tool change
  int job_minutes = -1;   // rounded down to the step; -1 without a job
  int left_minutes = -1;  // time left, rounded up to the step; 0 less than one step; -1 unknown
  int progress = -1;      // 0-100; -1 unknown (a short file, or no job)
  int halt = 0;
  int rpm = -1;           // spindle, rounded to 100; -1 unknown, 0 stopped
  int feed_pct = 100;     // overrides
  int spindle_pct = 100;
  int finish_clock = -1;  // minute of the day the job should be done; -1 unknown
  int since_clock = -1;   // minute of the day this began: a tool change, the Z1 going
                          // offline or to sleep; or the last job ended
  int done_minutes = -1;  // how long the last job took (Job done, and Idle after it)
  bool stopped = false;   // the last job ended in an alarm
  // The big bit (the one to load at a tool change), from the job file's tool table.
  BitType bit = BitType::UNKNOWN;
  std::string bit_label;  // "Flat 2 mm"; from the bit list when the file has no table; else empty
  // The big bit against your bit list (z1_bits.h), and the list's bit when they differ.
  BitCheck check = BitCheck::NONE;
  std::string listed_label;
  int next_tool = -1;     // the job's next tool change (at a tool change: the one after it); -1 none or not known
  int next_minutes = -1;  // until then, rounded up to the step; 0 less than a step; -1 unknown
  // The job's bits in order, from its M6 lines (JobPlan::steps): how many, and
  // which one the tool change is for (0-based; -1 not known).
  int steps = 0;
  int step = -1;
  // Where the bit changes along the job, in per mille of its lines; for the progress bar.
  Marks marks{};
  int mark_count = 0;

  bool operator==(const View &o) const {
    return mode == o.mode && state == o.state && tool == o.tool && wanted == o.wanted && bit == o.bit &&
           bit_label == o.bit_label && check == o.check && listed_label == o.listed_label && next_tool == o.next_tool && next_minutes == o.next_minutes &&
           job_minutes == o.job_minutes && left_minutes == o.left_minutes && progress == o.progress &&
           halt == o.halt && rpm == o.rpm && feed_pct == o.feed_pct && spindle_pct == o.spindle_pct &&
           finish_clock == o.finish_clock && since_clock == o.since_clock && done_minutes == o.done_minutes &&
           stopped == o.stopped && steps == o.steps && step == o.step && marks == o.marks &&
           mark_count == o.mark_count;
  }
  bool operator!=(const View &o) const { return !(*this == o); }
};

// minute_step: the job clock moves in steps this size, so a running job costs
// a refresh every few minutes, not every minute.
inline View make_view(const Tracker &t, uint32_t now, int minute_step = 5) {
  View v;
  if (!t.online(now)) return v;
  const int step = std::max(1, minute_step);
  // Minutes rounded up to the step; 0 for less than one step, which reads
  // "soon" or "Almost done": rounded up it would always say a whole step.
  const auto in_steps = [step](int seconds) {
    return seconds < 0 ? -1 : seconds < step * 60 ? 0 : ((seconds + 59) / 60 + step - 1) / step * step;
  };
  v.state = t.state(now);
  v.tool = t.tool(now);
  v.halt = t.halt(now);
  if (t.job_active(now)) {
    v.job_minutes = static_cast<int>(t.job_seconds(now) / 60) / step * step;
    v.progress = t.job_progress(now);
    v.left_minutes = in_steps(t.job_eta_seconds(now));
    const auto next = t.next_change(now);
    v.next_tool = next.tool;
    if (next.tool >= 0) v.next_minutes = in_steps(next.seconds);
    const int rpm = t.spindle_rpm(now);
    v.rpm = rpm < 0 ? -1 : (rpm + 50) / 100 * 100;
    v.feed_pct = t.feed_override(now);
    v.spindle_pct = t.spindle_override(now);
  }
  // A tool change runs from the moment the Z1 names the new bit (several
  // seconds before it stops and asks for it) until the new bit is measured:
  // after the button the state is Run again, with -1 in the spindle.
  const int wanted = t.status().tool_wanted;
  const bool measuring = t.job_active(now) && t.tool(now) < 0 && wanted >= 0;
  if (t.alarm(now)) {
    v.mode = Mode::ALARM;
  } else if (t.tool_change(now) || t.pending_tool(now) >= 0 || measuring) {
    v.mode = Mode::TOOL_CHANGE;
    // The wanted field, not pending_tool(): while the new bit is measured the
    // spindle reads -1 and the screen should keep showing which bit it is.
    v.wanted = wanted;
  } else if (v.state == State::SLEEP) {
    v.mode = Mode::SLEEP;
  } else if (v.state == State::HOLD || v.state == State::PAUSE || v.state == State::WAIT) {
    v.mode = Mode::PAUSED;
  } else {
    v.mode = t.job_active(now) ? Mode::JOB : Mode::IDLE;
  }
  // The next change only while cutting or paused; at a tool change, that one is the news.
  if (v.mode != Mode::JOB && v.mode != Mode::PAUSED) v.next_tool = v.next_minutes = -1;
  // The job's bits in order, from the M6 lines of its file.
  const JobPlan &plan = t.job_plan();
  if (t.job_active(now) && plan.lines > 0 && !plan.changes.empty()) {
    const auto steps = plan.steps();
    v.steps = static_cast<int>(steps.size());
    int marks = 0;
    for (const auto &s : steps) {
      const uint32_t pm = static_cast<uint32_t>(static_cast<uint64_t>(s.line) * 1000 / plan.lines);
      if (pm < 10 || pm > 990) continue;  // at the very start or end: no change to see
      if (marks == MAX_MARKS) {
        marks = 0;  // too many to draw; a plain bar rather than a misleading one
        break;
      }
      v.marks[marks++] = static_cast<uint16_t>(pm);
    }
    v.mark_count = marks;
    if (v.mode == Mode::TOOL_CHANGE && v.wanted >= 0) {
      // Which change this is: the wanted bit's M6 nearest the line the job is
      // on (the Z1 reports the line of the last move, a few lines before the M6).
      const uint32_t line = t.job_line(now);
      uint32_t best = UINT32_MAX;
      for (int i = 0; i < v.steps; i++) {
        if (steps[i].tool != v.wanted) continue;
        const uint32_t d = steps[i].line > line ? steps[i].line - line : line - steps[i].line;
        if (d < best) {
          best = d;
          v.step = i;
        }
      }
      // And the change after it: whether to stay by the machine.
      if (v.step >= 0 && v.step + 1 < v.steps) {
        v.next_tool = steps[v.step + 1].tool;
        v.next_minutes = in_steps(t.seconds_to_line(now, steps[v.step + 1].line));
      }
    }
  }
  // The big bit's type and size, when the job file or the bit list names it.
  const int big = v.mode == Mode::TOOL_CHANGE ? v.wanted : v.tool;
  const ListedBit *listed = big > 0 ? t.bit_list().find(big) : nullptr;
  if (const ToolInfo *info = t.tool_info(big)) {
    v.bit = info->type;
    v.bit_label = bit_label(*info);
  } else if (listed != nullptr) {
    v.bit = listed->type;
    v.bit_label = bit_label(listed->as_tool());
  } else if (big == 0 || big == 9999) {
    v.bit = BitType::PROBE;
  } else if (big == 8888) {
    v.bit = BitType::LASER;
  }
  if (v.mode == Mode::TOOL_CHANGE || v.mode == Mode::JOB || v.mode == Mode::PAUSED) {
    v.check = t.bit_check(big);
    if (v.check == BitCheck::MISMATCH) v.listed_label = bit_label(listed->as_tool());
  }
  return v;
}


// The last job, kept across a restart of the ESP (z1_screen saves it in flash).
struct DoneRecord {
  uint8_t valid = 0;  // 1: a job ended and no new one has started
  uint8_t stopped = 0;
  int32_t minutes = -1;
};

// The View plus what the Tracker alone cannot say: that a job has just ended
// (and how long it took), and the clock times things happened at. clock_s is
// the time of day in seconds, -1 when the clock is not set.
//
// "Job done" stays until the next job starts, through the Z1 going idle or to
// sleep; done_for_ms > 0 turns it into idle with the last job after that long.
class Journal {
 public:
  explicit Journal(uint32_t done_for_ms = 0) : done_for_ms_(done_for_ms) {}

  // The last job from before a restart: done again, without the clock time
  // (the day it ended is not known).
  void restore(const DoneRecord &r, uint32_t now) {
    if (r.valid != 1 || in_job_) return;
    done_ = true;
    stopped_ = r.stopped != 0;
    done_minutes_ = r.minutes;
    done_at_ = now;
    done_clock_ = -1;
  }
  DoneRecord record() const {
    DoneRecord r;
    if (done_) {
      r.valid = 1;
      r.stopped = stopped_ ? 1 : 0;
      r.minutes = done_minutes_;
    }
    return r;
  }
  // True once after a job ended or a new one started: time to save record().
  bool take_changed() {
    const bool c = changed_;
    changed_ = false;
    return c;
  }

  View observe(const Tracker &t, uint32_t now, int32_t clock_s, int minute_step = 5) {
    View v = make_view(t, now, minute_step);
    const int step = std::max(1, minute_step);
    const int clock_min = clock_s >= 0 ? static_cast<int>(clock_s / 60) : -1;
    if (v.mode != last_mode_ && (v.mode == Mode::OFFLINE || v.mode == Mode::SLEEP || v.mode == Mode::TOOL_CHANGE))
      began_clock_ = clock_min;
    if (v.mode == Mode::OFFLINE) {  // the job did not end, the Z1 went away
      last_mode_ = v.mode;
      v.since_clock = began_clock_;
      return v;
    }
    if (t.job_active(now)) {
      if (!in_job_) stopped_ = false;  // a new job
      job_seconds_ = t.job_seconds(now);
      in_job_ = true;
      if (done_) changed_ = true;
      done_ = false;
      if (v.mode == Mode::ALARM) stopped_ = true;
    } else if (in_job_) {
      in_job_ = false;
      done_ = true;
      done_at_ = now;
      done_minutes_ = static_cast<int>((job_seconds_ + 30) / 60);
      done_clock_ = clock_min;
      changed_ = true;
    }
    last_mode_ = v.mode;

    if (v.mode == Mode::TOOL_CHANGE || v.mode == Mode::SLEEP) v.since_clock = began_clock_;
    if (v.left_minutes >= 0 && clock_min >= 0)
      v.finish_clock = (clock_min + v.left_minutes + step - 1) / step * step % (24 * 60);
    if ((v.mode == Mode::IDLE || v.mode == Mode::SLEEP) && done_) {
      // "Job done" until the next job (or done_for_ms, then idle with the last
      // job beside the bit); its clock time only for a day, after that it would mislead.
      const uint32_t ago = now - done_at_;
      if (done_for_ms_ == 0 || ago < done_for_ms_) v.mode = Mode::DONE;
      else if (v.mode == Mode::SLEEP) return v;
      v.done_minutes = done_minutes_;
      v.stopped = stopped_;
      v.since_clock = ago < 24UL * 3600 * 1000 ? done_clock_ : -1;
    }
    return v;
  }

 private:
  uint32_t done_for_ms_;
  Mode last_mode_ = Mode::OFFLINE;
  bool in_job_ = false, done_ = false, stopped_ = false, changed_ = false;
  uint32_t job_seconds_ = 0, done_at_ = 0;
  int done_minutes_ = -1, done_clock_ = -1, began_clock_ = -1;
};

// Makera's special tool numbers: 0 and 9999 are probes, 8888 the laser.
inline std::string tool_label(int tool) {
  if (tool < 0) return "-";
  if (tool == 0 || tool == 9999) return "Probe";
  if (tool == 8888) return "Laser";
  char buf[16];
  std::snprintf(buf, sizeof buf, "T%d", tool);
  return buf;
}

inline std::string clock_text(int minute_of_day) {
  char buf[8];
  std::snprintf(buf, sizeof buf, "%d:%02d", minute_of_day / 60 % 24, minute_of_day % 60);
  return buf;
}

inline std::string minutes_text(int minutes) {
  if (minutes < 60) return std::to_string(minutes) + " min";
  char buf[16];
  std::snprintf(buf, sizeof buf, "%dh %02d", minutes / 60, minutes % 60);
  return buf;
}

enum class Ink : uint8_t { PAPER, INK, ACCENT };  // white, black, red (black on two-colour screens)
enum class Size : uint8_t { SMALL, MEDIUM, BIG };
enum class Align : uint8_t { LEFT, CENTER, RIGHT };
// The band's look: idle, busy, or critical (red).
enum class Band : uint8_t { CALM, BUSY, ALERT };

struct Line {
  std::string text;
  Size size = Size::SMALL;
  Ink ink = Ink::INK;
};

struct Content {
  Band band = Band::CALM;
  std::string title;   // in the band, left
  std::string corner;  // in the band, right
  std::string hero;    // the one thing to read from across the room
  bool hero_alert = false;  // hero in paper on a block of hero_box: act now, or look
  Ink hero_box = Ink::INK;
  BitType hero_bit = BitType::UNKNOWN;  // a pictogram of the bit beside the hero
  Line lines[3];  // beside the hero; centred in the whole screen when there is no hero
  int progress = -1;  // a bar along the bottom, 0-100; -1 none
  Marks marks{};      // the bar split where the bit changes, in per mille
  int mark_count = 0;
};

// A red line when the bit is not what your bit list says; empty text when it is.
inline Line bit_check_line(const View &v) {
  if (v.check == BitCheck::MISMATCH) {
    // Without " mm": the line beside a two-digit number is short, and the bit
    // above it already says mm.
    std::string what = v.listed_label;
    if (what.size() > 3 && what.compare(what.size() - 3, 3, " mm") == 0) what.resize(what.size() - 3);
    return {"list: " + what, Size::SMALL, Ink::ACCENT};
  }
  if (v.check == BitCheck::UNLISTED) return {"not in the bit list", Size::SMALL, Ink::ACCENT};
  return {};
}

// A job's length as the big text: "47m", "1h47" (the big font has few letters).
inline std::string duration_text(int minutes) {
  if (minutes < 60) return std::to_string(minutes) + "m";
  char buf[16];
  std::snprintf(buf, sizeof buf, "%dh%02d", minutes / 60, minutes % 60);
  return buf;
}

// "next T3 in 15 min", "then T3 soon"; "next T3" before the rate is known.
inline std::string next_text(const View &v, const char *word) {
  const std::string when = v.next_minutes > 0   ? " in " + minutes_text(v.next_minutes)
                           : v.next_minutes == 0 ? " soon"
                                                 : "";
  return word + tool_label(v.next_tool) + when;
}

inline Content compose(const View &v) {
  Content c;
  const std::string elapsed = v.job_minutes >= 0 ? minutes_text(v.job_minutes) : "";
  c.hero = tool_label(v.tool);
  c.hero_bit = v.bit;
  switch (v.mode) {
    case Mode::OFFLINE:
    case Mode::SLEEP:
      c.title = "z1mba";
      c.hero.clear();
      c.hero_bit = BitType::UNKNOWN;
      c.lines[0] = {v.mode == Mode::OFFLINE ? "Z1 offline" : "Z1 asleep", Size::MEDIUM};
      if (v.since_clock >= 0) c.lines[1] = {"since " + clock_text(v.since_clock)};
      break;
    case Mode::IDLE:
      c.title = "Idle";
      c.lines[0] = {"Ready", Size::MEDIUM};
      if (v.done_minutes >= 0) {
        c.lines[1] = {std::string(v.stopped ? "last job stopped " : "last job ") + minutes_text(v.done_minutes)};
        if (v.since_clock >= 0) c.lines[2] = {"ended " + clock_text(v.since_clock)};
      }
      break;
    case Mode::DONE:
      // Red: the job is over, come and take it out. How long it took is the big text.
      c.band = Band::ALERT;
      c.title = v.stopped ? "Job stopped" : "Job done";
      if (v.since_clock >= 0) c.corner = clock_text(v.since_clock);
      if (v.done_minutes >= 0) {
        c.hero = duration_text(v.done_minutes);
        c.hero_alert = true;
        c.hero_box = Ink::ACCENT;
        c.hero_bit = BitType::UNKNOWN;
        c.lines[0] = {"cutting time", Size::MEDIUM};
        if (v.tool >= 0) c.lines[1] = {tool_label(v.tool) + " in the spindle"};
      } else {
        c.lines[0] = {"Ready to unload", Size::MEDIUM};
      }
      break;
    case Mode::JOB: {
      c.band = Band::BUSY;
      c.title = state_name(v.state);
      c.corner = elapsed;
      c.progress = v.progress;
      c.marks = v.marks;
      c.mark_count = v.mark_count;
      // Up to three lines, most useful first: time left, an override (red: out
      // of the ordinary, so before the rest), when it will be done, the spindle.
      int n = 0;
      const auto add = [&](Line l) {
        if (n < 3) c.lines[n++] = l;
      };
      if (v.left_minutes > 0) add({minutes_text(v.left_minutes) + " left", Size::MEDIUM});
      if (v.left_minutes == 0) add({"Almost done", Size::MEDIUM});
      // Overrides first after the time: out of the ordinary, but not red.
      if (v.feed_pct != 100) add({"Feed override " + std::to_string(v.feed_pct) + "%"});
      if (v.spindle_pct != 100) add({"Spindle override " + std::to_string(v.spindle_pct) + "%"});
      if (v.check == BitCheck::MISMATCH || v.check == BitCheck::UNLISTED) add(bit_check_line(v));
      if (v.next_tool >= 0) add({next_text(v, "next ")});
      else if (v.steps >= 2) add({"last bit"});  // no more changes: free to go
      if (v.finish_clock >= 0) add({"done about " + clock_text(v.finish_clock)});
      if (!v.bit_label.empty()) add({v.bit_label});
      if (v.rpm > 0) add({std::to_string(v.rpm) + " rpm", n == 0 ? Size::MEDIUM : Size::SMALL});
      break;
    }
    case Mode::PAUSED:
      c.band = Band::BUSY;
      c.title = state_name(v.state);
      c.corner = elapsed;
      c.lines[0] = {"Job paused", Size::MEDIUM};
      c.lines[1] = {"resume on the Z1"};
      break;
    case Mode::TOOL_CHANGE: {
      // A red band: the reason to go to the machine, worth the slower full
      // refresh red needs. The bit to load white in a black box.
      c.band = Band::ALERT;
      // "Change 3 of 4" when the job file tells; the band's red says the rest.
      c.title = v.steps >= 2 && v.step >= 0
                    ? "Change " + std::to_string(v.step + 1) + " of " + std::to_string(v.steps)
                    : "Tool change";
      c.corner = v.since_clock >= 0 ? "since " + clock_text(v.since_clock) : elapsed;
      c.hero = v.wanted >= 0 ? tool_label(v.wanted) : "?";
      c.hero_alert = true;
      // Up to three lines, most useful first: the bit to load (its type and
      // size say more than the number, which is big already), a bit that is not
      // what the list says, the bit that comes out, and what comes after this.
      // All in the medium size, to read from a step away; draw() falls back to
      // the small one for a line that is too wide.
      int n = 0;
      const auto add = [&](Line l) {
        l.size = Size::MEDIUM;
        if (n < 3 && !l.text.empty()) c.lines[n++] = l;
      };
      Line after;
      if (v.next_tool >= 0) after = {next_text(v, "then ")};
      else if (v.steps >= 2 && v.step >= 0) after = {"last bit"};
      if (v.tool < 0 && v.wanted >= 0) {
        // After the button the Z1 measures the new bit's length on its sensor.
        // A wrong bit before the rest: on a small screen the last line is cut.
        if (v.bit_label.empty()) {
          add({"Measuring", Size::MEDIUM});
          add(bit_check_line(v));
          add({"the new bit"});
        } else {
          add({v.bit_label, Size::MEDIUM});
          add(bit_check_line(v));
          add({"measuring length"});
        }
        add(after);
      } else {
        // The bit's name alone when there is one: the red block beside it already says "load this".
        if (v.wanted < 0) add({"Insert the next bit", Size::MEDIUM});
        else add({v.bit_label.empty() ? "Insert " + tool_label(v.wanted) : v.bit_label, Size::MEDIUM});
        add(bit_check_line(v));
        if (v.tool >= 0 && v.tool != v.wanted) add({"remove " + tool_label(v.tool)});
        add(after);
        add({"press the button"});
      }
      break;
    }
    case Mode::ALARM:
      c.band = Band::ALERT;
      c.title = "Alarm";
      c.corner = elapsed;
      c.hero = "!";
      c.hero_alert = true;
      c.hero_box = Ink::ACCENT;
      c.hero_bit = BitType::UNKNOWN;
      c.lines[0] = {v.halt > 0 ? halt_reason(v.halt) : "Alarm", Size::MEDIUM};
      c.lines[1] = {"check the Z1"};
      break;
  }
  return c;
}

// A box on the canvas; the tests check that every one stays on the screen.
struct Box {
  int x, y, w, h;
};

// The Canvas draw() needs:
//   int width(); int height();
//   void fill(Ink);  void box(Box, Ink);  void vline(int x, int y, int h, Ink);
//   void triangle(int x0, int y0, int x1, int y1, int x2, int y2, Ink);  void disc(int cx, int cy, int r, Ink);
//   int text_width(Size, const std::string &);  int text_height(Size);
//   void text(int x, int y_top, Size, Ink, Align, const std::string &);
namespace detail {

// The largest size, from `from` down, that fits the box; shortened with ".."
// when even the smallest does not.
template<class C> std::string fit(C &c, const std::string &s, int max_w, int max_h, Size from, Size &out) {
  for (int i = static_cast<int>(from); i >= 0; i--) {
    out = static_cast<Size>(i);
    if (c.text_width(out, s) <= max_w && c.text_height(out) <= max_h) return s;
  }
  out = Size::SMALL;
  if (c.text_height(out) > max_h) return "";
  std::string t = s;
  while (!t.empty() && c.text_width(out, t + "..") > max_w) t.pop_back();
  return t.empty() ? "" : t + "..";
}

template<class C> void text_in(C &c, Box b, Size from, Ink ink, Align a, const std::string &s) {
  if (s.empty() || b.w <= 0 || b.h <= 0) return;
  Size size;
  const std::string t = fit(c, s, b.w, b.h, from, size);
  if (t.empty()) return;
  const int x = a == Align::LEFT ? b.x : a == Align::RIGHT ? b.x + b.w : b.x + b.w / 2;
  c.text(x, b.y + (b.h - c.text_height(size)) / 2, size, ink, a, t);
}

// The bit seen from the side, shank up, in box b: what kind of bit it is at a
// glance (flat, ball, V, drill...), drawn in `ink`; `gap` cuts the flutes.
template<class C> void draw_bit(C &c, Box b, BitType type, Ink ink, Ink gap) {
  const int w = b.w, h = b.h, cx = b.x + w / 2, bottom = b.y + h;
  const int shank_h = h * 2 / 5, top = b.y + shank_h, body_h = h - shank_h;
  const int slit = std::max(1, h / 28);
  auto shank = [&](int sw) { c.box({cx - sw / 2, b.y, sw, shank_h + 1}, ink); };
  // The helix seen from the side: thin bands rising to the right, across the body.
  auto flutes = [&](Box body) {
    const int x0 = body.x, x1 = body.x + body.w - 1, rise = body.w / 2, pitch = std::max(4, body.w * 4 / 5);
    for (int y = body.y + pitch / 2; y + rise + slit < body.y + body.h; y += pitch) {
      c.triangle(x0, y + rise, x1, y, x1, y + slit, gap);
      c.triangle(x0, y + rise, x1, y + slit, x0, y + rise + slit, gap);
    }
  };
  switch (type) {
    case BitType::FLAT:
    case BitType::CORN: {
      shank(w / 2);
      const Box body{b.x, top, w, body_h};
      c.box(body, ink);
      if (type == BitType::FLAT) {
        flutes(body);
      } else {  // a corn cob: a grid of notches
        const int cell = std::max(3, w / 4);
        for (int y = top + cell / 2, row = 0; y + slit <= bottom - cell / 2; y += cell, row++)
          for (int x = b.x + (row % 2 ? cell : cell / 2); x + slit <= b.x + w - 1; x += cell) c.box({x, y, slit, slit}, gap);
      }
      break;
    }
    case BitType::SINGLE_FLUTE: {
      // One deep flute: a single wide band winding round the body.
      shank(w / 2);
      const Box body{b.x, top, w, body_h};
      c.box(body, ink);
      const int x0 = body.x, x1 = body.x + body.w - 1, rise = body.w, band = std::max(2, body.h / 6);
      for (int y = body.y + band / 2; y + rise + band < body.y + body.h; y += rise + band * 2) {
        c.triangle(x0, y + rise, x1, y, x1, y + band, gap);
        c.triangle(x0, y + rise, x1, y + band, x0, y + rise + band, gap);
      }
      break;
    }
    case BitType::THREAD: {
      // A thread mill: a thin neck, then a short head of teeth pointing out.
      shank(w / 2);
      const int neck_w = std::max(2, w / 4), head_h = body_h / 2, core = std::max(2, w / 3);
      c.box({cx - neck_w / 2, top, neck_w, body_h - head_h + 1}, ink);
      c.box({cx - core / 2, bottom - head_h, core, head_h}, ink);
      const int teeth = 3, pitch = std::max(3, head_h / teeth);
      for (int i = 0; i < teeth; i++) {
        const int y = bottom - head_h + i * pitch;
        c.triangle(cx - core / 2, y, cx - core / 2, y + pitch - 1, b.x, y + pitch / 2, ink);
        c.triangle(cx + core / 2, y, cx + core / 2, y + pitch - 1, b.x + w - 1, y + pitch / 2, ink);
      }
      break;
    }
    case BitType::BALL: {
      shank(w / 2);
      const int r = w / 2;
      c.box({b.x, top, w, body_h - r}, ink);
      c.disc(cx, bottom - r - 1, r, ink);
      flutes({b.x, top, w, body_h - r});
      break;
    }
    case BitType::BULL: {
      shank(w / 2);
      const int r = std::max(2, w / 4);
      c.box({b.x, top, w, body_h - r}, ink);
      c.box({b.x + r, bottom - r - 1, w - 2 * r, r + 1}, ink);
      c.disc(b.x + r, bottom - r - 1, r, ink);
      c.disc(b.x + w - r - 1, bottom - r - 1, r, ink);
      flutes({b.x, top, w, body_h - r});
      break;
    }
    case BitType::DRILL: {
      const int dw = w * 3 / 5, point = dw * 3 / 5;
      c.box({cx - dw / 2, b.y, dw, h - point}, ink);
      c.triangle(cx - dw / 2, bottom - point - 1, cx + dw / 2, bottom - point - 1, cx, bottom - 1, ink);
      flutes({cx - dw / 2, top, dw, body_h - point});
      break;
    }
    case BitType::VBIT:
      shank(w / 2);
      c.triangle(b.x, top, b.x + w - 1, top, cx, bottom - 1, ink);
      break;
    case BitType::CHAMFER: {
      shank(w / 2);
      const int collar = body_h / 4;
      c.box({b.x, top, w, collar}, ink);
      c.triangle(b.x, top + collar, b.x + w - 1, top + collar, cx, std::min(bottom - 1, top + collar + w / 2), ink);
      break;
    }
    case BitType::PROBE: {
      const int r = std::max(2, w / 3);
      c.box({cx - std::max(1, w / 8), b.y, std::max(2, w / 4), h - r}, ink);
      c.disc(cx, bottom - r - 1, r, ink);
      break;
    }
    case BitType::LASER: {
      const int head = h * 2 / 5;
      c.box({b.x, b.y, w, head}, ink);
      c.triangle(cx - w / 4, b.y + head, cx + w / 4, b.y + head, cx, bottom - 1, ink);
      break;
    }
    default:
      break;
  }
}

}  // namespace detail

template<class C> void draw(C &c, const Content &k) {
  const int W = c.width(), H = c.height();
  const int pad = std::max(2, std::min(W, H) / 40);
  c.fill(Ink::PAPER);

  // The band: title left, corner right. White with a rule under it when calm,
  // black when busy, red when critical.
  const int band_h = c.text_height(Size::MEDIUM) + 2 * pad;
  const Ink band_text = k.band == Band::CALM ? Ink::INK : Ink::PAPER;
  if (k.band == Band::CALM)
    c.box({0, band_h - std::max(1, pad / 2), W, std::max(1, pad / 2)}, Ink::INK);
  else
    c.box({0, 0, W, band_h}, k.band == Band::BUSY ? Ink::INK : Ink::ACCENT);
  // The title comes first; the corner gets what is left, in a smaller size or not at all.
  const int title_w = std::min(W - 4 * pad, c.text_width(Size::MEDIUM, k.title));
  const int corner_w = k.corner.empty() ? 0 : std::max(0, W - 7 * pad - title_w);
  detail::text_in(c, {2 * pad, 0, title_w, band_h}, Size::MEDIUM, band_text, Align::LEFT, k.title);
  Size corner_size;
  if (corner_w > 0 && detail::fit(c, k.corner, corner_w, band_h, Size::MEDIUM, corner_size) == k.corner)
    detail::text_in(c, {W - 2 * pad - corner_w, 0, corner_w, band_h}, Size::MEDIUM, band_text, Align::RIGHT,
                    k.corner);

  // Progress: a bar along the bottom, under everything else, split where the
  // bit changes: the job's bits at a glance, done ones solid.
  const int bar_h = k.progress >= 0 ? std::max(6, 2 * pad + 2) : 0;
  if (bar_h > 0) {
    const Box bar{pad, H - pad - bar_h, W - 2 * pad, bar_h};
    const int done = bar.w * std::clamp(k.progress, 0, 100) / 100;
    const int n = std::clamp(k.mark_count, 0, MAX_MARKS);
    for (int i = 0, x0 = 0; i <= n; i++) {
      const int x1 = i < n ? bar.w * std::clamp<int>(k.marks[i], 0, 1000) / 1000 : bar.w;
      // A gap of paper between bits; a bit too short to draw is left out.
      const int a = x0 + (i > 0 ? 1 : 0), b = x1 - (i < n ? 1 : 0);
      x0 = x1;
      if (b - a < 3) continue;
      c.box({bar.x + a, bar.y, b - a, bar.h}, Ink::INK);
      const int fill_to = std::clamp(done, a + 1, b - 1);
      if (fill_to < b - 1) c.box({bar.x + fill_to, bar.y + 1, b - 1 - fill_to, bar.h - 2}, Ink::PAPER);
    }
  }
  const int bottom = bar_h > 0 ? bar_h + pad : 0;
  const Box main{0, band_h, W, H - band_h - bottom};

  // The hero beside the lines on a wide screen, above them on a tall or square
  // one, or when a long hero ("Probe") would only fit beside them in a smaller font.
  // The pictogram, beside the hero: about a third as wide as the big text is tall.
  const int icon_w = k.hero_bit == BitType::UNKNOWN ? 0 : std::max(6, c.text_height(Size::BIG) * 3 / 10);
  const int icon_room = icon_w > 0 ? icon_w + 2 * pad : 0;
  const bool wide = W * 10 >= H * 13 && c.text_width(Size::BIG, k.hero) + 4 * pad <= W * 3 / 5;
  Box hero{0, 0, 0, 0}, rest;
  if (k.hero.empty()) {
    rest = {pad, main.y + pad, W - 2 * pad, main.h - 2 * pad};
  } else if (wide) {
    const int want = c.text_width(Size::BIG, k.hero) + 4 * pad + icon_room;
    const int hw = std::clamp(want, W * 2 / 5, W * 3 / 5);
    hero = {pad, main.y + pad, hw - pad, main.h - 2 * pad};
    rest = {hw + 2 * pad, main.y + pad, W - hw - 3 * pad, main.h - 2 * pad};
  } else {
    const int hh = std::min(c.text_height(Size::BIG) + 2 * pad, main.h * 3 / 5);
    hero = {pad, main.y + pad, W - 2 * pad, hh};
    rest = {pad, hero.y + hh + pad, W - 2 * pad, main.y + main.h - (hero.y + hh + 2 * pad)};
  }
  if (k.hero_alert) c.box(hero, k.hero_box);
  const Ink hero_ink = k.hero_alert ? Ink::PAPER : Ink::INK;
  Box hero_text{hero.x + pad, hero.y + pad, hero.w - 2 * pad, hero.h - 2 * pad};
  // The pictogram only when the number keeps its big size beside it.
  if (icon_w > 0 && !k.hero.empty() && c.text_width(Size::BIG, k.hero) <= hero_text.w - icon_room) {
    const int icon_h = std::min(hero_text.h, c.text_height(Size::BIG)) * 9 / 10;
    const int block = icon_room + c.text_width(Size::BIG, k.hero);  // icon and number, centred together
    const int x0 = hero_text.x + (hero_text.w - block) / 2;
    detail::draw_bit(c, {x0, hero_text.y + (hero_text.h - icon_h) / 2, icon_w, icon_h}, k.hero_bit, hero_ink,
                     k.hero_alert ? k.hero_box : Ink::PAPER);
    hero_text = {x0 + icon_room, hero_text.y, hero_text.w - (x0 - hero_text.x) - icon_room, hero_text.h};
    detail::text_in(c, hero_text, Size::BIG, hero_ink, Align::LEFT, k.hero);
  } else {
    detail::text_in(c, hero_text, Size::BIG, hero_ink, Align::CENTER, k.hero);
  }

  // The lines, as a block centred in what is left; each in its own size, or
  // smaller if it does not fit, and the block cut short if it is too tall.
  int total = 0, rows = 0;
  for (const auto &l : k.lines) {
    if (l.text.empty()) continue;
    const int h = c.text_height(l.size) + pad;
    if (total + h > rest.h) break;
    total += h;
    rows++;
  }
  int y = rest.y + (rest.h - total) / 2;
  for (int i = 0, row = 0; i < 3 && row < rows; i++) {
    const Line &l = k.lines[i];
    if (l.text.empty()) continue;
    const int h = c.text_height(l.size) + pad;
    const Align a = wide && !k.hero.empty() ? Align::LEFT : Align::CENTER;
    detail::text_in(c, {rest.x, y, rest.w, h}, l.size, l.ink, a, l.text);
    y += h;
    row++;
  }
}

// When to redraw. An e-paper refresh takes seconds and flashes, so a change
// that matters (mode, bit, alarm, an override) is drawn as soon as it has held
// still for `settle_ms` (the UDP state can flicker through a state for a
// moment), and anything else, like the job clock, at most every `calm_ms`.
// The first view settles too (the Z1's first status can lack the tool). At
// boot, "offline" waits `boot_ms` for the network and the Z1, so the first
// refresh shows the machine rather than an offline screen gone again seconds later.
class Refresher {
 public:
  Refresher(uint32_t settle_ms = 1500, uint32_t calm_ms = 300000, uint32_t boot_ms = 20000)
      : settle_ms_(settle_ms), calm_ms_(calm_ms), boot_ms_(boot_ms) {}

  static bool matters(const View &a, const View &b) {
    // A tool change coming within a step is worth a redraw: time to get the bit.
    const bool soon_a = a.next_tool >= 0 && a.next_minutes == 0, soon_b = b.next_tool >= 0 && b.next_minutes == 0;
    return a.mode != b.mode || a.tool != b.tool || a.wanted != b.wanted || a.halt != b.halt ||
           a.feed_pct != b.feed_pct || a.spindle_pct != b.spindle_pct || a.bit != b.bit ||
           a.bit_label != b.bit_label || a.check != b.check || a.next_tool != b.next_tool || soon_a != soon_b;
  }

  bool due(const View &v, uint32_t now) {
    if (drawn_ && v == shown_) {
      seen_ = false;
      return false;
    }
    if (!seen_ || v != seen_view_) {
      seen_view_ = v;
      seen_since_ = now;
      seen_ = true;
    }
    if (!drawn_ && v.mode == Mode::OFFLINE && now < boot_ms_) return false;
    if (now - seen_since_ < settle_ms_) return false;
    return !drawn_ || matters(shown_, v) || now - last_ >= calm_ms_;
  }

  void drawn(const View &v, uint32_t now) {
    shown_ = v;
    last_ = now;
    drawn_ = true;
    seen_ = false;
  }

  const View &shown() const { return shown_; }

 private:
  uint32_t settle_ms_, calm_ms_, boot_ms_;
  View shown_, seen_view_;
  uint32_t last_ = 0, seen_since_ = 0;
  bool drawn_ = false, seen_ = false;
};

}  // namespace z1lib
