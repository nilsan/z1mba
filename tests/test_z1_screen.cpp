// Native tests for z1_screen.h: what each state says, that the layout stays on
// the screen at every size, and when the screen is redrawn.
//
//   test_z1_screen [name W H small medium big]... [--svg DIR]
//
// tests/run.sh passes the presets in screens/*.yaml, and a few other e-paper
// sizes are built in; with --svg it also writes a preview of each screen and
// state, to look at in a browser.
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "../components/z1/z1_screen.h"
#include "../components/z1/z1_screen_samples.h"
#include "check.h"

using namespace z1lib;
using namespace z1lib::samples;

static JobPlan lines_plan(uint32_t lines, std::vector<ToolChangeAt> changes = {}, std::vector<ToolInfo> tools = {}) {
  JobPlan p;
  p.lines = lines;
  p.changes = std::move(changes);
  p.tools = std::move(tools);
  return p;
}

// Font sizes of one screen, in px as given to ESPHome's font:.
struct Preset {
  std::string name;
  int w, h, small, medium, big;
};

// Records what draw() does. Text is measured like a condensed bold face
// (Roboto Condensed: about 0.5 em per character, 1.17 em line height).
struct Canvas {
  struct Op {
    char kind;  // f fill, b box, v vline, t text, p triangle, c disc
    Box box;  // the bounds
    Ink ink;
    int pts[6];  // a triangle's corners; a disc's centre and radius
    Size size;
    std::string text;
  };
  Preset p;
  std::vector<Op> ops;

  int width() { return p.w; }
  int height() { return p.h; }
  int px(Size s) const { return s == Size::SMALL ? p.small : s == Size::MEDIUM ? p.medium : p.big; }
  int text_height(Size s) { return px(s) * 117 / 100; }
  int text_width(Size s, const std::string &t) { return static_cast<int>(t.size()) * px(s) / 2; }
  void fill(Ink i) { ops.push_back({'f', {0, 0, p.w, p.h}, i, {}, Size::SMALL, ""}); }
  void box(Box b, Ink i) { ops.push_back({'b', b, i, {}, Size::SMALL, ""}); }
  void vline(int x, int y, int h, Ink i) { ops.push_back({'v', {x, y, 1, h}, i, {}, Size::SMALL, ""}); }
  void triangle(int x0, int y0, int x1, int y1, int x2, int y2, Ink i) {
    const int lx = std::min({x0, x1, x2}), ly = std::min({y0, y1, y2});
    const Box b{lx, ly, std::max({x0, x1, x2}) - lx + 1, std::max({y0, y1, y2}) - ly + 1};
    ops.push_back({'p', b, i, {x0, y0, x1, y1, x2, y2}, Size::SMALL, ""});
  }
  void disc(int cx, int cy, int r, Ink i) {
    ops.push_back({'c', {cx - r, cy - r, 2 * r + 1, 2 * r + 1}, i, {cx, cy, r, 0, 0, 0}, Size::SMALL, ""});
  }
  void text(int x, int y, Size s, Ink i, Align a, const std::string &t) {
    const int w = text_width(s, t);
    const int x0 = a == Align::LEFT ? x : a == Align::RIGHT ? x - w : x - w / 2;
    ops.push_back({'t', {x0, y, w, text_height(s)}, i, {}, s, t});
  }

  bool on_screen(const Box &b) const { return b.x >= 0 && b.y >= 0 && b.x + b.w <= p.w && b.y + b.h <= p.h; }
  std::vector<const Op *> texts() const {
    std::vector<const Op *> out;
    for (const auto &o : ops)
      if (o.kind == 't') out.push_back(&o);
    return out;
  }
  const Op *find(const std::string &t) const {
    for (const auto &o : ops)
      if (o.kind == 't' && o.text == t) return &o;
    return nullptr;
  }

  std::string svg() const {
    auto colour = [](Ink i) { return i == Ink::PAPER ? "#fff" : i == Ink::INK ? "#111" : "#c22"; };
    std::string s = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + std::to_string(p.w * 2) +
                    "\" height=\"" + std::to_string(p.h * 2) + "\" viewBox=\"0 0 " + std::to_string(p.w) + " " +
                    std::to_string(p.h) + "\" style=\"border:1px solid #999\">\n";
    for (const auto &o : ops) {
      if (o.kind == 't') {
        s += "<text x=\"" + std::to_string(o.box.x) + "\" y=\"" + std::to_string(o.box.y + px(o.size)) +
             "\" font-family=\"Roboto Condensed,Arial Narrow,sans-serif\" font-weight=\"700\" font-size=\"" +
             std::to_string(px(o.size)) + "\" textLength=\"" + std::to_string(o.box.w) + "\" fill=\"" +
             colour(o.ink) + "\">" + o.text + "</text>\n";
      } else if (o.kind == 'p') {
        s += "<polygon points=\"" + std::to_string(o.pts[0]) + "," + std::to_string(o.pts[1]) + " " +
             std::to_string(o.pts[2]) + "," + std::to_string(o.pts[3]) + " " + std::to_string(o.pts[4]) + "," +
             std::to_string(o.pts[5]) + "\" fill=\"" + colour(o.ink) + "\"/>\n";
      } else if (o.kind == 'c') {
        s += "<circle cx=\"" + std::to_string(o.pts[0]) + "\" cy=\"" + std::to_string(o.pts[1]) + "\" r=\"" +
             std::to_string(o.pts[2]) + "\" fill=\"" + colour(o.ink) + "\"/>\n";
      } else {
        s += "<rect x=\"" + std::to_string(o.box.x) + "\" y=\"" + std::to_string(o.box.y) + "\" width=\"" +
             std::to_string(o.box.w) + "\" height=\"" + std::to_string(o.box.h) + "\" fill=\"" + colour(o.ink) +
             "\"/>\n";
      }
    }
    return s + "</svg>\n";
  }
};

