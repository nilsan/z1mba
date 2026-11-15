#pragma once
// Non-blocking network side: the UDP announcement listener and one TCP status
// query at a time (connect, send '?', read the reply, close). Both are driven
// from loop() and never block it.
//
// Plain POSIX sockets. ESP-IDF maps these onto lwIP, so the same code builds
// natively and tests/test_z1_client.cpp runs it against a fake Z1 on localhost.
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <string>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "z1_job.h"
#include "z1_proto.h"

namespace z1lib {

namespace detail {
inline bool set_nonblocking(int fd) {
  const int flags = fcntl(fd, F_GETFL, 0);
  return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}
}  // namespace detail

class UdpListener {
 public:
  ~UdpListener() { close(); }

  // port 0 picks a free port (tests); local_port() tells which.
  bool open(uint16_t port) {
    close();
    fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd_ < 0) return false;
    int one = 1;
    ::setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(fd_, (sockaddr *) &addr, sizeof(addr)) != 0 || !detail::set_nonblocking(fd_)) {
      close();
      return false;
    }
    return true;
  }

  bool is_open() const { return fd_ >= 0; }

  uint16_t local_port() const {
    sockaddr_in addr{};
    socklen_t len = sizeof(addr);
    if (fd_ < 0 || ::getsockname(fd_, (sockaddr *) &addr, &len) != 0) return 0;
    return ntohs(addr.sin_port);
  }

  // Calls on_packet(text) for each datagram waiting, at most `max` of them.
  template<typename F> void poll(F &&on_packet, int max = 8) {
    char buf[256];
    for (int i = 0; i < max && fd_ >= 0; i++) {
      const ssize_t n = ::recvfrom(fd_, buf, sizeof(buf) - 1, 0, nullptr, nullptr);
      if (n <= 0) return;
      on_packet(std::string(buf, (size_t) n));
    }
  }

  void close() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
  }

 private:
  int fd_ = -1;
};

class StatusClient {
 public:
  enum class Result : uint8_t { PENDING, OK, FAILED };

  ~StatusClient() { close(); }

  bool busy() const { return phase_ != Phase::IDLE; }

  // Starts one query. Returns false (and sets error()) if it can't even start.
  bool start(const std::string &ip, uint16_t port, uint32_t now, uint32_t timeout_ms = 3000) {
    close();
    parser_.reset();
    error_.clear();
    started_ = now;
    timeout_ = timeout_ms;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) return fail("bad address " + ip);
    fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd_ < 0 || !detail::set_nonblocking(fd_)) return fail("socket");
    if (::connect(fd_, (sockaddr *) &addr, sizeof(addr)) != 0 && errno != EINPROGRESS) return fail("connect");
    phase_ = Phase::CONNECTING;
    return true;
  }

  // Call from loop(). OK: status() holds the reply. FAILED: error() says why.
  Result poll(uint32_t now) {
    if (phase_ == Phase::IDLE) return Result::FAILED;
    if (now - started_ >= timeout_) {
      fail(phase_ == Phase::CONNECTING ? "connect timeout" : "no reply");
      return Result::FAILED;
    }
    if (phase_ == Phase::CONNECTING) {
      if (!writable()) return Result::PENDING;
      int err = 0;
      socklen_t len = sizeof(err);
      if (::getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
        fail(std::string("connect: ") + std::strerror(err ? err : errno));
        return Result::FAILED;
      }
      const auto &q = status_query();
      if (::send(fd_, q.data(), q.size(), 0) != (ssize_t) q.size()) {
        fail("send");
        return Result::FAILED;
      }
      phase_ = Phase::READING;
    }
    uint8_t buf[512];
    while (true) {
      const ssize_t n = ::recv(fd_, buf, sizeof(buf), 0);
      if (n == 0) {
        fail("closed by the machine");
        return Result::FAILED;
      }
      if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) return Result::PENDING;
        fail("recv");
        return Result::FAILED;
      }
      bool got = false;
      parser_.feed(buf, (size_t) n, [&](const Frame &f) {
        if (!got && f.type == TYPE_STATUS && parse_status(f.payload, status_)) got = true;
      });
      if (got) {
        close();
        return Result::OK;
      }
    }
  }

  const Status &status() const { return status_; }
  const std::string &error() const { return error_; }

  void close() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    phase_ = Phase::IDLE;
  }

 private:
  enum class Phase : uint8_t { IDLE, CONNECTING, READING };

  bool writable() const {
    fd_set w;
    FD_ZERO(&w);
    FD_SET(fd_, &w);
    timeval tv{0, 0};
    return ::select(fd_ + 1, nullptr, &w, nullptr, &tv) > 0;
  }

  bool fail(const std::string &why) {
    error_ = why;
    close();
    return false;
  }

  int fd_ = -1;
  Phase phase_ = Phase::IDLE;
  uint32_t started_ = 0, timeout_ = 3000;
  FrameParser parser_;
  Status status_;
  std::string error_;
};

