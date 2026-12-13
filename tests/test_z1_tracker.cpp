// Native tests for z1_tracker.h, including a replay of the real Studio session
// (tests/fixtures/studio-session.txt, made with tools/make_fixture.py).
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "../components/z1/z1_tracker.h"
#include "check.h"

using namespace z1lib;

static JobPlan lines_plan(uint32_t lines, std::vector<ToolChangeAt> changes = {}, std::vector<ToolInfo> tools = {}) {
  JobPlan p;
  p.lines = lines;
  p.changes = std::move(changes);
  p.tools = std::move(tools);
  return p;
}

static Announcement ann(const char *state) {
  Announcement a;
  parse_announcement(std::string("Makera_Z1_000000,192.168.1.50,2222,0,") + state, a);
  return a;
}
static Status status(const char *text) {
  Status s;
  parse_status(text, s);
  return s;
}

static void test_no_target_no_poll() {
  Tracker t;
  CHECK(!t.should_poll(0));
  CHECK(!t.online(0));
  CHECK(t.state(0) == State::UNKNOWN);
  CHECK(t.pending_tool(0) == -1);
}

static void test_discovery_and_schedule() {
  Tracker t;
  t.on_announcement(1000, ann("Idle"));
  CHECK(t.ip() == "192.168.1.50" && t.port() == 2222);
  CHECK(t.should_poll(1000));  // first poll right away
  t.poll_started(1000);
  t.on_status(1020, status("<Idle|T:4,1.423,-1>"));
  CHECK(!t.should_poll(1500));
  CHECK(t.interval(1500) == 10000);
  t.on_announcement(2000, ann("Idle"));  // same state: no extra poll
  CHECK(!t.should_poll(2000));
  t.on_announcement(3000, ann("Run"));  // change: poll now
  CHECK(t.state(3000) == State::RUN);
  CHECK(t.should_poll(3000));
  t.poll_started(3000);
  t.on_status(3020, status("<Run|T:4,1.423,-1|P:0,58,2>"));
  CHECK(t.job_active(3020) && t.interval(3020) == 2000);
  CHECK(!t.should_poll(4000) && t.should_poll(5000));
}

static void test_name_filter_and_fixed_ip() {
  Tracker t;
  t.set_name_filter("Makera_Z1_999999");
  CHECK(!t.on_announcement(0, ann("Idle")));
  CHECK(!t.has_target());
  Tracker f;
  f.set_target("192.168.1.99", 2222);
  CHECK(!f.on_announcement(0, ann("Idle")));  // another machine
  CHECK(f.ip() == "192.168.1.99");
  // With the machine's name, a fixed address follows the machine to a new lease.
  Tracker n;
  n.set_target("192.168.1.99", 2222);
  n.set_name_filter("Makera_Z1_000000");
  CHECK(n.on_announcement(0, ann("Tool")));
  CHECK(n.ip() == "192.168.1.50");
}

static void test_offline_backoff() {
  Tracker t;
  t.set_target("192.168.1.50", 2222);
  t.poll_started(0);
  for (int i = 0; i < 3; i++) t.on_poll_failed(0);
  CHECK(!t.online(0));
  CHECK(t.interval(0) == 30000);
  t.on_status(100, status("<Idle|T:4,1,-1>"));
  CHECK(t.online(100));
}

static void test_announcements_alone_keep_online() {
  Tracker t;
  t.on_announcement(0, ann("Idle"));
  t.poll_started(0);
  for (int i = 0; i < 5; i++) t.on_poll_failed(0);
  CHECK(t.online(1000));  // still announcing
  CHECK(t.state(1000) == State::IDLE);
  CHECK(!t.online(6000));  // announcements stopped 6 s ago
}

static void test_pending_tool_rules() {
  Tracker t;
  t.on_announcement(0, ann("Run"));
  t.on_status(10, status("<Run|T:4,1.423,-1|P:7,75,5>"));
  CHECK(t.pending_tool(10) == -1);  // nothing asked yet
  t.on_status(20, status("<Run|T:4,1.423,2|P:7,79,9>"));
  CHECK(t.pending_tool(20) == 2);  // M6 on its way, before Tool
  CHECK(t.interval(20) == 1000);
  t.on_status(30, status("<Run|T:-1,1.423,2|P:7,79,20>"));
  CHECK(t.pending_tool(30) == -1);  // measuring
  t.on_status(40, status("<Run|T:2,1.380,2|P:7,79,28>"));
  CHECK(t.pending_tool(40) == -1);  // done; wanted stays 2 but equals active
}