static bool overlap(const Box &a, const Box &b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}


static void test_tool_label() {
  CHECK(tool_label(-1) == "-");
  CHECK(tool_label(4) == "T4");
  CHECK(tool_label(12) == "T12");
  CHECK(tool_label(0) == "Probe" && tool_label(9999) == "Probe");
  CHECK(tool_label(8888) == "Laser");
}

static void test_compose_bit_check() {
  View v = with(view(Mode::JOB, 32, -1, 25), [](View &x) {
    x.check = BitCheck::MISMATCH;
    x.listed_label = "1-flute 3.175 mm";
    x.feed_pct = 150;
  });
  Content c = compose(v);
  // After the override, before the rest; red.
  CHECK(c.lines[0].text == "Feed override 150%" && c.lines[1].text == "list: 1-flute 3.175");
  CHECK(c.lines[1].ink == Ink::ACCENT);
  v.check = BitCheck::OK;
  c = compose(v);
  CHECK(c.lines[1].text.empty());
  // A changed check redraws.
  View a = v, b = v;
  b.check = BitCheck::UNLISTED;
  CHECK(Refresher::matters(a, b));
}

static void test_compose() {
  Content c = compose(View{});
  CHECK(c.lines[0].text == "Z1 offline" && c.lines[1].text.empty() && c.hero.empty() && c.band == Band::CALM);
  c = compose(with(View{}, [](View &v) { v.since_clock = 22 * 60 + 1; }));
  CHECK(c.lines[1].text == "since 22:01");
  c = compose(with(view(Mode::SLEEP, -1), [](View &v) { v.since_clock = 23 * 60; }));
  CHECK(c.lines[0].text == "Z1 asleep" && c.lines[1].text == "since 23:00");

  c = compose(view(Mode::IDLE, 4));
  CHECK(c.title == "Idle" && c.hero == "T4" && !c.hero_alert && c.band == Band::CALM);
  CHECK(c.lines[0].text == "Ready" && c.lines[1].text.empty());
  c = compose(with(view(Mode::IDLE, 4), [](View &v) {
    v.done_minutes = 107;
    v.since_clock = 14 * 60 + 32;
  }));
  CHECK(c.lines[1].text == "last job 1h 47" && c.lines[2].text == "ended 14:32");

  // Tool change: red band, the bit to load on red, what comes out.
  c = compose(with(view(Mode::TOOL_CHANGE, 2, 4, 40), [](View &v) { v.since_clock = 14 * 60 + 5; }));
  // A red band, the bit white in a black box.
  CHECK(c.band == Band::ALERT && c.title == "Tool change" && c.hero == "T4" && c.hero_alert &&
        c.hero_box == Ink::INK);
  // The bit to load first, then the one that comes out; the button last. All medium.
  CHECK(c.lines[0].text == "Insert T4" && c.lines[0].size == Size::MEDIUM && c.lines[1].text == "remove T2" &&
        c.lines[1].size == Size::MEDIUM && c.lines[2].text == "press the button" &&
        c.lines[2].size == Size::MEDIUM && c.corner == "since 14:05");
  c = compose(view(Mode::TOOL_CHANGE, 2, 4, 40));
  CHECK(c.corner == "40 min");  // no clock
  c = compose(view(Mode::TOOL_CHANGE, -1, 4));
  CHECK(c.hero == "T4" && c.lines[0].text == "Measuring" && c.corner.empty());
  c = compose(with(view(Mode::TOOL_CHANGE, 2, 4, 40), [](View &v) {
    v.bit = BitType::DRILL;
    v.bit_label = "Drill 1 mm";
  }));
  CHECK(c.lines[0].text == "Drill 1 mm" && c.hero_bit == BitType::DRILL);
  c = compose(with(view(Mode::TOOL_CHANGE, -1, 4), [](View &v) { v.bit_label = "Drill 1 mm"; }));
  CHECK(c.lines[0].text == "Drill 1 mm" && c.lines[1].text == "measuring length");
  c = compose(with(view(Mode::JOB, 3, -1, 25), [](View &v) {
    v.left_minutes = 35;
    v.next_tool = 4;
    v.next_minutes = 15;
    v.finish_clock = 15 * 60 + 10;
    v.bit_label = "Flat 2 mm";
  }));
  CHECK(c.lines[0].text == "35 min left" && c.lines[1].text == "next T4 in 15 min" &&
        c.lines[2].text == "done about 15:10");
  c = compose(with(view(Mode::JOB, 3, -1, 25), [](View &v) {
    v.next_tool = 4;
    v.next_minutes = 0;
    v.bit_label = "Flat 2 mm";
  }));
  CHECK(c.lines[0].text == "next T4 soon" && c.lines[1].text == "Flat 2 mm");
  c = compose(with(view(Mode::JOB, 3, -1, 25), [](View &v) { v.next_tool = 4; }));
  CHECK(c.lines[0].text == "next T4");  // no rate yet
  c = compose(with(view(Mode::ALARM, 3, -1, 25), [](View &v) { v.bit = BitType::FLAT; }));
  CHECK(c.hero == "!" && c.hero_bit == BitType::UNKNOWN);
  c = compose(view(Mode::TOOL_CHANGE, 2, -1));  // wanted not known yet
  CHECK(c.hero == "?" && c.lines[0].text == "Insert the next bit");
  // From the job file: which change of how many, and what comes after it.
  c = compose(with(view(Mode::TOOL_CHANGE, 2, 4, 40), [](View &v) {
    v.bit_label = "Drill 1 mm";
    v.steps = 4;
    v.step = 1;
    v.next_tool = 5;
    v.next_minutes = 15;
  }));
  CHECK(c.title == "Change 2 of 4" && c.lines[0].text == "Drill 1 mm" && c.lines[1].text == "remove T2" &&
        c.lines[2].text == "then T5 in 15 min");
  c = compose(with(view(Mode::TOOL_CHANGE, 2, 4, 40), [](View &v) {
    v.steps = 4;
    v.step = 3;
  }));
  CHECK(c.title == "Change 4 of 4" && c.lines[2].text == "last bit");
  c = compose(with(view(Mode::TOOL_CHANGE, -1, 4, 40), [](View &v) {
    v.steps = 2;
    v.step = 0;
    v.next_tool = 5;
    v.next_minutes = 0;
  }));
  CHECK(c.lines[0].text == "Measuring" && c.lines[2].text == "then T5 soon");
  CHECK(compose(with(view(Mode::TOOL_CHANGE, 2, 4), [](View &v) { v.steps = 1, v.step = 0; })).title ==
        "Tool change");  // one bit: nothing to count
  // A job's last bit: no more changes.
  c = compose(with(view(Mode::JOB, 4, -1, 25), [](View &v) { v.steps = 3; }));
  CHECK(c.lines[0].text == "last bit");
  CHECK(compose(with(view(Mode::JOB, 4, -1, 25), [](View &v) { v.steps = 1; })).lines[0].text.empty());

  // A job: black band, the clock in the corner, what is useful beside the bit.
  c = compose(view(Mode::JOB, -1, -1, 0));
  CHECK(c.band == Band::BUSY && c.title == "Running" && c.hero == "-" && c.corner == "0 min");
  CHECK(c.lines[0].text.empty() && c.progress == -1);
  c = compose(with(view(Mode::JOB, 4, -1, 25), [](View &v) { v.rpm = 12000; }));
  CHECK(c.lines[0].text == "12000 rpm" && c.lines[0].size == Size::MEDIUM);
  c = compose(with(view(Mode::JOB, 4, -1, 65), [](View &v) {
    v.progress = 40;
    v.left_minutes = 35;
    v.finish_clock = 15 * 60 + 10;
    v.rpm = 12000;
  }));
  CHECK(c.corner == "1h 05" && c.progress == 40);
  CHECK(c.lines[0].text == "35 min left" && c.lines[1].text == "done about 15:10" && c.lines[2].text == "12000 rpm");
  c = compose(with(view(Mode::JOB, 4, -1, 65), [](View &v) {
    v.progress = 95;
    v.left_minutes = 0;
  }));
  CHECK(c.lines[0].text == "Almost done" && c.lines[0].size == Size::MEDIUM);
  c = compose(with(view(Mode::JOB, 4, -1, 25), [](View &v) {
    v.feed_pct = 150;
    v.rpm = 12000;
  }));
  CHECK(c.lines[0].text == "Feed override 150%" && c.lines[0].ink == Ink::INK && c.lines[1].text == "12000 rpm");
  c = compose(with(view(Mode::JOB, 4, -1, 25), [](View &v) {
    v.left_minutes = 40;
    v.finish_clock = 15 * 60;
    v.feed_pct = 150;
    v.spindle_pct = 90;
  }));
  CHECK(c.lines[0].text == "40 min left" && c.lines[1].text == "Feed override 150%" &&
        c.lines[2].text == "Spindle override 90%");  // the warnings before the finish time

  c = compose(with(view(Mode::PAUSED, 4, -1, 25), [](View &v) { v.state = State::HOLD; }));
  CHECK(c.band == Band::BUSY && !c.hero_alert && c.title == "Hold" && c.lines[0].text == "Job paused" && c.lines[0].ink == Ink::INK);

  c = compose(with(view(Mode::DONE, 4), [](View &v) {
    v.done_minutes = 47;
    v.since_clock = 14 * 60 + 32;
  }));
  // Red, with how long it took as the big text.
  CHECK(c.band == Band::ALERT && c.title == "Job done" && c.corner == "14:32" && c.hero == "47m" && c.hero_alert &&
        c.hero_box == Ink::ACCENT && c.lines[0].text == "cutting time" && c.lines[1].text == "T4 in the spindle");
  CHECK(compose(with(view(Mode::DONE, 4), [](View &v) { v.done_minutes = 107; })).hero == "1h47");
  CHECK(compose(view(Mode::DONE, 4)).hero == "T4");  // without the length: the bit
  CHECK(compose(with(view(Mode::DONE, 4), [](View &v) { v.stopped = true; })).title == "Job stopped");

  c = compose(view(Mode::ALARM, 4, -1, -1, 1));
  CHECK(c.band == Band::ALERT && c.hero == "!" && c.hero_alert && c.hero_box == Ink::ACCENT &&
        c.lines[0].text == "Stopped by hand");
}

