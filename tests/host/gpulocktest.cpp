// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of the GPU client's lock around a connection handshake (kernel/gpu.cpp): a
// call that has to make a connection waits for the host's reply, and the client's close
// must not wait behind it, nor leave that connection unseen: the close is what shuts it
// down. Against an in-process AF_UNIX SOCK_SEQPACKET mock gpu-host whose open reply is
// held, a close from another thread returns at once and the waiting call ends.
//   scripts/test-host.sh
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "../../kernel/gpu.h"
#include "../../kernel/gpu_link.h"
#include "../../kernel/shm.h"
#include "../../kernel/vm.h"

namespace idroid {
char g_exe_path[1024] = "gpulocktest";
uint32_t g_log_mask = 0;
void logf(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc(10, stderr);
}
[[noreturn]] void fatal(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc(10, stderr);
  abort();
}
namespace path {
const char* root() { return ""; }
const char* shm_dir() { return "/tmp"; }
}  // namespace path
namespace vm {
uint64_t allocate(uint64_t len, uint64_t, uint64_t, bool) {
  void* p = mmap(nullptr, len, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  return p == MAP_FAILED ? 0 : reinterpret_cast<uint64_t>(p);
}
void release(uint64_t addr, uint64_t len) { munmap(reinterpret_cast<void*>(addr), len); }
}  // namespace vm
namespace iosurface {
// No surface RAM: a surface block call is refused before it reaches the host.
bool pages_for_gpu(uint32_t, uint64_t, uint64_t, uint64_t*, uint64_t*) { return false; }
}  // namespace iosurface
namespace shm {
void* alloc(size_t n) { return calloc(1, n); }
void* alloc_raw(size_t n) { return calloc(1, n); }
void free(void*) {}
void zero(void*, size_t) {}
void Lock::lock() {
  while (s_.exchange(1, std::memory_order_acquire) != 0) {
  }
}
void Lock::unlock() { s_.store(0, std::memory_order_release); }
void wake_all(std::atomic<uint32_t>* word) { word->fetch_add(1, std::memory_order_release); }
void futex_wake_one(std::atomic<uint32_t>*) {}
void futex_wake_all(std::atomic<uint32_t>*) {}
bool wait(std::atomic<uint32_t>*, uint32_t, int64_t, bool*) { return true; }
void quiesce_others() {}
void reset_after_fork() {}
QuiesceGuard::QuiesceGuard() {}
QuiesceGuard::~QuiesceGuard() {}
}  // namespace shm
}  // namespace idroid

using namespace idroid;

namespace {

int failures;
void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

int64_t now_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool send_reply(int fd, const gpulink::Reply& rp, const void* extra, size_t extra_len, int pass_fd = -1) {
  iovec iov[2] = {{const_cast<gpulink::Reply*>(&rp), sizeof rp}, {const_cast<void*>(extra), extra_len}};
  msghdr msg{};
  msg.msg_iov = iov;
  msg.msg_iovlen = extra_len ? 2 : 1;
  alignas(cmsghdr) char cbuf[CMSG_SPACE(sizeof(int))];
  if (pass_fd >= 0) {
    memset(cbuf, 0, sizeof cbuf);
    msg.msg_control = cbuf;
    msg.msg_controllen = sizeof cbuf;
    cmsghdr* cm = CMSG_FIRSTHDR(&msg);
    cm->cmsg_level = SOL_SOCKET;
    cm->cmsg_type = SCM_RIGHTS;
    cm->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cm), &pass_fd, sizeof pass_fd);
  }
  ssize_t n;
  do n = sendmsg(fd, &msg, MSG_NOSIGNAL);
  while (n < 0 && errno == EINTR);
  return n == static_cast<ssize_t>(sizeof rp + extra_len);
}

// The device record (kernel/gpu.cpp's Record), then device info version 3 with the GPU
// host's row alignment, and no video caps.
struct Record {
  uint32_t magic, wire_version;
  uint64_t region_size, features, taken;
  uint32_t features_ext, device_info_size, video_caps_size, reserved;
};
static_assert(sizeof(Record) == 48);

