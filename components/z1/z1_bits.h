#pragma once
// A bit list: your own fixed tool numbers ("T32 is always the 3.175 mm single
// flute"), and the check of a job's tool table against it. With a list, z1mba
// warns when the CAM's T-number names another bit than the list says (a typo
// when typing the number), and names a bit from the list when the job file has
// no tool table. Optional: without a list nothing is checked.
// Plain C++, tested natively in tests/test_z1_bits.cpp.
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "z1_job.h"

namespace z1lib {

struct ListedBit {
  int number = -1;
  BitType type = BitType::UNKNOWN;
  float diameter = 0;  // mm; 0 when not given (V-bits, chamfers)
  float angle = 0;     // degrees, included
  float tip = 0;       // mm
  std::string name;

  ToolInfo as_tool() const {
    ToolInfo t;
    t.number = number;
    t.type = type;
    t.diameter = diameter > 0 ? diameter : NAN;
    t.angle = angle > 0 ? angle : NAN;
    t.tip = tip > 0 ? tip : NAN;
    t.name = name;
    return t;
  }
};

enum class BitCheck : uint8_t {
  NONE,      // nothing to check: no list, no tool, a probe, or a free number
  OK,        // listed, and the job file agrees (or doesn't say)
  UNLISTED,  // not in the list
  MISMATCH,  // the job file names another bit than the list
};

class BitList {
 public:
  void add(ListedBit b) {
    for (auto &x : bits_)
      if (x.number == b.number) {
        x = std::move(b);
        return;
      }
    bits_.push_back(std::move(b));
  }
  // Numbers below this are for one-off bits: not warned about when unlisted.
  void set_free_below(int n) { free_below_ = n; }
  bool empty() const { return bits_.empty(); }
  size_t size() const { return bits_.size(); }

  const ListedBit *find(int number) const {
    for (const auto &b : bits_)
      if (b.number == number) return &b;
    return nullptr;
  }

  // info: the job file's entry for the number, or nullptr when it has none.
  BitCheck check(int number, const ToolInfo *info) const {
    if (bits_.empty() || number <= 0 || number == 8888 || number == 9999) return BitCheck::NONE;
    const ListedBit *b = find(number);
    if (b == nullptr) return number < free_below_ ? BitCheck::NONE : BitCheck::UNLISTED;
    if (info == nullptr) return BitCheck::OK;
    return agrees(*b, *info) ? BitCheck::OK : BitCheck::MISMATCH;
  }

  // What is wrong with a job, for Home Assistant and the log: "" without a
  // list; "OK"; or "T23 Corn 2 mm, list: 1-flute 3.175 mm; T64 not listed".
  std::string check_job(const JobPlan &plan) const {
    if (bits_.empty()) return "";
    std::string out;
    std::vector<int> seen;
    const auto one = [&](int number, const ToolInfo *info) {
      for (int s : seen)
        if (s == number) return;
      seen.push_back(number);
      const BitCheck c = check(number, info);
      std::string what;
      if (c == BitCheck::UNLISTED) what = "T" + std::to_string(number) + " not listed";
      else if (c == BitCheck::MISMATCH)
        what = "T" + std::to_string(number) + " " + bit_label(*info) + ", list: " + bit_label(find(number)->as_tool());
      if (what.empty()) return;
      if (!out.empty()) out += "; ";
      out += what;
    };
    for (const auto &t : plan.tools) one(t.number, &t);
    for (const auto &c : plan.changes) one(c.tool, plan.tool(c.tool));
    return out.empty() ? "OK" : out;
  }

  // The job file's type is often vaguer than the list's: Makera types corn
  // and single flute bits "Flat End" and chamfers "Engraving", and a name like
  // "Spiral O" reads as a flat end mill.
  static bool types_agree(BitType file, BitType listed) {
    if (file == BitType::UNKNOWN || file == listed) return true;
    if (file == BitType::FLAT)
      return listed == BitType::SINGLE_FLUTE || listed == BitType::CORN || listed == BitType::BULL;
    if (file == BitType::VBIT || file == BitType::CHAMFER)
      return listed == BitType::VBIT || listed == BitType::CHAMFER;
    return false;
  }

  static bool agrees(const ListedBit &b, const ToolInfo &t) {
    if (!types_agree(t.type, b.type)) return false;
    const auto near = [](float listed, float file, float tol) {
      return !(listed > 0) || std::isnan(file) || !(file > 0) || std::fabs(listed - file) <= tol;
    };
    // A V-bit's or chamfer's diameter in the file is its top, not in the list.
    const bool angled = b.type == BitType::VBIT || b.type == BitType::CHAMFER;
    if (!angled && !near(b.diameter, t.diameter, 0.05f)) return false;
    if (!near(b.angle, t.angle, 1.0f)) return false;
    if (angled && !near(b.tip, t.tip, 0.02f)) return false;
    return true;
  }

 private:
  std::vector<ListedBit> bits_;
  int free_below_ = 0;
};

}  // namespace z1lib