static Status status(const char *text) {
  Status s;
  parse_status(text, s);
  return s;
}

static void test_make_view() {
  Tracker t;
  CHECK(make_view(t, 0).mode == Mode::OFFLINE);
  Announcement a;
  parse_announcement("Makera_Z1_000000,192.168.1.50,2222,0,Idle", a);
  t.on_announcement(0, a);
  t.on_status(10, status("<Idle|T:4,1.423,-1>"));
  View v = make_view(t, 20);
  CHECK(v.mode == Mode::IDLE && v.tool == 4 && v.job_minutes == -1);

  t.on_status(30, status("<Run|T:4,1.423,-1|P:0,58,779>"));  // 12 min 59 s
  v = make_view(t, 40);
  CHECK(v.mode == Mode::JOB && v.job_minutes == 10);
  CHECK(make_view(t, 40, 1).job_minutes == 12);
  CHECK(make_view(t, 40).progress == -1);  // 58 % at the first reading: a short file

  // A long file: progress, and the time left rounded up to the step.
  Tracker l;
  l.on_status(0, status("<Run|T:4,1.4,-1|P:7,1,5>"));
  l.on_status(1, status("<Run|T:4,1.4,-1|P:7,6,605>"));  // 120 s per %, 94 % left = 188 min
  v = make_view(l, 2);
  CHECK(v.progress == 6 && v.left_minutes == 190);
  CHECK(make_view(l, 2, 1).left_minutes == 188);

  // The 2026-11-15 run after the last tool change: 70 s for 7 of 14 lines, so
  // about 70 s left. Rounded up that read "5 min"; less than a step is "Almost done".
  Tracker s;
  s.on_status(0, status("<Run|T:4,1.4,-1|P:0,75,1>"));
  s.set_job_plan(s.job_epoch(), lines_plan(14));
  s.on_status(1, status("<Run|T:4,1.4,4|P:7,83,70>"));
  CHECK(s.job_eta_seconds(1) == 70);
  CHECK(make_view(s, 2).left_minutes == 0);
  CHECK(make_view(s, 2, 1).left_minutes == 2);  // a 1-minute step still rounds up

  // The bit and the next change from the job file: T2 a drill at line 9, T4 at 11.
  ToolInfo drill;
  drill.number = 2;
  drill.type = BitType::DRILL;
  drill.diameter = 1;
  Tracker b;
  b.on_status(0, status("<Run|T:4,1.4,-1|P:0,75,1>"));
  b.set_job_plan(b.job_epoch(), lines_plan(14, {{9, 2}, {11, 4}}, {drill}));
  b.on_status(1, status("<Run|T:4,1.4,-1|P:6,75,600>"));  // 100 s per line, 3 lines to T2
  v = make_view(b, 2);
  CHECK(v.mode == Mode::JOB && v.bit == BitType::UNKNOWN && v.next_tool == 2 && v.next_minutes == 5);
  b.on_status(3, status("<Tool|T:4,1.4,2|P:7,79,700>"));
  v = make_view(b, 4);
  CHECK(v.mode == Mode::TOOL_CHANGE && v.bit == BitType::DRILL && v.bit_label == "Drill 1 mm");
  // Change 1 of 2, and the one after it: line 11, 4 lines at 100 s.
  CHECK(v.steps == 2 && v.step == 0 && v.next_tool == 4 && v.next_minutes == 10);
  CHECK(v.mark_count == 2 && v.marks[0] == 642 && v.marks[1] == 785);
  b.on_status(5, status("<Run|T:2,1.4,2|P:7,79,710>"));
  v = make_view(b, 6);
  CHECK(v.bit == BitType::DRILL && v.next_tool == 4 && v.next_minutes == 10);  // 4 lines at ~101 s, rounded up

  // A bit used twice (T1, T2, T1): which change this is goes by the line the job is on.
  Tracker m;
  m.on_status(0, status("<Run|T:4,1.4,-1|P:0,75,1>"));
  m.set_job_plan(m.job_epoch(), lines_plan(1000, {{2, 1}, {400, 2}, {700, 1}}));
  m.on_status(1, status("<Tool|T:4,1.4,1|P:1,0,0>"));
  v = make_view(m, 2);
  CHECK(v.steps == 3 && v.step == 0 && v.next_tool == 2 && v.next_minutes == -1);  // no rate yet
  CHECK(v.mark_count == 2 && v.marks[0] == 400 && v.marks[1] == 700);  // line 2 is the start: no mark
  m.on_status(3, status("<Tool|T:2,1.4,1|P:695,0,1390>"));
  v = make_view(m, 4);
  CHECK(v.step == 2 && v.next_tool == -1 && compose(v).title == "Change 3 of 3");
  CHECK(compose(v).lines[2].text == "last bit");
  // More changes than the bar can mark: a plain bar.
  std::vector<ToolChangeAt> many;
  for (int i = 0; i < MAX_MARKS + 2; i++) many.push_back({static_cast<uint32_t>(50 + i * 60), i % 2 + 1});
  Tracker x;
  x.on_status(0, status("<Run|T:4,1.4,-1|P:0,75,1>"));
  x.set_job_plan(x.job_epoch(), lines_plan(1000, many));
  x.on_status(1, status("<Run|T:1,1.4,-1|P:100,10,100>"));
  v = make_view(x, 2);
  CHECK(v.steps == MAX_MARKS + 2 && v.mark_count == 0);

  t.on_status(50, status("<Tool|T:4,1.423,2|P:0,60,800>"));
  v = make_view(t, 60);
  CHECK(v.mode == Mode::TOOL_CHANGE && v.tool == 4 && v.wanted == 2);
  t.on_status(70, status("<Tool|T:-1,0,2|P:0,60,800>"));  // measuring the new bit
  v = make_view(t, 80);
  CHECK(v.mode == Mode::TOOL_CHANGE && v.tool == -1 && v.wanted == 2);

  // As in the tool-change run: the Z1 names T2 while still running, then
  // stops; after the button it runs again with -1 while measuring; then T2.
  Tracker r;
  r.on_status(0, status("<Run|T:4,1.423,-1|P:7,58,9>"));
  CHECK(make_view(r, 1).mode == Mode::JOB);
  r.on_status(2, status("<Run|T:4,1.423,2|P:7,58,10>"));
  v = make_view(r, 3);
  CHECK(v.mode == Mode::TOOL_CHANGE && v.wanted == 2 && v.tool == 4);  // before it stops
  r.on_status(4, status("<Tool|T:4,1.423,2|P:7,58,16>"));
  CHECK(make_view(r, 5).wanted == 2 && !Refresher::matters(v, make_view(r, 5)));  // no redraw for it
  r.on_status(6, status("<Run|T:-1,1.423,2|P:7,58,20>"));
  v = make_view(r, 7);
  CHECK(v.mode == Mode::TOOL_CHANGE && v.tool == -1 && v.wanted == 2);  // measuring
  CHECK(compose(v).lines[0].text == "Measuring");
  r.on_status(8, status("<Run|T:2,1.380,2|P:7,58,28>"));
  v = make_view(r, 9);
  CHECK(v.mode == Mode::JOB && v.tool == 2);
  // The wanted field is never reset: a later job with a bit in the spindle is a job.
  r.on_status(10, status("<Idle|T:2,1.380,2>"));
  CHECK(make_view(r, 11).mode == Mode::IDLE);

  // A bit list: T2 listed as a 1 mm drill agrees with the file; T4 listed as a
  // 3.175 mm single flute names T4 when the file doesn't; T7 is not listed.
  {
    Tracker k;
    ListedBit d2;
    d2.number = 2;
    d2.type = BitType::DRILL;
    d2.diameter = 1;
    k.bit_list().add(d2);
    ListedBit s4;
    s4.number = 4;
    s4.type = BitType::SINGLE_FLUTE;
    s4.diameter = 3.175f;
    k.bit_list().add(s4);
    k.on_status(0, status("<Run|T:4,1.4,-1|P:0,75,1>"));
    k.set_job_plan(k.job_epoch(), lines_plan(14, {{9, 2}, {11, 7}}, {drill}));
    v = make_view(k, 1);
    CHECK(v.mode == Mode::JOB && v.bit == BitType::SINGLE_FLUTE && v.bit_label == "1-flute 3.175 mm");
    CHECK(v.check == BitCheck::OK);
    k.on_status(2, status("<Tool|T:4,1.4,2|P:7,79,700>"));
    v = make_view(k, 3);
    CHECK(v.check == BitCheck::OK && compose(v).lines[2].text == "then T7 in 10 min");
    k.on_status(4, status("<Tool|T:2,1.4,7|P:10,79,900>"));
    v = make_view(k, 5);
    CHECK(v.check == BitCheck::UNLISTED && compose(v).lines[1].text == "not in the bit list");
    CHECK(compose(v).lines[1].ink == Ink::ACCENT && compose(v).lines[2].text == "remove T2");
    k.bit_list().set_free_below(10);
    CHECK(make_view(k, 5).check == BitCheck::NONE);
    // The file says T2 is a 1 mm drill; a list saying 2 mm differs.
    d2.diameter = 2;
    k.bit_list().add(d2);
    k.on_status(6, status("<Tool|T:4,1.4,2|P:7,79,700>"));
    v = make_view(k, 7);
    CHECK(v.check == BitCheck::MISMATCH && v.listed_label == "Drill 2 mm");
    const Content c = compose(v);
    CHECK(c.lines[0].text == "Drill 1 mm" && c.lines[1].text == "list: Drill 2" && c.lines[2].text == "remove T4");
  }

  t.on_status(90, status("<Alarm|T:2,1.1,2|P:0,60,800|H:1>"));
  CHECK(make_view(t, 100).mode == Mode::ALARM && make_view(t, 100).halt == 1);

  // Hold, sleep, and what the job reports: rpm and overrides.
  Tracker h;
  h.on_status(0, status("<Hold|T:4,1.4,-1|P:7,10,60|F:0.0,800.0,150.0|S:11980.0,12000.0,90.0,0>"));
  v = make_view(h, 1);
  CHECK(v.mode == Mode::PAUSED && v.rpm == 12000 && v.feed_pct == 150 && v.spindle_pct == 90);
  h.on_status(2, status("<Sleep|T:4,1.4,-1>"));
  CHECK(make_view(h, 3).mode == Mode::SLEEP && make_view(h, 3).rpm == -1);
}