struct MockHost {
  int listen_fd = -1;
  int region_fd = -1;
  std::string name;
  std::atomic<bool> open_seen{false};
  std::atomic<bool> stop{false};
  std::thread thread;

  void serve() {
    while (!stop.load()) {
      pollfd ready{listen_fd, POLLIN, 0};
      if (poll(&ready, 1, 50) <= 0) continue;
      int fd = accept4(listen_fd, nullptr, nullptr, SOCK_CLOEXEC);
      if (fd < 0) continue;
      std::thread([this, fd] { connection(fd); }).detach();
    }
  }

  void connection(int fd) {
    std::vector<uint8_t> buf(sizeof(gpulink::Request) + gpulink::kStructMax);
    while (true) {
      ssize_t n;
      do n = recv(fd, buf.data(), buf.size(), 0);
      while (n < 0 && errno == EINTR);
      if (n < static_cast<ssize_t>(sizeof(gpulink::Request))) break;
      gpulink::Request rq{};
      memcpy(&rq, buf.data(), sizeof rq);
      gpulink::Reply rp{};
      std::vector<uint8_t> payload;
      int pass_fd = -1;
      switch (rq.op) {
        case gpulink::kHello: {
          Record r{};
          r.magic = 0x56444749;  // IGDV
          r.wire_version = 3;
          r.region_size = 4ull << 20;
          r.device_info_size = 0x460;
          payload.assign(sizeof r + r.device_info_size, 0);
          memcpy(payload.data(), &r, sizeof r);
          uint32_t version = 3, rows = 64;
          memcpy(payload.data() + sizeof r, &version, sizeof version);
          memcpy(payload.data() + sizeof r + 0x454, &rows, sizeof rows);
          rp.struct_out_size = static_cast<uint32_t>(payload.size());
          break;
        }
        case gpulink::kOpen: {
          open_seen.store(true, std::memory_order_release);
          // Held until the test has measured its close: a handshake in flight.
          while (!stop.load() && !release_open.load(std::memory_order_acquire)) usleep(1000);
          rp.client = 1;
          rp.key = 2;
          pass_fd = region_fd;
          break;
        }
        default:
          break;
      }
      if (!send_reply(fd, rp, payload.data(), payload.size(), pass_fd)) break;
    }
    close(fd);
  }

  std::atomic<bool> release_open{false};
};

}  // namespace

