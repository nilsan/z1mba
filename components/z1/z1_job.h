#pragma once
// What a job file says about its bits, read in one pass while it downloads
// (z1_client.h, JobFileClient) without keeping the file:
//  - the line count, for progress by lines;
//  - each bit's name, type and size, from the CAM's tool table in the header;
//  - where the tool changes are (the M6 lines and their T-number), for "next
//    T3 in 12 min".
// Plain C++, tested natively in tests/test_z1_job.cpp.
//
// Tool tables, as written by the CAMs (one line per tool):
//   Makera Studio / MakeraCAM / EasyTrace:
//     ;@MKR|TOOL|number=2|name=3.175*1*10mm Drill - 42 HOLES|type=Drill|diameter=1|tipdiameter=1|halfAngle=0|...
//   Fusion 360 (Makera's post):
//     (T1  Spiral O Metal 3.175*12mm  Makera  D=3.175 SD=... - ZMIN=-5.45 - flat end mill)
// Tool changes are M6 lines with a T word (T1M6, M6 T1, T1 M06); a change to
// the tool already asked for is skipped, as the firmware skips it.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace z1lib {

enum class BitType : uint8_t {
  UNKNOWN,
  FLAT,
  SINGLE_FLUTE,
  BALL,
  BULL,
  CORN,
  VBIT,
  CHAMFER,
  DRILL,
  THREAD,
  PROBE,
  LASER
};