static void test_newer_source_wins() {
  Tracker t;
  t.on_announcement(0, ann("Run"));
  t.on_status(100, status("<Run|T:4,1,2|P:1,1,1>"));
  t.on_announcement(500, ann("Tool"));  // UDP is newer than the last poll
  CHECK(t.state(500) == State::TOOL && t.tool_change(500));
  t.on_status(520, status("<Tool|T:4,1,2|P:1,1,1>"));
  CHECK(t.state(520) == State::TOOL);
  t.on_status(4000, status("<Run|T:-1,1,2|P:1,1,1>"));  // poll newer than UDP
  CHECK(t.state(4000) == State::RUN);
}

static void test_progress_and_eta() {
  // A short file: the first reading is already high, so no progress or ETA.
  Tracker s;
  s.on_status(0, status("<Run|T:4,1.4,-1|P:7,79,9>"));
  CHECK(s.job_progress(0) == -1 && s.job_eta_seconds(0) == -1);
  s.on_status(1000, status("<Run|T:4,1.4,-1|P:7,95,300>"));
  CHECK(s.job_progress(1000) == -1);

  // A long file: starts low, the rate is measured from the first reading.
  Tracker t;
  t.on_status(0, status("<Run|T:4,1.4,-1|P:7,1,5>"));
  CHECK(t.job_progress(0) == 1);
  CHECK(t.job_eta_seconds(0) == -1);  // not enough to go on yet
  t.on_status(1000, status("<Run|T:4,1.4,-1|P:7,6,605>"));  // 5 % in 600 s
  CHECK(t.job_progress(1000) == 6);
  CHECK(t.job_eta_seconds(1000) == 94 * 600 / 5);  // 94 % left at 120 s per %
  t.on_status(2000, status("<Run|T:4,1.4,-1|P:7,100,9000>"));
  CHECK(t.job_eta_seconds(2000) == 0);

  // The job ends; the next one starts over.
  t.on_status(3000, status("<Idle|T:4,1.4,-1>"));
  CHECK(t.job_progress(3000) == -1);
  t.on_status(4000, status("<Run|T:4,1.4,-1|P:7,80,3>"));
  CHECK(t.job_progress(4000) == -1);  // and this one is short
}

// The 2026-11-15 tool-change run (docs/Z1-PROTOCOL.md, "Job file"), 14 lines.
static void test_progress_by_lines() {
  Tracker t;
  t.set_target("192.168.1.50", 2222);
  t.on_status(0, status("<Idle|T:4,1.377,-1>"));
  CHECK(!t.job_plan_wanted(0));
  const uint32_t e0 = t.job_epoch();
  t.on_status(1000, status("<Run|T:4,1.377,-1|P:0,75,1>"));
  CHECK(t.job_epoch() == e0 + 1 && t.job_plan_wanted(1000));
  CHECK(t.job_progress(1000) == -1);  // no count yet, and 75 % at the start means a short file
  t.set_job_plan(e0, lines_plan(14));            // a stale answer, for the epoch before
  CHECK(t.job_lines() == 0);
  t.set_job_plan(t.job_epoch(), lines_plan(14));
  CHECK(t.job_lines() == 14 && !t.job_plan_wanted(1000));
  CHECK(t.job_progress(1000) == 0 && t.job_eta_seconds(1000) == -1);
  t.on_status(2000, status("<Idle|T:4,1.377,-1|P:7,75,5>"));
  CHECK(t.job_progress(2000) == 50 && t.job_line(2000) == 7);
  CHECK(t.job_eta_seconds(2000) == -1);  // only 5 s in
  t.on_status(3000, status("<Tool|T:4,1.377,2|P:7,79,40>"));
  CHECK(t.job_epoch() == e0 + 1);  // the same job
  CHECK(t.job_eta_seconds(3000) == 40);  // 40 s for 7 lines, 7 to go
  t.on_status(4000, status("<Idle|T:4,1.385,4|P:14,100,91>"));
  CHECK(t.job_progress(4000) == 99 && t.job_eta_seconds(4000) == 0);  // held below 100 while loaded
  // The canned fallback reply changes nothing.
  t.on_status(4500, status("<Idle|T:4,1.385,4|P:1234,50,1200>"));
  CHECK(t.job_line(4500) == 14 && t.job_seconds(4500) == 91 && t.job_lines() == 14);
  t.on_status(5000, status("<Idle|T:4,1.385,4>"));  // the job is over
  CHECK(t.job_lines() == 0 && t.job_progress(5000) == -1);
  t.on_status(6000, status("<Run|T:4,1.385,-1|P:0,10,1>"));
  CHECK(t.job_epoch() == e0 + 2 && t.job_plan_wanted(6000));
  CHECK(t.job_progress(6000) == 10);  // the percentage until the count is in
}