int main() {
  MockHost host;
  host.region_fd = memfd_create("gpulocktest-region", MFD_CLOEXEC);
  if (host.region_fd < 0 || ftruncate(host.region_fd, 4ull << 20) != 0) return 1;
  host.listen_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
  char name[64];
  snprintf(name, sizeof name, "@yd7-gpulocktest-%d", static_cast<int>(getpid()));
  host.name = name;
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  memcpy(addr.sun_path, name, strlen(name));
  addr.sun_path[0] = 0;  // the abstract namespace
  const socklen_t len = offsetof(sockaddr_un, sun_path) + strlen(name);
  if (host.listen_fd < 0 || bind(host.listen_fd, reinterpret_cast<sockaddr*>(&addr), len) != 0 ||
      listen(host.listen_fd, 8) != 0)
    return 1;
  host.thread = std::thread([&] { host.serve(); });

  check(gpu::use_host(host.name.c_str()), "use_host adopts the mock device");
  check(gpu::open(gpu::kBundleClient) == 0, "open of the accelerator client");

  int32_t call_result = 0;
  int64_t call_done = 0;
  std::thread call([&] {
    std::vector<uint64_t> out;
    std::vector<uint8_t> struct_out;
    call_result = gpu::method(gpu::kBundleClient, 0x102 /* free */, {0}, "", 0, out, struct_out);
    call_done = now_ms();
  });
  // Lets the held handshake finish if the checks below cannot: a failure is a wrong
  // answer, not a test that hangs.
  std::atomic<bool> done{false};
  std::thread watchdog([&] {
    for (int i = 0; i < 2000 && !done.load(std::memory_order_acquire); ++i) usleep(1000);
    if (!done.load(std::memory_order_acquire)) host.release_open.store(true, std::memory_order_release);
  });
  const int64_t start = now_ms();
  while (!host.open_seen.load(std::memory_order_acquire) && now_ms() - start < 2000) usleep(1000);
  check(host.open_seen.load(), "the call is in its connection handshake");

  const int64_t before_close = now_ms();
  gpu::close(gpu::kBundleClient);
  const int64_t close_ms = now_ms() - before_close;
  check(close_ms < 500, "close is not held behind the handshake");

  // The close shut the handshake's connection down, so the call ends with it.
  while (!call_done && now_ms() - before_close < 1500) usleep(1000);
  check(call_done != 0 && call_done - before_close < 1200, "the call ends with the client's close");
  check(call_result == static_cast<int32_t>(0xE00002D8) /* NotReady */ ||
            call_result == static_cast<int32_t>(0xE00002CD) /* NotOpen */,
        "the call reports the closed client");

  done.store(true, std::memory_order_release);
  host.release_open.store(true, std::memory_order_release);
  watchdog.join();
  call.join();
  host.stop.store(true, std::memory_order_release);
  host.thread.join();
  close(host.listen_fd);
  close(host.region_fd);

  // Second test: shared-memory futex channel (gpulink::kShmChannel) round-trip + abort wakeup.
  {
    struct MockShmHost {
      int listen_fd = -1;
      int region_fd = -1;
      std::string name;
      std::atomic<bool> stop{false};
      std::atomic<int> shm_calls{0};
      std::atomic<int> socket_method_calls{0};
      std::atomic<bool> blocking_entered{false};
      std::atomic<bool> wait_woken{false};
      std::thread thread;

      void serve() {
        while (!stop.load()) {
          pollfd ready{listen_fd, POLLIN, 0};
          if (poll(&ready, 1, 50) <= 0) continue;
          int fd = accept4(listen_fd, nullptr, nullptr, SOCK_CLOEXEC);
          if (fd < 0) continue;
          std::thread([this, fd] { connection(fd); }).detach();
        }
      }

      void connection(int fd) {
        std::vector<uint8_t> buf(sizeof(gpulink::Request) + gpulink::kStructMax);
        gpulink::ShmChannel* ch = nullptr;
        uint32_t shm_seq = 0;
        while (true) {
          uint32_t next_seq = 0;
          gpulink::Request rq{};
          std::vector<uint8_t> in_bytes;
          if (ch) {
            if (!gpulink::shm_host_wait(ch, shm_seq, 50, [&] { return stop.load(); }, &next_seq)) break;
            rq = ch->req;
            if (rq.struct_in_size > gpulink::kStructMax) break;
            in_bytes.assign(ch->in_buf, ch->in_buf + rq.struct_in_size);
          } else {
            ssize_t n;
            do n = recv(fd, buf.data(), buf.size(), 0);
            while (n < 0 && errno == EINTR);
            if (n < static_cast<ssize_t>(sizeof(gpulink::Request))) break;
            memcpy(&rq, buf.data(), sizeof rq);
            if (sizeof rq + rq.struct_in_size <= static_cast<size_t>(n))
              in_bytes.assign(buf.data() + sizeof rq, buf.data() + sizeof rq + rq.struct_in_size);
          }
          gpulink::Reply rp{};
          std::vector<uint8_t> payload;
          int pass_fd = -1;
          bool close_pass_fd = false;
          gpulink::ShmChannel* new_ch = nullptr;
          switch (rq.op) {
            case gpulink::kHello: {
              Record r{};
              r.magic = 0x56444749;
              r.wire_version = 3;
              r.region_size = 4ull << 20;
              r.device_info_size = 0x460;
              payload.assign(sizeof r + r.device_info_size, 0);
              memcpy(payload.data(), &r, sizeof r);
              uint32_t version = 3, rows = 64;
              memcpy(payload.data() + sizeof r, &version, sizeof version);
              memcpy(payload.data() + sizeof r + 0x454, &rows, sizeof rows);
              rp.struct_out_size = static_cast<uint32_t>(payload.size());
              break;
            }
            case gpulink::kOpen:
            case gpulink::kAttach:
              rp.client = 2;
              rp.key = 3;
              if (rq.op == gpulink::kOpen) pass_fd = region_fd;
              break;
            case gpulink::kShmChannel: {
              int sfd = memfd_create("gpulocktest-shm", MFD_CLOEXEC);
              void* mapped = MAP_FAILED;
              if (sfd >= 0 && ftruncate(sfd, static_cast<off_t>(sizeof(gpulink::ShmChannel))) == 0)
                mapped = mmap(nullptr, sizeof(gpulink::ShmChannel), PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
              if (mapped == MAP_FAILED) {
                if (sfd >= 0) close(sfd);
                rp.result = static_cast<int32_t>(0xE00002BD);
                break;
              }
              new_ch = static_cast<gpulink::ShmChannel*>(mapped);
              gpulink::shm_init(new_ch);
              rp.scalars_out = 1;
              rp.out[0] = sizeof(gpulink::ShmChannel);
              pass_fd = sfd;
              close_pass_fd = true;
              break;
            }
            case gpulink::kMethod:
              if (ch) shm_calls.fetch_add(1, std::memory_order_relaxed);
              else socket_method_calls.fetch_add(1, std::memory_order_relaxed);
              if (rq.selector == 0x100) {
                rp.scalars_out = 5;
                rp.out[0] = 1;
                rp.out[1] = 1ULL << 40;
                rp.out[2] = 1ULL << 46;
              } else if (rq.selector == 0x101) {
                int bfd = memfd_create("gpulocktest-blk", MFD_CLOEXEC);
                if (bfd >= 0 && ftruncate(bfd, 65536) == 0) {
                  const char tag[] = "DMABUF01";
                  if (pwrite(bfd, tag, sizeof tag, 0) == static_cast<ssize_t>(sizeof tag)) {
                    rp.scalars_out = 1;
                    rp.out[0] = 0x10000;
                    rp.map_offset = 0x10000;
                    rp.map_size = 65536;
                    pass_fd = bfd;
                    close_pass_fd = true;
                  } else {
                    close(bfd);
                  }
                }
              } else if (rq.selector == 0x999) {
                rp.scalars_out = 1;
                rp.out[0] = rq.in[0] ^ 0x55u;
                payload = in_bytes;
                for (uint8_t& b : payload) b ^= 0x3cu;
                rp.struct_out_size = static_cast<uint32_t>(payload.size());
              } else if (rq.selector == 0x107) {
                blocking_entered.store(true, std::memory_order_release);
                if (ch) {
                  for (;;) {
                    uint32_t cur = ch->req_seq.load(std::memory_order_acquire);
                    if (cur & gpulink::kShmClosedBit) {
                      wait_woken.store(true, std::memory_order_release);
                      break;
                    }
                    if (stop.load()) break;
                    gpulink::shm_futex_wait(&ch->req_seq, cur, 500);
                  }
                }
                rp.result = static_cast<int32_t>(0xE00002CD);
              }
              break;
            default:
              break;
          }
          if (ch) {
            if (!gpulink::shm_host_reply(ch, shm_seq, next_seq, rp, payload.data(), rp.struct_out_size)) break;
            shm_seq = next_seq;
          } else {
            const bool sent = send_reply(fd, rp, payload.data(), payload.size(), pass_fd);
            if (close_pass_fd && pass_fd >= 0) close(pass_fd);
            if (!sent) break;
            if (new_ch) {
              ch = new_ch;
              shm_seq = 0;
            }
          }
        }
        if (ch) {
          gpulink::shm_close(ch);
          munmap(ch, sizeof(gpulink::ShmChannel));
        }
        close(fd);
      }
    };

    MockShmHost shm_host;
    shm_host.region_fd = memfd_create("gpulocktest-shm-region", MFD_CLOEXEC);
    if (shm_host.region_fd < 0 || ftruncate(shm_host.region_fd, 4ull << 20) != 0) return 1;
    shm_host.listen_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    char sname[64];
    snprintf(sname, sizeof sname, "@yd7-gpulocktest-shm-%d", static_cast<int>(getpid()));
    shm_host.name = sname;
    sockaddr_un saddr{};
    saddr.sun_family = AF_UNIX;
    memcpy(saddr.sun_path, sname, strlen(sname));
    saddr.sun_path[0] = 0;
    const socklen_t slen = offsetof(sockaddr_un, sun_path) + strlen(sname);
    if (shm_host.listen_fd < 0 || bind(shm_host.listen_fd, reinterpret_cast<sockaddr*>(&saddr), slen) != 0 ||
        listen(shm_host.listen_fd, 8) != 0)
      return 1;
    shm_host.thread = std::thread([&] { shm_host.serve(); });

    check(gpu::use_host(shm_host.name.c_str()), "use_host adopts the shm mock device");
    check(gpu::open(gpu::kBundleClient) == 0, "open of the shm accelerator client");

    std::vector<uint64_t> out(1, 0);
    std::vector<uint8_t> struct_out;
    const std::string ping = "ping-shm";
    int32_t mr = gpu::method(gpu::kBundleClient, 0x999, {0x1234}, ping, 64, out, struct_out);
    std::string expected_pong = ping;
    for (char& c : expected_pong) c = static_cast<char>(static_cast<uint8_t>(c) ^ 0x3cu);
    check(mr == 0 && out[0] == (0x1234u ^ 0x55u) &&
              std::string(struct_out.begin(), struct_out.end()) == expected_pong,
          "shm method round-trip with scalars and struct payload");
    check(shm_host.shm_calls.load() == 1 && shm_host.socket_method_calls.load() == 0,
          "method ran over shared-memory channel rather than socket");

    std::vector<uint64_t> octx(5, 0);
    std::vector<uint8_t> ostruct;
    check(gpu::method(gpu::kBundleClient, 0x100, {}, "", 0, octx, ostruct) == 0 && octx[3] != 0,
          "OpenContext allocates GPU window");
    std::vector<uint64_t> aout(1, 0);
    std::vector<uint8_t> astruct;
    check(gpu::method(gpu::kBundleClient, 0x101, {65536, 4096}, "", 0, aout, astruct) == 0,
          "Alloc receives per-block fd");
    char got_tag[9] = {};
    memcpy(got_tag, reinterpret_cast<const void*>(octx[3] + 0x10000), 8);
    check(strcmp(got_tag, "DMABUF01") == 0, "Alloc maps passed block fd at window + offset");
    check(shm_host.socket_method_calls.load() == 1, "Alloc ran over non-shm fd-passing connection");

    int32_t wait_result = 0;
    int64_t wait_done = 0;
    std::thread wait_call([&] {
      std::vector<uint64_t> wout(1, 0);
      std::vector<uint8_t> wstruct;
      wait_result = gpu::method(gpu::kBundleClient, 0x107, {0}, "", 0, wout, wstruct);
      wait_done = now_ms();
    });
    const int64_t wstart = now_ms();
    while (!shm_host.blocking_entered.load(std::memory_order_acquire) && now_ms() - wstart < 2000) usleep(1000);
    check(shm_host.blocking_entered.load(), "blocking shm call reached host");

    const int64_t before_shm_close = now_ms();
    gpu::close(gpu::kBundleClient);
    const int64_t shm_close_ms = now_ms() - before_shm_close;
    check(shm_close_ms < 500, "shm close is not held behind blocking call");

    while (!wait_done && now_ms() - before_shm_close < 1500) usleep(1000);
    check(wait_done != 0 && wait_done - before_shm_close < 1200, "blocking shm call ends with client close");
    check(wait_result == static_cast<int32_t>(0xE00002D8) /* NotReady */ ||
              wait_result == static_cast<int32_t>(0xE00002CD) /* NotOpen */ ||
              wait_result == static_cast<int32_t>(0xE00002EB) /* Aborted */,
          "blocking shm call reports closed/aborted status");
    const int64_t wake_start = now_ms();
    while (!shm_host.wait_woken.load(std::memory_order_acquire) && now_ms() - wake_start < 500) usleep(1000);
    check(shm_host.wait_woken.load(), "host shm_host_wait wakes immediately on close");

    wait_call.join();
    shm_host.stop.store(true, std::memory_order_release);
    shm_host.thread.join();
    close(shm_host.listen_fd);
    close(shm_host.region_fd);
  }
  printf("gpulocktest: %s\n", failures ? "FAILED" : "all ok");
  return failures ? 1 : 0;
}