// From a CAM's type or name: "Flat End", "ball end mill", "Engraving", "2mm Corn",
// "3.175*12mm Single Flute", "M3*0.5 Thread Mill"...
inline BitType bit_type_from(const std::string &text) {
  std::string s;
  for (char c : text) s += (char) ((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
  auto has = [&](const char *w) { return s.find(w) != std::string::npos; };
  if (has("thread")) return BitType::THREAD;
  if (has("drill")) return BitType::DRILL;
  if (has("ball")) return BitType::BALL;
  if (has("bull") || has("radius")) return BitType::BULL;
  if (has("chamfer")) return BitType::CHAMFER;
  if (has("engrav") || has("v-bit") || has("vbit") || has("v bit") || has("taper")) return BitType::VBIT;
  if (has("corn")) return BitType::CORN;
  if (has("single") || has("o flute") || has("o-flute") || has("1 flute") || has("1-flute") || has("one flute"))
    return BitType::SINGLE_FLUTE;
  if (has("probe")) return BitType::PROBE;
  if (has("laser")) return BitType::LASER;
  if (has("flat") || has("end mill") || has("face") || has("spiral") || has("slot")) return BitType::FLAT;
  return BitType::UNKNOWN;
}

struct ToolInfo {
  int number = -1;
  BitType type = BitType::UNKNOWN;
  float diameter = NAN;  // mm, the cutting diameter
  float tip = NAN;       // mm, a V-bit's tip
  float angle = NAN;     // degrees, a V-bit's or chamfer's included angle
  std::string name;      // as the CAM wrote it, cut to MAX_NAME_LEN
};

struct ToolChangeAt {
  uint32_t line;  // 1-based file line of the M6
  int tool;
};

struct JobPlan {
  uint32_t lines = 0;
  std::vector<ToolInfo> tools;
  std::vector<ToolChangeAt> changes;

  const ToolInfo *tool(int number) const {
    for (const auto &t : tools)
      if (t.number == number) return &t;
    return nullptr;
  }
  // The bits in the order the job loads them: its M6 lines, without one that
  // asks again for the bit already loaded.
  std::vector<ToolChangeAt> steps() const {
    std::vector<ToolChangeAt> s;
    for (const auto &c : changes)
      if (s.empty() || s.back().tool != c.tool) s.push_back(c);
    return s;
  }
  void clear() {
    lines = 0;
    tools.clear();
    changes.clear();
  }
};

namespace detail {
// "3.175", "1", "0.3": up to 3 decimals, no trailing zeros.
inline std::string mm_text(float v) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%.3f", v);
  std::string s = buf;
  while (!s.empty() && s.back() == '0') s.pop_back();
  if (!s.empty() && s.back() == '.') s.pop_back();
  return s;
}
}  // namespace detail

// A short label for a screen: "Flat 2 mm", "V 30° 0.3 mm", "Drill 1 mm". Falls
// back to the CAM's name when the type is not known.
inline std::string bit_label(const ToolInfo &t) {
  const bool d = !std::isnan(t.diameter) && t.diameter > 0;
  const bool a = !std::isnan(t.angle) && t.angle > 0;
  const bool tip = !std::isnan(t.tip) && t.tip > 0;
  const std::string dia = d ? " " + detail::mm_text(t.diameter) + " mm" : "";
  const std::string ang = a ? " " + detail::mm_text(t.angle) + "°" : "";
  switch (t.type) {
    case BitType::FLAT: return "Flat" + dia;
    case BitType::SINGLE_FLUTE: return "1-flute" + dia;
    case BitType::THREAD: return "Thread" + dia;
    case BitType::BALL: return "Ball" + dia;
    case BitType::BULL: return "Bull nose" + dia;
    case BitType::CORN: return "Corn" + dia;
    case BitType::DRILL: return "Drill" + dia;
    case BitType::CHAMFER: return "Chamfer" + (a ? ang : dia);
    case BitType::VBIT:
      if (a) return "V" + ang + (tip ? " " + detail::mm_text(t.tip) + " mm" : "");
      return "V-bit" + dia;
    case BitType::PROBE: return "Probe";
    case BitType::LASER: return "Laser";
    default: return t.name;
  }
}

class JobScanner {
 public:
  static constexpr size_t MAX_LINE_LEN = 512;  // longer lines are counted, not read
  static constexpr size_t MAX_NAME_LEN = 48;
  static constexpr size_t MAX_TOOLS = 32;
  static constexpr size_t MAX_CHANGES = 200;

  void reset() {
    plan_.clear();
    buf_.clear();
    long_ = false;
    asked_ = -1;
  }

  void feed(const char *data, size_t n) {
    for (size_t i = 0; i < n; i++) {
      const char c = data[i];
      if (c == '\n') {
        plan_.lines++;
        if (!long_) line_(buf_);
        buf_.clear();
        long_ = false;
      } else if (!long_) {
        if (buf_.size() < MAX_LINE_LEN) buf_ += c;
        else long_ = true;
      }
    }
  }

  // The last line, when the file does not end with a newline.
  void finish() {
    if (!buf_.empty() || long_) {
      plan_.lines++;
      if (!long_) line_(buf_);
    }
    buf_.clear();
    long_ = false;
  }

  const JobPlan &plan() const { return plan_; }
  JobPlan take() { return std::move(plan_); }

 private:
  static std::string trim_(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) b--;
    return s.substr(a, b - a);
  }
  static bool is_letter_(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
  static bool is_digit_(char c) { return c >= '0' && c <= '9'; }

  void line_(const std::string &raw) {
    const std::string s = trim_(raw);
    if (s.empty()) return;
    if (s[0] == ';') {
      mkr_tool_(s);
      return;
    }
    if (s[0] == '(' && fusion_tool_(s)) return;
    tool_change_(s);
  }

  void add_tool_(ToolInfo t) {
    if (t.number < 0 || plan_.tool(t.number) != nullptr || plan_.tools.size() >= MAX_TOOLS) return;
    if (t.name.size() > MAX_NAME_LEN) t.name.resize(MAX_NAME_LEN);
    plan_.tools.push_back(std::move(t));
  }

  // ;@MKR|TOOL|number=1|name=...|type=...|diameter=...|tipdiameter=...|angle=...|halfAngle=...
  void mkr_tool_(const std::string &s) {
    size_t p = 1;
    while (p < s.size() && s[p] == ' ') p++;
    static const char *const TAG = "@MKR|TOOL|";
    if (s.compare(p, 10, TAG) != 0) return;
    ToolInfo t;
    std::string type;
    float half = NAN, angle = NAN;
    size_t start = p + 10;
    while (start <= s.size()) {
      size_t bar = s.find('|', start);
      if (bar == std::string::npos) bar = s.size();
      const std::string field = s.substr(start, bar - start);
      const size_t eq = field.find('=');
      if (eq != std::string::npos) {
        std::string key = trim_(field.substr(0, eq));
        for (char &c : key) c = (char) ((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
        const std::string val = trim_(field.substr(eq + 1));
        const float f = val.empty() ? NAN : std::strtof(val.c_str(), nullptr);
        if (key == "number" && !val.empty()) t.number = std::atoi(val.c_str());
        else if (key == "name") t.name = val;
        else if (key == "type") type = val;
        else if (key == "diameter") t.diameter = f;
        else if (key == "tipdiameter") t.tip = f;
        else if (key == "halfangle") half = f;
        else if (key == "angle") angle = f;
      }
      start = bar + 1;
    }
    // The name says more than the type: Makera types a corn or a single flute
    // bit "Flat End", and a chamfer "Engraving".
    t.type = bit_type_from(t.name);
    if (t.type == BitType::UNKNOWN) t.type = bit_type_from(type);
    if (!std::isnan(half) && half > 0) t.angle = 2 * half;
    else if (!std::isnan(angle) && angle > 0) t.angle = angle;
    add_tool_(std::move(t));
  }

  // (T1  Spiral O Metal 3.175*12mm  Makera  D=3.175 SD=... - ZMIN=-5.45 - flat end mill)
  bool fusion_tool_(const std::string &s) {
    if (s.size() < 4 || s.back() != ')') return false;
    size_t p = 1;
    while (p < s.size() && s[p] == ' ') p++;
    if (p >= s.size() || (s[p] != 'T' && s[p] != 't') || !is_digit_(s[p + 1])) return false;
    size_t q = p + 1;
    while (q < s.size() && is_digit_(s[q])) q++;
    if (q >= s.size() || s[q] != ' ') return false;
    ToolInfo t;
    t.number = std::atoi(s.c_str() + p + 1);
    const std::string body = s.substr(q, s.size() - 1 - q);
    const size_t d = body.find(" D=");
    std::string name = trim_(body.substr(0, d == std::string::npos ? body.find(" - ") : d));
    // Squeeze runs of spaces.
    std::string squeezed;
    for (char c : name)
      if (c != ' ' || (!squeezed.empty() && squeezed.back() != ' ')) squeezed += c;
    t.name = squeezed;
    if (d != std::string::npos) t.diameter = std::strtof(body.c_str() + d + 3, nullptr);
    const size_t last = body.rfind(" - ");
    std::string type = last == std::string::npos ? "" : trim_(body.substr(last + 3));
    if (type.rfind("ZMIN", 0) == 0 || type.find("D=") != std::string::npos) type.clear();
    t.type = bit_type_from(type.empty() ? t.name : type);
    add_tool_(std::move(t));
    return true;
  }

  // The code part only: no ( ... ) comments, nothing after ';'.
  void tool_change_(const std::string &s) {
    std::string code;
    int depth = 0;
    for (char c : s) {
      if (c == ';' && depth == 0) break;
      if (c == '(') depth++;
      else if (c == ')' && depth > 0) depth--;
      else if (depth == 0) code += c;
    }
    bool m6 = false;
    int tool = -1;
    for (size_t i = 0; i < code.size(); i++) {
      const char c = code[i];
      if (i > 0 && is_letter_(code[i - 1])) continue;
      if (c == 'M' || c == 'm') {
        size_t j = i + 1;
        while (j < code.size() && code[j] == '0') j++;
        if (j < code.size() && code[j] == '6' && (j + 1 >= code.size() || (!is_digit_(code[j + 1]) && code[j + 1] != '.')))
          m6 = true;
      } else if (c == 'T' || c == 't') {
        size_t j = i + 1;
        while (j < code.size() && code[j] == ' ') j++;
        if (j < code.size() && is_digit_(code[j]) && tool < 0) tool = std::atoi(code.c_str() + j);
      }
    }
    if (!m6 || tool < 0 || tool == asked_) return;
    asked_ = tool;
    if (plan_.changes.size() < MAX_CHANGES) plan_.changes.push_back({plan_.lines, tool});
  }

  JobPlan plan_;
  std::string buf_;
  bool long_ = false;
  int asked_ = -1;
};

}  // namespace z1lib