// Bits and the next change: the 14-line file, T2 at line 9 and T4 at line 11.
static void test_next_change_and_names() {
  ToolInfo t2;
  t2.number = 2;
  t2.type = BitType::DRILL;
  t2.diameter = 1;
  t2.name = "3.175*1*10mm Drill";
  Tracker t;
  t.set_target("192.168.1.50", 2222);
  t.on_status(0, status("<Run|T:4,1.377,-1|P:0,75,1>"));
  CHECK(t.next_change(0).tool == -1);  // no plan yet
  t.set_job_plan(t.job_epoch(), lines_plan(14, {{9, 2}, {11, 4}}, {t2}));
  CHECK(t.next_change(0).tool == 2 && t.next_change(0).seconds == -1);  // line 0: no rate yet
  t.on_status(1000, status("<Run|T:4,1.377,-1|P:6,75,40>"));
  CHECK(t.next_change(1000).tool == 2 && t.next_change(1000).seconds == 40 * 3 / 6);
  CHECK(t.tool_info(2) && t.tool_info(2)->type == BitType::DRILL && !t.tool_info(4) && !t.tool_info(-1));
  // After the change T2 is in, the line still 7: the next is T4.
  t.on_status(2000, status("<Run|T:2,1.388,2|P:7,79,60>"));
  CHECK(t.next_change(2000).tool == 4 && t.next_change(2000).seconds == 60 * 4 / 7);
  t.on_status(3000, status("<Run|T:4,1.385,4|P:14,100,91>"));
  CHECK(t.next_change(3000).tool == -1);  // none left
  t.on_status(4000, status("<Idle|T:4,1.385,4>"));
  CHECK(t.job_plan().tools.empty() && !t.tool_info(2));  // forgotten with the job
}

static void test_job_epoch_after_offline() {
  Tracker t;
  t.set_target("192.168.1.50", 2222);
  t.on_status(0, status("<Run|T:4,1.377,-1|P:100,5,60>"));
  const uint32_t e = t.job_epoch();
  t.set_job_plan(e, lines_plan(1000));
  for (int i = 0; i < 3; i++) t.on_poll_failed(1000);
  CHECK(!t.online(70000));
  t.on_status(80000, status("<Run|T:4,1.377,-1|P:200,10,120>"));
  CHECK(t.job_epoch() == e + 1 && t.job_lines() == 0);  // ask again which file plays
}

static void test_wraparound() {
  Tracker t;
  const uint32_t near_wrap = 0xFFFFFF00u;
  t.on_announcement(near_wrap, ann("Idle"));
  t.poll_started(near_wrap);
  t.on_status(near_wrap + 10, status("<Idle|T:4,1,-1>"));
  CHECK(!t.should_poll(near_wrap + 5000));
  CHECK(t.should_poll(near_wrap + 10000));  // wrapped past zero
}

// Replay the real session: every change in the UDP state must ask for a poll,
// the tracker must report both tool changes, and the wanted tool must show up
// before the machine stops.
static void test_replay_studio_session(const char *path) {
  std::ifstream in(path);
  CHECK(in.good());
  Tracker t;
  std::string line;
  int udp_changes = 0, poll_asked = 0, tool_events = 0, lines = 0;
  bool saw_pending_2 = false, saw_pending_4 = false;
  State last = State::UNKNOWN;
  while (std::getline(in, line)) {
    std::istringstream ls(line);
    uint32_t ms;
    char kind;
    ls >> ms >> kind;
    std::string text;
    std::getline(ls, text);
    if (!text.empty() && text[0] == ' ') text.erase(0, 1);
    lines++;
    if (kind == 'U') {
      Announcement a;
      CHECK(parse_announcement(text, a));
      const bool changed = a.state != last;
      t.on_announcement(ms, a);
      if (changed) {
        udp_changes++;
        if (t.should_poll(ms)) poll_asked++;
        t.poll_started(ms);
      }
      if (a.state == State::TOOL) {
        tool_events++;
        CHECK(t.tool_change(ms));
      }
      last = a.state;
    } else if (kind == 'S') {
      Status s;
      CHECK(parse_status(text, s));
      t.on_status(ms, s);
      if (t.pending_tool(ms) == 2) saw_pending_2 = true;
      if (t.pending_tool(ms) == 4) saw_pending_4 = true;
      CHECK(t.pending_tool(ms) == -1 || s.tool >= 0);
    } else if (kind == 'F') {
      t.on_poll_failed(ms);
    }
  }
  CHECK(lines > 100);
  CHECK(udp_changes == poll_asked);
  CHECK(tool_events == 2);
  CHECK(saw_pending_2 && saw_pending_4);
}

int main(int argc, char **argv) {
  test_no_target_no_poll();
  test_discovery_and_schedule();
  test_name_filter_and_fixed_ip();
  test_offline_backoff();
  test_announcements_alone_keep_online();
  test_pending_tool_rules();
  test_newer_source_wins();
  test_progress_and_eta();
  test_progress_by_lines();
  test_next_change_and_names();
  test_job_epoch_after_offline();
  test_wraparound();
  test_replay_studio_session(argc > 1 ? argv[1] : "tests/fixtures/studio-session.txt");
  DONE("z1_tracker");
}