static void test_journal() {
  // A job runs, has a tool change, ends: done, with how long it took and when.
  Tracker t;
  Journal j;
  const int32_t clock = 14 * 3600;  // 14:00:00
  t.on_status(0, status("<Run|T:4,1.4,-1|P:7,1,100>"));
  CHECK(j.observe(t, 0, clock).mode == Mode::JOB);
  t.on_status(1000, status("<Tool|T:4,1.4,2|P:7,30,1500>"));
  View v = j.observe(t, 1000, clock + 25 * 60);
  CHECK(v.mode == Mode::TOOL_CHANGE && v.since_clock == 14 * 60 + 25);
  v = j.observe(t, 61000, clock + 26 * 60);  // still waiting: the start time stays
  CHECK(v.since_clock == 14 * 60 + 25);
  t.on_status(62000, status("<Run|T:2,1.4,2|P:7,40,1530>"));
  CHECK(j.observe(t, 62000, clock + 27 * 60).mode == Mode::JOB);
  t.on_status(63000, status("<Run|T:2,1.4,2|P:7,99,2830>"));
  j.observe(t, 63000, clock + 48 * 60);
  t.on_status(64000, status("<Idle|T:2,1.4,2>"));
  v = j.observe(t, 64000, clock + 49 * 60);
  CHECK(v.mode == Mode::DONE && v.done_minutes == 47 && v.since_clock == 14 * 60 + 49 && !v.stopped);
  CHECK(compose(v).title == "Job done");
  // Done stays until the next job: hours on, and through the Z1 going to sleep.
  CHECK(j.observe(t, 64000 + 3600000, clock + 2 * 3600).mode == Mode::DONE);
  CHECK(j.take_changed() && !j.take_changed());  // the job ended: save it, once
  t.on_status(64000 + 2 * 3600000u, status("<Sleep|T:2,1.4,-1>"));
  v = j.observe(t, 64000 + 2 * 3600000u, clock + 3 * 3600);
  CHECK(v.mode == Mode::DONE && v.done_minutes == 47 && v.since_clock == 14 * 60 + 49);  // when it ended
  t.on_status(64000 + 13 * 3600000u, status("<Idle|T:2,1.4,-1>"));
  v = j.observe(t, 64000 + 13 * 3600000u, -1);
  CHECK(v.mode == Mode::DONE && v.since_clock == 14 * 60 + 49);
  CHECK(j.observe(t, 64000 + 25 * 3600000u, -1).since_clock == -1);  // a day on: no clock time
  // A restart of the ESP: the record brings it back, without the clock time.
  const DoneRecord rec = j.record();
  CHECK(rec.valid == 1 && rec.minutes == 47 && rec.stopped == 0);
  Journal jr;
  jr.restore(rec, 0);
  v = jr.observe(t, 100, -1);
  CHECK(v.mode == Mode::DONE && v.done_minutes == 47 && v.since_clock == -1);
  // The next job ends it, and that is saved too.
  CHECK(!jr.take_changed());
  t.on_status(200, status("<Run|T:2,1.4,-1|P:7,1,5>"));
  CHECK(jr.observe(t, 200, -1).mode == Mode::JOB && jr.take_changed() && jr.record().valid == 0);
  Journal jn;
  jn.restore(DoneRecord{}, 0);  // nothing saved: nothing to show
  t.on_status(300, status("<Idle|T:2,1.4,-1>"));
  CHECK(jn.observe(t, 300, -1).mode == Mode::IDLE);
  // With a limit, done turns into idle with the last job after it.
  Journal jt(3600000);
  Tracker tt;
  tt.on_status(0, status("<Run|T:4,1.4,-1|P:7,1,600>"));
  jt.observe(tt, 0, -1);
  tt.on_status(1, status("<Idle|T:4,1.4,-1>"));
  CHECK(jt.observe(tt, 1, -1).mode == Mode::DONE);
  v = jt.observe(tt, 1 + 3600000, -1);
  CHECK(v.mode == Mode::IDLE && v.done_minutes == 10);

  // The time of day the job should end, rounded up to the step.
  Tracker l;
  Journal jl;
  l.on_status(0, status("<Run|T:4,1.4,-1|P:7,1,5>"));
  jl.observe(l, 0, clock);
  l.on_status(1, status("<Run|T:4,1.4,-1|P:7,6,605>"));  // 188 min left -> 190
  v = jl.observe(l, 1, clock + 3 * 60);
  CHECK(v.left_minutes == 190 && v.finish_clock == (14 * 60 + 3 + 190 + 4) / 5 * 5);
  CHECK(jl.observe(l, 2, -1).finish_clock == -1);  // no clock, no finish time

  // An alarm ends the job: "stopped", and the next job starts clean.
  Tracker a;
  Journal ja;
  a.on_status(0, status("<Run|T:4,1.4,-1|P:7,10,60>"));
  ja.observe(a, 0, -1);
  a.on_status(1, status("<Alarm|T:4,1.4,-1|P:7,10,61|H:11>"));
  CHECK(ja.observe(a, 1, -1).mode == Mode::ALARM);
  a.on_status(2, status("<Idle|T:4,1.4,-1>"));
  v = ja.observe(a, 2, -1);
  CHECK(v.mode == Mode::DONE && v.stopped && v.since_clock == -1);
  a.on_status(3, status("<Run|T:4,1.4,-1|P:7,10,6>"));
  ja.observe(a, 3, -1);
  a.on_status(4, status("<Idle|T:4,1.4,-1>"));
  CHECK(!ja.observe(a, 4, -1).stopped);

  // The Z1 going away is not the end of the job.
  Tracker o;
  Journal jo;
  o.on_status(0, status("<Run|T:4,1.4,-1|P:7,10,60>"));
  jo.observe(o, 0, -1);
  for (int i = 0; i < 3; i++) o.on_poll_failed(1000);
  v = jo.observe(o, 600000, 22 * 3600 + 60);
  CHECK(v.mode == Mode::OFFLINE && v.since_clock == 22 * 60 + 1);  // and since when
  o.on_status(600001, status("<Run|T:4,1.4,-1|P:7,12,70>"));
  CHECK(jo.observe(o, 600001, 22 * 3600 + 120).mode == Mode::JOB);  // back, still the same job
}