// Which file the Z1 is playing, and what it says (z1_job.h: lines, bits, tool
// changes). Asks the Wi-Fi board with JOB_FILE; unless the md5 is the one
// already read, downloads the file (FILE_START .. FILE_END, stop-and-wait) and
// scans it packet by packet without keeping it. One connection, driven from loop(), never blocking.
// Only one transfer runs at a time across all clients, so a refusal (another
// client, e.g. Studio, is transferring) ends the attempt: try again later.
class JobFileClient {
 public:
  enum class Result : uint8_t { PENDING, OK, IDLE, FAILED };  // IDLE: nothing playing
  struct Config {
    uint32_t connect_timeout_ms = 3000;
    uint32_t reply_timeout_ms = 1500;
    uint8_t tries = 5;            // sends of one request before giving up
    uint32_t packet_gap_ms = 25;  // the board streams the job to the motion controller meanwhile
    uint32_t max_packets = 1024;  // 8 KB each: about 8 MB
  };

  JobFileClient() = default;
  explicit JobFileClient(const Config &cfg) : cfg_(cfg) {}
  ~JobFileClient() { close(); }

  bool busy() const { return phase_ != Phase::IDLE; }

  // known_md5: the file read last time. The same md5 skips the download
  // (Result OK with downloaded() false: the caller keeps the plan it has).
  bool start(const std::string &ip, uint16_t port, uint32_t now, const std::string &known_md5 = "") {
    close();
    parser_.reset();
    scanner_.reset();
    plan_.clear();
    error_.clear();
    path_.clear();
    md5_.clear();
    packets_ = seq_ = 0;
    downloaded_ = refused_ = owner_ = give_up_ = false;
    known_md5_ = known_md5;
    started_ = now;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) return fail_("bad address " + ip);
    fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd_ < 0 || !detail::set_nonblocking(fd_)) return fail_("socket");
    if (::connect(fd_, (sockaddr *) &addr, sizeof(addr)) != 0 && errno != EINPROGRESS) return fail_("connect");
    phase_ = Phase::CONNECTING;
    return true;
  }

  // Call from loop(). OK: path(), md5() and, when downloaded(), plan() are set.
  // FAILED: error() says why.
  Result poll(uint32_t now) {
    if (phase_ == Phase::IDLE) return Result::FAILED;
    now_ = now;
    if (phase_ == Phase::CONNECTING) {
      if (now - started_ >= cfg_.connect_timeout_ms) return failed_("connect timeout");
      if (!writable_()) return Result::PENDING;
      int err = 0;
      socklen_t len = sizeof(err);
      if (::getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0)
        return failed_(std::string("connect: ") + std::strerror(err ? err : errno));
      if (!request_(TYPE_JOB_FILE, "")) return Result::FAILED;
      phase_ = Phase::ASK;
    }
    if (phase_ == Phase::GAP && now - gap_from_ >= cfg_.packet_gap_ms) {
      if (!request_(TYPE_FILE_DATA, u32be(seq_))) return Result::FAILED;
      phase_ = Phase::DATA;
    }
    uint8_t buf[1024];
    while (phase_ != Phase::IDLE) {
      const ssize_t n = ::recv(fd_, buf, sizeof(buf), 0);
      if (n == 0) return failed_("closed by the machine");
      if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
        return failed_("recv");
      }
      parser_.feed(buf, (size_t) n, [&](const Frame &f) {
        if (done_ == Result::PENDING) on_frame_(f);
      });
      if (done_ != Result::PENDING) {
        const Result r = done_;
        done_ = Result::PENDING;
        return r;
      }
    }
    if (phase_ == Phase::IDLE) return Result::FAILED;
    if (phase_ != Phase::GAP && now - sent_at_ >= cfg_.reply_timeout_ms) {
      if (phase_ == Phase::END) return finish_(Result::OK);  // the data is in; the "ok" is a courtesy
      if (tries_ >= cfg_.tries) return failed_("no reply");
      if (!send_()) return Result::FAILED;
      tries_++;
    }
    return Result::PENDING;
  }

  const std::string &path() const { return path_; }
  const std::string &md5() const { return md5_; }
  const JobPlan &plan() const { return plan_; }
  JobPlan take_plan() { return std::move(plan_); }
  uint32_t packets() const { return packets_; }
  bool downloaded() const { return downloaded_; }  // false: the md5 was known
  bool refused() const { return refused_; }
  // The file can't be counted this way (too big, compressed): don't ask again for this job.
  bool give_up() const { return give_up_; }
  const std::string &error() const { return error_; }

  // Ends the attempt; a transfer that is ours is cancelled first.
  void close() {
    if (fd_ >= 0) {
      if (owner_) {
        const auto f = build_frame(TYPE_FILE_CAN, "");
        ::send(fd_, f.data(), f.size(), 0);
      }
      ::close(fd_);
    }
    fd_ = -1;
    owner_ = false;
    phase_ = Phase::IDLE;
  }

 private:
  enum class Phase : uint8_t { IDLE, CONNECTING, ASK, START, VIEW, DATA, GAP, END };

  void on_frame_(const Frame &f) {
    if (f.type == TYPE_STATUS) return;
    if (f.type == TYPE_REFUSED) {
      refused_ = true;
      done_ = failed_("refused: " + f.payload.substr(0, 60));
      return;
    }
    switch (phase_) {
      case Phase::ASK:
        if (f.type != TYPE_JOB_FILE || !parse_job_file(f.payload, path_, md5_)) return;
        if (path_.empty()) {
          done_ = finish_(Result::IDLE);
        } else if (!md5_.empty() && md5_ == known_md5_) {
          done_ = finish_(Result::OK);
        } else if (request_(TYPE_FILE_START, download_request(path_))) {
          phase_ = Phase::START;
        }
        return;
      case Phase::START:
        if (f.type != TYPE_FILE_MD5) {
          refused_ = true;
          done_ = failed_("download refused");
          return;
        }
        owner_ = true;
        if (!f.payload.empty()) md5_ = f.payload;
        if (request_(TYPE_FILE_VIEW, "")) phase_ = Phase::VIEW;
        return;
      case Phase::VIEW:
        if (f.type != TYPE_FILE_VIEW || f.payload.size() < 4) return;
        packets_ = u32be(f.payload);
        if (packets_ > cfg_.max_packets) {
          give_up_ = true;
          done_ = failed_("too big: " + std::to_string(packets_) + " packets");
        } else if (packets_ == 0) {
          if (request_(TYPE_FILE_END, "")) phase_ = Phase::END;
        } else {
          seq_ = 1;
          if (request_(TYPE_FILE_DATA, u32be(seq_))) phase_ = Phase::DATA;
        }
        return;
      case Phase::DATA: {
        if (f.type != TYPE_FILE_DATA || f.payload.size() < 4 || u32be(f.payload) != seq_) return;  // a late duplicate
        const char *data = f.payload.data() + 4;
        const size_t n = f.payload.size() - 4;
        if (seq_ == 1 && n >= 2 && data[0] == 0 && data[1] == 0) {
          give_up_ = true;
          done_ = failed_("compressed copy");  // QuickLZ, from /sd/gcodes/.lz
          return;
        }
        scanner_.feed(data, n);
        if (seq_ >= packets_) {
          if (request_(TYPE_FILE_END, "")) phase_ = Phase::END;
        } else {
          seq_++;
          gap_from_ = now_;
          phase_ = Phase::GAP;
        }
        return;
      }
      case Phase::END:
        done_ = finish_(Result::OK);
        return;
      default:
        return;
    }
  }

  bool request_(uint8_t type, const std::string &payload) {
    out_ = build_frame(type, payload);
    tries_ = 1;
    return send_();
  }
  bool send_() {
    sent_at_ = now_;
    if (::send(fd_, out_.data(), out_.size(), 0) == (ssize_t) out_.size()) return true;
    failed_("send");
    return false;
  }

  Result finish_(Result r) {
    if (phase_ == Phase::END) {
      scanner_.finish();
      plan_ = scanner_.take();
      downloaded_ = true;
    }
    owner_ = false;  // FILE_END was sent, or no transfer was started
    close();
    return r;
  }

  Result failed_(const std::string &why) {
    fail_(why);
    return Result::FAILED;
  }
  bool fail_(const std::string &why) {
    error_ = why;
    close();
    return false;
  }

  bool writable_() const {
    fd_set w;
    FD_ZERO(&w);
    FD_SET(fd_, &w);
    timeval tv{0, 0};
    return ::select(fd_ + 1, nullptr, &w, nullptr, &tv) > 0;
  }

  Config cfg_;
  int fd_ = -1;
  Phase phase_ = Phase::IDLE;
  Result done_ = Result::PENDING;
  uint32_t started_ = 0, now_ = 0, sent_at_ = 0, gap_from_ = 0;
  uint8_t tries_ = 0;
  std::vector<uint8_t> out_;
  FrameParser parser_;
  JobScanner scanner_;
  JobPlan plan_;
  std::string path_, md5_, known_md5_, error_;
  uint32_t packets_ = 0, seq_ = 0;
  bool downloaded_ = false, refused_ = false, owner_ = false, give_up_ = false;
};

}  // namespace z1lib
