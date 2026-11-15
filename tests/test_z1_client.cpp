// Native tests for z1_client.h against a fake Z1 on localhost: one thread
// plays the machine (TCP status replies, UDP announcements).
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include "../components/z1/z1_client.h"
#include "check.h"

using namespace z1lib;

static uint32_t now_ms() {
  using namespace std::chrono;
  return (uint32_t) duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// mode: 'a' answer with a status frame, 'c' close at once, 's' stay silent,
// 'j' answer with junk first and then a split status frame.
struct FakeZ1 {
  int srv = -1;
  uint16_t port = 0;
  std::thread th;
  explicit FakeZ1(char mode) {
    srv = ::socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    ::setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::bind(srv, (sockaddr *) &a, sizeof(a));
    ::listen(srv, 4);
    socklen_t len = sizeof(a);
    ::getsockname(srv, (sockaddr *) &a, &len);
    port = ntohs(a.sin_port);
    th = std::thread([this, mode] {
      int c = ::accept(srv, nullptr, nullptr);
      if (c < 0) return;
      if (mode == 'c') {
        ::close(c);
        return;
      }
      uint8_t buf[64];
      if (::recv(c, buf, sizeof(buf), 0) == 10 && buf[4] == 0xA1 && buf[5] == '?' && mode != 's') {
        auto f = build_frame(TYPE_STATUS, "<Tool|T:4,1.423,2|P:7,79,16>\n");
        if (mode == 'j') {
          ::send(c, "\x01\x02junk", 6, 0);
          ::send(c, f.data(), 7, 0);
          std::this_thread::sleep_for(std::chrono::milliseconds(50));
          ::send(c, f.data() + 7, f.size() - 7, 0);
        } else {
          ::send(c, f.data(), f.size(), 0);
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(mode == 's' ? 600 : 100));
      ::close(c);
    });
  }
  ~FakeZ1() {
    th.join();
    ::close(srv);
  }
};

static StatusClient::Result query(uint16_t port, StatusClient &c, uint32_t timeout_ms = 2000) {
  const uint32_t t0 = now_ms();
  if (!c.start("127.0.0.1", port, t0, timeout_ms)) return StatusClient::Result::FAILED;
  while (true) {
    auto r = c.poll(now_ms());
    if (r != StatusClient::Result::PENDING) return r;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
}

static void test_answer() {
  for (char mode : {'a', 'j'}) {
    FakeZ1 z(mode);
    StatusClient c;
    CHECK(query(z.port, c) == StatusClient::Result::OK);
    CHECK(c.status().state == State::TOOL && c.status().tool_wanted == 2);
    CHECK(!c.busy());
  }
}

static void test_closed_and_silent() {
  {
    FakeZ1 z('c');
    StatusClient c;
    CHECK(query(z.port, c) == StatusClient::Result::FAILED);
    CHECK(!c.error().empty());
  }
  {
    FakeZ1 z('s');
    StatusClient c;
    CHECK(query(z.port, c, 300) == StatusClient::Result::FAILED);
    CHECK(c.error() == "no reply");
  }
}

static void test_refused_and_bad_address() {
  StatusClient c;
  // Port 1 on loopback: nothing listens there.
  CHECK(query(1, c) == StatusClient::Result::FAILED);
  CHECK(c.error().rfind("connect", 0) == 0);
  CHECK(!c.start("not-an-ip", 2222, now_ms()));
  CHECK(c.error() == "bad address not-an-ip");
}

// The Wi-Fi board's job-file side: JOB_FILE and the download, on one connection.
// The file goes out in `packet`-byte pieces. Options: nothing playing, refuse
// the download, drop the first reply to data packet 2 (the client must ask again).
struct FakeBoard {
  std::string file = std::string(";@MKR|TOOL|number=3|name=Flat 2mm|type=Flat End|diameter=2\n") +
                     std::string(300, 'x') + "\nT3 M6\nG0 X1\nM2\n";
  std::string path = "/sd/gcodes/my job.nc", md5 = "dc5a9cb004cf8ecfed04226371146553";
  size_t packet = 100;
  bool idle = false, refuse = false, drop_once = false;
  std::vector<std::pair<uint8_t, std::string>> got;  // what the client sent
  int srv = -1;
  uint16_t port = 0;
  std::thread th;

  void run() {
    srv = ::socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    ::setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::bind(srv, (sockaddr *) &a, sizeof(a));
    ::listen(srv, 4);
    socklen_t len = sizeof(a);
    ::getsockname(srv, (sockaddr *) &a, &len);
    port = ntohs(a.sin_port);
    th = std::thread([this] {
      int c = ::accept(srv, nullptr, nullptr);
      if (c < 0) return;
      FrameParser p;
      uint8_t buf[512];
      const uint32_t count = (uint32_t) ((file.size() + packet - 1) / packet);
      auto reply = [&](uint8_t type, const std::string &payload) {
        auto f = build_frame(type, payload);
        ::send(c, f.data(), f.size(), 0);
      };
      while (true) {
        const ssize_t n = ::recv(c, buf, sizeof(buf), 0);
        if (n <= 0) break;
        p.feed(buf, (size_t) n, [&](const Frame &f) {
          got.emplace_back(f.type, f.payload);
          if (f.type == TYPE_JOB_FILE) reply(TYPE_JOB_FILE, idle ? "|" : path + "|" + md5);
          else if (f.type == TYPE_FILE_START && refuse) reply(TYPE_REFUSED, "Other client is currently uploading/downloading");
          else if (f.type == TYPE_FILE_START) reply(TYPE_FILE_MD5, md5);
          else if (f.type == TYPE_FILE_VIEW) reply(TYPE_FILE_VIEW, u32be(count) + u32be((uint32_t) packet));
          else if (f.type == TYPE_FILE_DATA) {
            const uint32_t seq = u32be(f.payload);
            if (seq == 2 && drop_once) {
              drop_once = false;
              return;
            }
            reply(TYPE_FILE_DATA, u32be(seq) + file.substr((seq - 1) * packet, packet));
          } else if (f.type == TYPE_FILE_END) reply(TYPE_NORMAL_INFO_FOR_TEST, "ok");
        });
      }
      ::close(c);
    });
  }
  static constexpr uint8_t TYPE_NORMAL_INFO_FOR_TEST = 0x90;
  size_t sent(uint8_t type) const {
    size_t n = 0;
    for (const auto &g : got) n += g.first == type;
    return n;
  }
  ~FakeBoard() {
    if (th.joinable()) th.join();
    ::close(srv);
  }
};

static JobFileClient::Result ask(JobFileClient &c, uint16_t port, const std::string &md5 = "") {
  if (!c.start("127.0.0.1", port, now_ms(), md5)) return JobFileClient::Result::FAILED;
  while (true) {
    auto r = c.poll(now_ms());
    if (r != JobFileClient::Result::PENDING) return r;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

static JobFileClient::Config fast() {
  JobFileClient::Config cfg;
  cfg.reply_timeout_ms = 150;
  cfg.packet_gap_ms = 2;
  return cfg;
}

static void test_job_file_download() {
  FakeBoard b;
  b.run();
  JobFileClient c(fast());
  CHECK(ask(c, b.port) == JobFileClient::Result::OK);
  CHECK(c.path() == "/sd/gcodes/my job.nc" && c.md5() == b.md5);
  CHECK(c.downloaded() && c.packets() == 4 && c.plan().lines == 5);
  CHECK(c.plan().tool(3) && c.plan().tool(3)->type == BitType::FLAT);
  CHECK(c.plan().changes.size() == 1 && c.plan().changes[0].line == 3 && c.plan().changes[0].tool == 3);
  CHECK(!c.busy());
}

static void test_job_file_requests() {
  FakeBoard b;
  b.drop_once = true;  // one lost reply: asked again
  b.run();
  JobFileClient c(fast());
  CHECK(ask(c, b.port) == JobFileClient::Result::OK);
  CHECK(c.plan().lines == 5);
  c.close();
  b.th.join();
  CHECK(b.got.size() >= 2 && b.got[0].first == TYPE_JOB_FILE && b.got[0].second.empty());
  CHECK(b.got[1].first == TYPE_FILE_START && b.got[1].second == "download /sd/gcodes/my\x01job.nc\n");
  CHECK(b.sent(TYPE_FILE_DATA) == 5);  // 4 packets, packet 2 twice
  CHECK(b.sent(TYPE_FILE_END) == 1 && b.sent(TYPE_FILE_CAN) == 0);
}

static void test_job_file_known_md5_and_idle() {
  {
    FakeBoard b;
    b.run();
    JobFileClient c(fast());
    CHECK(ask(c, b.port, b.md5) == JobFileClient::Result::OK);
    CHECK(!c.downloaded() && c.plan().lines == 0);  // the caller keeps the plan it has
    b.th.join();
    CHECK(b.got.size() == 1);  // only JOB_FILE
  }
  {
    FakeBoard b;
    b.idle = true;
    b.run();
    JobFileClient c(fast());
    CHECK(ask(c, b.port) == JobFileClient::Result::IDLE);
    CHECK(c.path().empty());
  }
}

static void test_job_file_refused_and_compressed() {
  {
    FakeBoard b;
    b.refuse = true;
    b.run();
    JobFileClient c(fast());
    CHECK(ask(c, b.port) == JobFileClient::Result::FAILED);
    CHECK(c.refused() && !c.give_up());
    b.th.join();
    CHECK(b.sent(TYPE_FILE_CAN) == 0);  // not ours to cancel
  }
  {
    FakeBoard b;
    b.file = std::string("\0\0qlz", 5) + std::string(200, 'x');
    b.run();
    JobFileClient c(fast());
    CHECK(ask(c, b.port) == JobFileClient::Result::FAILED);
    CHECK(c.give_up() && c.error() == "compressed copy");
    b.th.join();
    CHECK(b.sent(TYPE_FILE_CAN) == 1);  // ours: cancelled
  }
}

static void test_job_file_too_big_and_silent() {
  {
    FakeBoard b;
    b.file = std::string(5000, '\n');
    b.run();
    JobFileClient::Config cfg = fast();
    cfg.max_packets = 10;
    JobFileClient c(cfg);
    CHECK(ask(c, b.port) == JobFileClient::Result::FAILED);
    CHECK(c.give_up());
    b.th.join();
    CHECK(b.sent(TYPE_FILE_DATA) == 0 && b.sent(TYPE_FILE_CAN) == 1);
  }
  {
    FakeZ1 z('s');  // answers nothing to frames it doesn't know
    JobFileClient::Config cfg = fast();
    cfg.tries = 2;
    JobFileClient c(cfg);
    CHECK(ask(c, z.port) == JobFileClient::Result::FAILED);
    CHECK(c.error() == "no reply");
  }
}

static void test_udp_listener() {
  UdpListener l;
  CHECK(l.open(0));
  const uint16_t port = l.local_port();
  CHECK(port != 0);
  int s = ::socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  const char *msg = "Makera_Z1_000000,192.168.1.50,2222,0,Tool";
  ::sendto(s, msg, std::strlen(msg), 0, (sockaddr *) &a, sizeof(a));
  ::close(s);
  std::string got;
  for (int i = 0; i < 100 && got.empty(); i++) {
    l.poll([&](const std::string &p) { got = p; });
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  Announcement an;
  CHECK(parse_announcement(got, an) && an.state == State::TOOL);
  int calls = 0;
  l.poll([&](const std::string &) { calls++; });  // nothing waiting: returns at once
  CHECK(calls == 0);
}

int main() {
  test_answer();
  test_closed_and_silent();
  test_refused_and_bad_address();
  test_udp_listener();
  test_job_file_download();
  test_job_file_requests();
  test_job_file_known_md5_and_idle();
  test_job_file_refused_and_compressed();
  test_job_file_too_big_and_silent();
  DONE("z1_client");
}