static void test_refresher() {
  Refresher r(1500, 300000);
  const View idle = view(Mode::IDLE, 4);
  CHECK(!r.due(idle, 0));  // the first view settles like any change
  CHECK(r.due(idle, 1500));
  r.drawn(idle, 1500);
  CHECK(!r.due(idle, 1600));

  // A tool change is drawn once it has held for the settle time.
  const View change = view(Mode::TOOL_CHANGE, 4, 2);
  CHECK(!r.due(change, 1000));
  CHECK(!r.due(change, 2000));
  CHECK(r.due(change, 2500));
  r.drawn(change, 2500);

  // A flicker through another state and back is not drawn.
  CHECK(!r.due(view(Mode::JOB, 4, -1, 0), 3000));
  CHECK(!r.due(change, 3500));
  CHECK(!r.due(view(Mode::JOB, 4, -1, 0), 4000));
  CHECK(!r.due(view(Mode::JOB, 4, -1, 0), 5400));  // settle restarts after the flicker
  CHECK(r.due(view(Mode::JOB, 4, -1, 0), 5500));
  r.drawn(view(Mode::JOB, 4, -1, 0), 5500);

  // The job clock only waits for the calm interval.
  CHECK(!r.due(view(Mode::JOB, 4, -1, 5), 10000));
  CHECK(!r.due(view(Mode::JOB, 4, -1, 5), 300000));
  CHECK(r.due(view(Mode::JOB, 4, -1, 5), 305500));

  // At boot, offline waits for the network; the machine's state does not.
  Refresher b(1500, 300000, 20000);
  CHECK(!b.due(View{}, 0));
  CHECK(!b.due(View{}, 19999));
  CHECK(b.due(View{}, 20000));  // after the boot wait (settled long ago)
  Refresher b2(1500, 300000, 20000);
  CHECK(!b2.due(View{}, 4000));
  CHECK(!b2.due(view(Mode::IDLE, -1), 4100));  // the Z1's first status, no tool yet
  CHECK(!b2.due(idle, 4700));                  // the tool a moment later
  CHECK(b2.due(idle, 6200));                   // one draw, with the tool

  // millis() wrapping round does not stall it.
  Refresher w(1500, 300000);
  w.drawn(idle, 0xFFFFF000u);
  CHECK(!w.due(change, 0xFFFFFF00u));
  CHECK(w.due(change, 0x00000800u));
}

