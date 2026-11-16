// Native tests for z1_bits.h: a bit list against the tool tables CAMs write.
#include <string>

#include "../components/z1/z1_bits.h"
#include "check.h"

using namespace z1lib;

static ListedBit listed(int n, BitType type, float d, float angle = 0, float tip = 0) {
  ListedBit b;
  b.number = n;
  b.type = type;
  b.diameter = d;
  b.angle = angle;
  b.tip = tip;
  return b;
}

static JobPlan scan(const std::string &text) {
  JobScanner s;
  s.feed(text.data(), text.size());
  s.finish();
  return s.take();
}

static BitList my_list() {
  BitList l;
  l.add(listed(11, BitType::DRILL, 1));
  l.add(listed(22, BitType::CORN, 2));
  l.add(listed(25, BitType::CHAMFER, 0, 90));
  l.add(listed(32, BitType::SINGLE_FLUTE, 3.175f));
  l.add(listed(51, BitType::VBIT, 0, 30, 0.2f));
  l.add(listed(73, BitType::THREAD, 2.4f));
  l.set_free_below(10);
  return l;
}

// As MakeraCAM writes them, numbered from the list.
static const char *const JOB =
    ";@MKR|TOOL|number=51|id=|name=3.175*0.2mm*30deg Engraving|type=Engraving|diameter=3.175|tipdiameter=0.2|"
    "angle=0|halfAngle=15\n"
    ";@MKR|TOOL|number=11|id=|name=3.175*1*10mm Drill|type=Drill|diameter=1|tipdiameter=1|halfAngle=0\n"
    ";@MKR|TOOL|number=22|id=|name=3.175*2*10.5mm Corn|type=Flat End|diameter=2|tipdiameter=2|halfAngle=0\n"
    ";@MKR|TOOL|number=32|id=|name=Spiral O Metal 3.175*12mm|type=Flat End|diameter=3.175|tipdiameter=3.175\n"
    ";@MKR|TOOL|number=25|id=|name=3.175mm*90 Chamfering|type=Engraving|diameter=3.175|tipdiameter=0.1|"
    "halfAngle=45\n"
    ";@MKR|TOOL|number=73|id=|name=M3*0.5 Thread Mill|type=Flat End|diameter=2.4|tipdiameter=2.4\n"
    "T51 M6\nG0 X1\nT11 M6\nT22 M6\nT32 M6\nT25 M6\nT73 M6\nM2\n";

static void test_a_correct_job() {
  const BitList l = my_list();
  const JobPlan p = scan(JOB);
  CHECK(p.tools.size() == 6);
  for (const auto &t : p.tools) CHECK(l.check(t.number, &t) == BitCheck::OK);
  CHECK(l.check_job(p) == "OK");
}

static void test_typos() {
  const BitList l = my_list();
  // T23 typed for T32: not listed. T22 typed for the single flute: a corn in the list.
  const JobPlan p = scan(
      ";@MKR|TOOL|number=23|name=3.175*12mm Single Flute|type=Flat End|diameter=3.175\n"
      ";@MKR|TOOL|number=22|name=Spiral O Metal 3.175*12mm|type=Flat End|diameter=3.175\n"
      "T23 M6\nT22 M6\n");
  CHECK(l.check(23, p.tool(23)) == BitCheck::UNLISTED);
  CHECK(l.check(22, p.tool(22)) == BitCheck::MISMATCH);
  CHECK(l.check_job(p) == "T23 not listed; T22 Flat 3.175 mm, list: Corn 2 mm");
}

static void test_types_and_sizes() {
  const BitList l = my_list();
  ToolInfo t;
  t.number = 32;
  t.type = BitType::BALL;
  t.diameter = 3.175f;
  CHECK(l.check(32, &t) == BitCheck::MISMATCH);  // a ball nose is no single flute
  t.type = BitType::SINGLE_FLUTE;
  t.diameter = 3.2f;
  CHECK(l.check(32, &t) == BitCheck::OK);  // within 0.05 mm
  t.diameter = 3.0f;
  CHECK(l.check(32, &t) == BitCheck::MISMATCH);
  t.diameter = NAN;
  CHECK(l.check(32, &t) == BitCheck::OK);  // the file doesn't say
  t.type = BitType::UNKNOWN;
  CHECK(l.check(32, &t) == BitCheck::OK);

  // V-bits: the angle and the tip, not the diameter (the file's is the top).
  ToolInfo v;
  v.number = 51;
  v.type = BitType::VBIT;
  v.diameter = 3.175f;
  v.angle = 30;
  v.tip = 0.2f;
  CHECK(l.check(51, &v) == BitCheck::OK);
  v.tip = 0.3f;
  CHECK(l.check(51, &v) == BitCheck::MISMATCH);
  v.tip = 0.2f;
  v.angle = 60;
  CHECK(l.check(51, &v) == BitCheck::MISMATCH);

  CHECK(BitList::types_agree(BitType::FLAT, BitType::CORN));
  CHECK(BitList::types_agree(BitType::VBIT, BitType::CHAMFER));
  CHECK(!BitList::types_agree(BitType::DRILL, BitType::CORN));
  CHECK(!BitList::types_agree(BitType::SINGLE_FLUTE, BitType::FLAT));
}

static void test_nothing_to_check() {
  BitList empty;
  CHECK(empty.check(32, nullptr) == BitCheck::NONE);
  CHECK(empty.check_job(scan(JOB)).empty());

  const BitList l = my_list();
  CHECK(l.check(-1, nullptr) == BitCheck::NONE);
  CHECK(l.check(0, nullptr) == BitCheck::NONE);     // probe
  CHECK(l.check(9999, nullptr) == BitCheck::NONE);  // probe
  CHECK(l.check(8888, nullptr) == BitCheck::NONE);  // laser
  CHECK(l.check(3, nullptr) == BitCheck::NONE);     // a free number
  CHECK(l.check(64, nullptr) == BitCheck::UNLISTED);
  CHECK(l.check(32, nullptr) == BitCheck::OK);  // listed, no tool table
  // A job without a tool table: only the numbers are checked.
  CHECK(l.check_job(scan("T32 M6\nT64 M6\nT3 M6\nT64 M6\n")) == "T64 not listed");
}

static void test_add_replaces() {
  BitList l;
  l.add(listed(5, BitType::DRILL, 1));
  l.add(listed(5, BitType::DRILL, 2));
  CHECK(l.size() == 1 && l.find(5)->diameter == 2);
  CHECK(bit_label(l.find(5)->as_tool()) == "Drill 2 mm");
  l.add(listed(6, BitType::CHAMFER, 0, 90));
  CHECK(bit_label(l.find(6)->as_tool()) == "Chamfer 90°");
}

int main() {
  test_a_correct_job();
  test_typos();
  test_types_and_sizes();
  test_nothing_to_check();
  test_add_replaces();
  DONE("z1_bits");
}
