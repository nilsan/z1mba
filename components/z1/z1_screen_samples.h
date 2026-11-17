#pragma once
// Every screen z1mba draws, as sample Views: the layout test draws each one at
// every screen size, and z1mba-screens.yaml shows them one after another on
// the real display.
#include <string>
#include <utility>
#include <vector>

#include "z1_screen.h"

namespace z1lib {
namespace samples {

inline View view(Mode m, int tool, int wanted = -1, int minutes = -1, int halt = 0) {
  View v;
  v.mode = m;
  v.state = m == Mode::TOOL_CHANGE ? State::TOOL
            : m == Mode::JOB         ? State::RUN
            : m == Mode::SLEEP       ? State::SLEEP
                                     : State::IDLE;
  v.tool = tool;
  v.wanted = wanted;
  v.job_minutes = minutes;
  v.halt = halt;
  return v;
}

template<class F> View with(View v, F f) {
  f(v);
  return v;
}

inline const std::vector<std::pair<std::string, View>> &states() {
  // Built one by one: a single initializer list of them all needs more stack
  // than an ESP32 loop task has.
  static const std::vector<std::pair<std::string, View>> s = [] {
    std::vector<std::pair<std::string, View>> all;
    all.reserve(40);
    const auto add = [&all](const char *name, const View &v) { all.emplace_back(name, v); };
    add("offline", View{});
    add("asleep", view(Mode::SLEEP, -1));
    add("idle", view(Mode::IDLE, 4));
    add("idle-after-job", with(view(Mode::IDLE, 4),
                              [](View &v) {
                                v.done_minutes = 107;
                                v.since_clock = 14 * 60 + 32;
                              }));
    add("offline-since", with(View{}, [](View &v) { v.since_clock = 22 * 60 + 1; }));
    add("job", with(view(Mode::JOB, 4, -1, 25), [](View &v) { v.rpm = 12000; }));
    add("job-progress", with(view(Mode::JOB, 4, -1, 25),
                            [](View &v) {
                              v.progress = 40;
                              v.left_minutes = 35;
                              v.finish_clock = 15 * 60 + 10;
                              v.rpm = 12000;
                            }));
    add("job-override", with(view(Mode::JOB, 4, -1, 95),
                            [](View &v) {
                              v.progress = 70;
                              v.left_minutes = 40;
                              v.finish_clock = 15 * 60 + 10;
                              v.feed_pct = 150;
                              v.spindle_pct = 90;
                            }));
    add("paused", with(view(Mode::PAUSED, 4, -1, 25), [](View &v) { v.state = State::HOLD; }));
    add("tool-change", with(view(Mode::TOOL_CHANGE, 2, 4, 40), [](View &v) { v.since_clock = 14 * 60 + 21; }));
    add("tool-change-measuring", view(Mode::TOOL_CHANGE, -1, 12, 40));
    add("probe", view(Mode::TOOL_CHANGE, 4, 9999, 5));
    add("done", with(view(Mode::DONE, 4),
                    [](View &v) {
                      v.done_minutes = 107;
                      v.since_clock = 14 * 60 + 32;
                    }));
    add("alarm", view(Mode::ALARM, 4, -1, 10, 14));
    add("job-bit", with(view(Mode::JOB, 3, -1, 25),
                       [](View &v) {
                         v.bit = BitType::FLAT;
                         v.bit_label = "Flat 2 mm";
                         v.progress = 40;
                         v.left_minutes = 35;
                         v.finish_clock = 15 * 60 + 10;
                         v.next_tool = 12;
                         v.next_minutes = 15;
                       }));
    add("job-next-soon", with(view(Mode::JOB, 1, -1, 25),
                             [](View &v) {
                               v.bit = BitType::VBIT;
                               v.bit_label = "V 30\u00b0 0.3 mm";
                               v.progress = 60;
                               v.left_minutes = 20;
                               v.next_tool = 2;
                               v.next_minutes = 0;
                             }));
    add("job-steps", with(view(Mode::JOB, 3, -1, 25),
                         [](View &v) {
                           v.bit = BitType::FLAT;
                           v.bit_label = "Flat 2 mm";
                           v.progress = 40;
                           v.left_minutes = 35;
                           v.finish_clock = 15 * 60 + 10;
                           v.next_tool = 5;
                           v.next_minutes = 15;
                           v.steps = 4;
                           v.marks = {150, 480, 560};
                           v.mark_count = 3;
                         }));
    add("job-last-bit", with(view(Mode::JOB, 5, -1, 55),
                            [](View &v) {
                              v.bit = BitType::CHAMFER;
                              v.bit_label = "Chamfer 90\u00b0";
                              v.progress = 85;
                              v.left_minutes = 10;
                              v.finish_clock = 15 * 60 + 10;
                              v.steps = 4;
                              v.marks = {150, 480, 560};
                              v.mark_count = 3;
                            }));
    add("tool-change-steps", with(view(Mode::TOOL_CHANGE, 3, 2, 40),
                                 [](View &v) {
                                   v.bit = BitType::DRILL;
                                   v.bit_label = "Drill 1 mm";
                                   v.since_clock = 14 * 60 + 21;
                                   v.steps = 4;
                                   v.step = 1;
                                   v.next_tool = 5;
                                   v.next_minutes = 10;
                                 }));
    add("tool-change-bit", with(view(Mode::TOOL_CHANGE, 1, 2, 40),
                               [](View &v) {
                                 v.bit = BitType::DRILL;
                                 v.bit_label = "Drill 1 mm";
                                 v.since_clock = 14 * 60 + 21;
                               }));
    add("tool-change-t12", with(view(Mode::TOOL_CHANGE, 3, 12, 40),
                               [](View &v) {
                                 v.bit = BitType::BALL;
                                 v.bit_label = "Ball 3.175 mm";
                               }));
    add("measuring-bit", with(view(Mode::TOOL_CHANGE, -1, 5, 40),
                             [](View &v) {
                               v.bit = BitType::CHAMFER;
                               v.bit_label = "Chamfer 90\u00b0";
                             }));
    add("job-bull", with(view(Mode::JOB, 6, -1, 5), [](View &v) { v.bit = BitType::BULL; }));
    add("job-corn", with(view(Mode::JOB, 7, -1, 5), [](View &v) { v.bit = BitType::CORN; }));
    add("probe-bit", with(view(Mode::TOOL_CHANGE, 4, 0, 5), [](View &v) { v.bit = BitType::PROBE; }));
    add("laser", with(view(Mode::JOB, 8888, -1, 5), [](View &v) { v.bit = BitType::LASER; }));
    add("tool-change-single", with(view(Mode::TOOL_CHANGE, 3, 4, 20),
                                  [](View &v) {
                                    v.bit = BitType::SINGLE_FLUTE;
                                    v.bit_label = "1-flute 3.175 mm";
                                  }));
    add("tool-change-thread", with(view(Mode::TOOL_CHANGE, 5, 6, 20),
                                  [](View &v) {
                                    v.bit = BitType::THREAD;
                                    v.bit_label = "Thread 2.4 mm";
                                  }));
    add("tool-change-corn", with(view(Mode::TOOL_CHANGE, 1, 2, 20),
                                [](View &v) {
                                  v.bit = BitType::CORN;
                                  v.bit_label = "Corn 2 mm";
                                }));
    add("tool-change-mismatch", with(view(Mode::TOOL_CHANGE, 22, 32, 20),
                                    [](View &v) {
                                      v.bit = BitType::CORN;
                                      v.bit_label = "Corn 2 mm";
                                      v.check = BitCheck::MISMATCH;
                                      v.listed_label = "1-flute 3.175 mm";
                                      v.since_clock = 14 * 60 + 21;
                                    }));
    add("tool-change-unlisted", with(view(Mode::TOOL_CHANGE, 22, 64, 20),
                                    [](View &v) { v.check = BitCheck::UNLISTED; }));
    add("measuring-mismatch", with(view(Mode::TOOL_CHANGE, -1, 32, 20),
                                  [](View &v) {
                                    v.bit = BitType::CORN;
                                    v.bit_label = "Corn 2 mm";
                                    v.check = BitCheck::MISMATCH;
                                    v.listed_label = "1-flute 3.175 mm";
                                  }));
    add("job-mismatch", with(view(Mode::JOB, 32, -1, 25),
                            [](View &v) {
                              v.bit = BitType::CORN;
                              v.bit_label = "Corn 2 mm";
                              v.check = BitCheck::MISMATCH;
                              v.listed_label = "1-flute 3.175 mm";
                              v.progress = 40;
                              v.left_minutes = 35;
                              v.finish_clock = 15 * 60 + 10;
                            }));
    return all;
  }();
  return s;
}

}  // namespace samples
}  // namespace z1lib