// Every state on one screen: nothing off the edge, no text on top of other
// text, and the important words are there in full.
static void test_layout(const Preset &p, const char *svg_dir) {
  for (const auto &[name, v] : states()) {
    Canvas c{p, {}};
    const Content k = compose(v);
    draw(c, k);
    const auto texts = c.texts();
    bool ok = true;
    for (const auto &o : c.ops) {
      if (!c.on_screen(o.box)) {
        std::printf("  %s %s: '%c' %s at %d,%d %dx%d is off the %dx%d screen\n", p.name.c_str(), name.c_str(),
                    o.kind, o.text.c_str(), o.box.x, o.box.y, o.box.w, o.box.h, p.w, p.h);
        ok = false;
      }
    }
    for (size_t i = 0; i < texts.size(); i++)
      for (size_t j = i + 1; j < texts.size(); j++)
        if (overlap(texts[i]->box, texts[j]->box)) {
          std::printf("  %s %s: '%s' overlaps '%s'\n", p.name.c_str(), name.c_str(), texts[i]->text.c_str(),
                      texts[j]->text.c_str());
          ok = false;
        }
    for (const auto &o : c.ops) {
      if (o.kind != 'p' && o.kind != 'c') continue;
      for (const auto *t : texts)
        if (overlap(o.box, t->box)) {
          std::printf("  %s %s: the pictogram overlaps '%s'\n", p.name.c_str(), name.c_str(), t->text.c_str());
          ok = false;
        }
    }
    CHECK(ok);
    // Red only where it is worth a full refresh: an alarm, a finished job, a
    // tool change, a bit that is not what the bit list says.
    bool red = false;
    for (const auto &o : c.ops) red = red || o.ink == Ink::ACCENT;
    const bool critical = v.mode == Mode::ALARM || v.mode == Mode::DONE || v.mode == Mode::TOOL_CHANGE ||
                          v.check == BitCheck::MISMATCH || v.check == BitCheck::UNLISTED;
    if (red != critical) std::printf("  %s %s: red %s\n", p.name.c_str(), name.c_str(), red ? "where it should not be" : "missing");
    CHECK(red == critical);
    if (!k.hero.empty()) {
      const auto *hero = c.find(k.hero);
      CHECK(hero != nullptr);
      if (hero && k.hero.size() <= 3) CHECK(hero->size == Size::BIG);  // "T12" fits big everywhere
    }
    for (const std::string &want : {k.title, k.lines[0].text}) {
      if (!want.empty() && c.find(want) == nullptr) {
        std::printf("  %s %s: '%s' is not shown in full\n", p.name.c_str(), name.c_str(), want.c_str());
        ok = false;
      }
    }
    CHECK(ok);
    if (svg_dir) {
      std::ofstream(std::string(svg_dir) + "/" + p.name + "-" + name + ".svg") << c.svg();
    }
  }
}

int main(int argc, char **argv) {
  std::vector<Preset> presets;
  const char *svg_dir = nullptr;
  for (int i = 1; i < argc; i++) {
    if (std::string(argv[i]) == "--svg" && i + 1 < argc) {
      svg_dir = argv[++i];
    } else if (i + 5 < argc) {
      presets.push_back({argv[i], std::atoi(argv[i + 1]), std::atoi(argv[i + 2]), std::atoi(argv[i + 3]),
                         std::atoi(argv[i + 4]), std::atoi(argv[i + 5])});
      i += 5;
    }
  }
  if (presets.empty()) presets.push_back({"weact-2.9in-3c", 296, 128, 14, 20, 64});
  // Only the 2.9" ships as a preset, but the layout should hold at other common
  // e-paper sizes too: 2.13", 1.54" (square) and 4.2".
  presets.push_back({"other-250x122", 250, 122, 12, 18, 60});
  presets.push_back({"other-200x200", 200, 200, 14, 20, 64});
  presets.push_back({"other-400x300", 400, 300, 20, 28, 110});

  test_tool_label();
  test_compose();
  test_compose_bit_check();
  test_make_view();
  test_journal();
  test_refresher();
  for (const auto &p : presets) test_layout(p, svg_dir);
  std::printf("%zu screen size(s)\n", presets.size());
  DONE("z1_screen");
}
