# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise async 4/0x8 SurfaceBlock release, release_loop, and DAG/race invariants."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / 'gpu/host/gpu-host.cpp').read_text()

FORBIDDEN_IN_BLOCK_RETURN_SLICES = (
    'surface_lock_',
    'surfaces_',
    'surfaces_by_offset_',
    'surface_returns_',
    'surface_returns_pending_',
    'kSurfaceTaken',
)


def slice_between(source, first, after):
    start = source.index(first)
    return source[start:source.index(after, start)]


def extract_balanced(source, start):
    opening = source.index('{', start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    if end < len(source) and source[end] == ';':
        end += 1
    return source[start:end]


def extract_by_regex(source, pattern, optional=False):
    m = re.search(pattern, source, re.M)
    if not m:
        if optional:
            return ''
        raise AssertionError(f'missing pattern: {pattern}')
    return extract_balanced(source, m.start())


def extract_line_by_regex(source, pattern):
    m = re.search(pattern, source, re.M)
    if not m:
        raise AssertionError(f'missing line: {pattern}')
    return m.group(0)


def build_harness(source):
    block_return_slice = slice_between(source, '  struct BlockReturn {', '  void release_loop()')
    deadline_slice = slice_between(source, '  struct BlockDeadline', '  // Reclaim detached pages')
    reclaim_slice = slice_between(source, '  void reclaim_block(', '  static bool in_blocks(')

    surface_block = extract_by_regex(source, r'^struct SurfaceBlock \{')
    surface_return = extract_by_regex(source, r'^  struct SurfaceReturn \{')
    k_surface_return_slots = extract_line_by_regex(
        source, r'^  static constexpr size_t kSurfaceReturnSlots = \d+;$')

    methods = '\n'.join([
        block_return_slice,
        '  std::array<BlockReturn, kReturnSlots> returns_{};',
        surface_return,
        k_surface_return_slots,
        '  std::array<SurfaceReturn, kSurfaceReturnSlots> surface_returns_{};',
        extract_by_regex(source, r'^  bool room_to_defer_surface\(', optional=True),
        extract_by_regex(source, r'^  size_t ready_surface_return\('),
        extract_by_regex(source, r'^  void pop_surface_return\('),
        extract_by_regex(source, r'^  void release_loop\('),
        deadline_slice,
        reclaim_slice,
        extract_by_regex(source, r'^  bool wait_for_blocks_with_surfaces\('),
        extract_by_regex(source, r'^  int32_t surface_let_go\('),
        extract_by_regex(source, r'^  void surface_drop\('),
        extract_by_regex(source, r'^  bool finish_surface_release\('),
        extract_by_regex(source, r'^  bool surface_release\('),
        extract_by_regex(source, r'^  void surfaces_release_unheld\('),
        extract_by_regex(source, r'^  void surface_let_go_all\('),
    ])

    methods = (methods
               .replace('std::mutex', 'TrackedMutex')
               .replace('std::condition_variable', 'std::condition_variable_any'))
    return PREAMBLE.replace('__SURFACE_BLOCK__', surface_block) + methods + TESTS


PREAMBLE = r'''
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <pthread.h>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gpu/host/surface_writes.hpp"

using idroid::SurfaceWrites;

#define VERBOSE(...) ((void)0)

constexpr int32_t kIOReturnSuccess = 0;
constexpr int32_t kIOReturnBadArgument = static_cast<int32_t>(0xE00002C2);
constexpr uint32_t RGFX_EVT_COMPLETE = 1;
constexpr uint32_t RGFX_STATUS_OK = 0;
constexpr uint32_t RGFX_STATUS_REFUSED = 3;
constexpr uint32_t RGFX_CMD_BLOCK_RELEASE = 10;
constexpr uint32_t RGFX_CMD_BLOCK_UNSHARE = 11;

constexpr uint64_t kSurfaceTotal = 0x5000;
constexpr uint64_t kSurfaceTaken = 0x8000;
constexpr uint64_t kSurfaceClientsAt = 12;

struct RgfxMsgHeader { uint32_t type = 0; };
struct RgfxBlockRelease { RgfxMsgHeader header; uint32_t context = 0; uint64_t offset = 0; uint64_t size = 0; };
struct RgfxBlockGrant { RgfxMsgHeader header; uint32_t context = 0; uint64_t offset = 0; uint64_t size = 0; };

struct ControlMessage {
  uint32_t type = 0;
  uint32_t context = 0;
  uint64_t offset = 0;
  uint64_t size = 0;
};

template <typename T>
ControlMessage bytes_of(const T& msg) {
  return {msg.header.type, msg.context, msg.offset, msg.size};
}

void store32(volatile uint8_t* p, uint32_t v) {
  *reinterpret_cast<volatile uint32_t*>(p) = v;
}

uint32_t load32(const volatile uint8_t* p) {
  return *reinterpret_cast<const volatile uint32_t*>(p);
}

enum class LockKind { kSurface, kBlocks, kPost, kMain };

struct ThreadLocks {
  int surface = 0;
  int blocks = 0;
  int post = 0;
  int main = 0;
};

inline thread_local ThreadLocks g_locks;

struct TrackedMutex {
  std::mutex m;
  LockKind kind;
  explicit TrackedMutex(LockKind k) : kind(k) {}

  void lock() {
    switch (kind) {
      case LockKind::kSurface:
        assert(g_locks.surface == 0 && g_locks.blocks == 0 && g_locks.post == 0 && g_locks.main == 0 &&
               "DAG violation acquiring surface_lock_");
        break;
      case LockKind::kBlocks:
        assert(g_locks.blocks == 0 && g_locks.surface == 0 && g_locks.post == 0 && g_locks.main == 0 &&
               "DAG violation acquiring blocks_lock_");
        break;
      case LockKind::kPost:
        assert(g_locks.post == 0 && g_locks.blocks == 0 && g_locks.main == 0 &&
               "DAG violation acquiring post_lock_");
        break;
      case LockKind::kMain:
        assert(g_locks.main == 0 && g_locks.surface == 0 &&
               "DAG violation acquiring lock_");
        break;
    }
    m.lock();
    switch (kind) {
      case LockKind::kSurface: ++g_locks.surface; break;
      case LockKind::kBlocks: ++g_locks.blocks; break;
      case LockKind::kPost: ++g_locks.post; break;
      case LockKind::kMain: ++g_locks.main; break;
    }
  }

  void unlock() {
    switch (kind) {
      case LockKind::kSurface: assert(g_locks.surface == 1); --g_locks.surface; break;
      case LockKind::kBlocks: assert(g_locks.blocks == 1); --g_locks.blocks; break;
      case LockKind::kPost: assert(g_locks.post == 1); --g_locks.post; break;
      case LockKind::kMain: assert(g_locks.main == 1); --g_locks.main; break;
    }
    m.unlock();
  }
};

inline void assert_no_locks_held() {
  assert(g_locks.surface == 0 && g_locks.blocks == 0 && g_locks.post == 0 && g_locks.main == 0 &&
         "no host mutex may be held across wait/present_none/zero_block");
}

struct Client {
  uint64_t id = 1;
  uint32_t context = 1;
  unsigned calls = 0;
  bool closed = false;
  std::condition_variable_any wakes_changed;
  Client() = default;
  Client(uint64_t i, uint32_t ctx) : id(i), context(ctx) {}
};

__SURFACE_BLOCK__

struct Host {
  struct Waiter {
    bool done = false;
    uint32_t status = RGFX_STATUS_OK;
    std::vector<uint8_t> reply;
    std::condition_variable_any changed;
  };

  TrackedMutex lock_{LockKind::kMain};
  TrackedMutex blocks_lock_{LockKind::kBlocks};
  TrackedMutex post_lock_{LockKind::kPost};
  TrackedMutex surface_lock_{LockKind::kSurface};
  std::condition_variable_any blocks_changed_;
  std::condition_variable_any returns_changed_;
  std::condition_variable_any surface_changed_;

  std::map<uint64_t, Waiter> waiters_;
  std::map<uint64_t, uint64_t> free_;
  size_t returns_count_ = 0;
  size_t surface_returns_count_ = 0;
  uint32_t surface_returns_pending_ = 0;
  unsigned reclaiming_ = 0;
  size_t surface_retire_waiters_ = 0;
  bool surfaces_in_place_ = true;

  std::map<uint32_t, SurfaceBlock> surfaces_;
  std::unordered_map<uint64_t, SurfaceBlock*> surfaces_by_offset_;
  SurfaceWrites surface_writes_;
  std::vector<uint8_t> region_buf_ = std::vector<uint8_t>(256 * 1024, 0);
  uint8_t* region_ = region_buf_.data();

  struct PostedCmd {
    uint64_t seqno;
    ControlMessage msg;
    uint32_t reply_type;
  };
  std::mutex mock_lock_;
  std::vector<PostedCmd> posted_cmds;
  std::vector<std::pair<std::string, uint64_t>> present_none_calls;
  std::vector<std::pair<uint64_t, uint64_t>> zeroed_blocks;
  std::vector<std::string> says;
  std::atomic<size_t> posted_count{0};
  uint64_t next_seqno = 0;
  std::atomic<uint32_t> auto_reply_status{UINT32_MAX};  // UINT32_MAX = manual reply

  static uint32_t status_of(const std::vector<uint8_t>& reply) {
    if (reply.size() < sizeof(uint32_t)) return RGFX_STATUS_REFUSED;
    uint32_t s = 0;
    std::memcpy(&s, reply.data(), sizeof s);
    return s;
  }

  static std::vector<uint8_t> make_reply(uint32_t status) {
    std::vector<uint8_t> out(sizeof(uint32_t));
    std::memcpy(out.data(), &status, sizeof status);
    return out;
  }

  uint64_t submit_control(ControlMessage msg, uint32_t reply_type) {
    assert(g_locks.post == 1 && g_locks.blocks == 0);
    if (msg.type == RGFX_CMD_BLOCK_RELEASE) assert(g_locks.surface == 0);
    const uint64_t seqno = ++next_seqno;
    if (reply_type != 0) {
      std::lock_guard<TrackedMutex> hold(lock_);
      Waiter& w = waiters_[seqno];
      uint32_t auto_s = auto_reply_status.load(std::memory_order_acquire);
      if (auto_s != UINT32_MAX) {
        w.status = auto_s;
        w.reply = make_reply(auto_s);
        w.done = true;
      }
    }
    {
      std::lock_guard<std::mutex> m(mock_lock_);
      posted_cmds.push_back({seqno, msg, reply_type});
    }
    posted_count.fetch_add(1, std::memory_order_release);
    return seqno;
  }

  void answer_control(uint64_t seqno, uint32_t status) {
    {
      std::lock_guard<TrackedMutex> hold(lock_);
      auto it = waiters_.find(seqno);
      assert(it != waiters_.end());
      it->second.status = status;
      it->second.reply = make_reply(status);
      it->second.done = true;
      it->second.changed.notify_all();
    }
    returns_changed_.notify_one();
  }

  template <typename Gone>
  int32_t await_control(uint64_t seqno, std::vector<uint8_t>* reply, const std::atomic<bool>*, Gone gone) {
    assert_no_locks_held();
    std::unique_lock<TrackedMutex> hold(lock_);
    auto it = waiters_.find(seqno);
    assert(it != waiters_.end());
    while (!it->second.done) {
      if (it->second.changed.wait_for(hold, std::chrono::milliseconds(200), [&] { return it->second.done; }))
        break;
      hold.unlock();
      if (gone()) {
        hold.lock();
        waiters_.erase(it);
        return -1;
      }
      hold.lock();
    }
    if (reply) *reply = std::move(it->second.reply);
    waiters_.erase(it);
    return kIOReturnSuccess;
  }

  template <typename Gone>
  int32_t post(ControlMessage msg, uint32_t reply_type, std::vector<uint8_t>* reply, std::nullptr_t, Gone gone) {
    uint64_t seqno = 0;
    {
      std::lock_guard<TrackedMutex> posting(post_lock_);
      seqno = submit_control(msg, reply_type);
    }
    return reply_type ? await_control(seqno, reply, nullptr, gone) : kIOReturnSuccess;
  }

  int32_t post(ControlMessage msg, uint32_t reply_type = 0, std::vector<uint8_t>* reply = nullptr) {
    return post(msg, reply_type, reply, nullptr, [] { return false; });
  }

  bool present_none(const char* why, uint64_t offset = 0) {
    assert_no_locks_held();
    std::lock_guard<TrackedMutex> hold(lock_);
    present_none_calls.push_back({why, offset});
    return true;
  }

  void zero_block(uint64_t offset, uint64_t bytes) {
    assert_no_locks_held();
    std::lock_guard<std::mutex> m(mock_lock_);
    zeroed_blocks.push_back({offset, bytes});
  }

  void say(const char* fmt, ...) {
    std::lock_guard<std::mutex> m(mock_lock_);
    says.emplace_back(fmt);
  }
'''

TESTS = r'''
};

static SurfaceBlock make_surface(Host& h, uint32_t sid, uint64_t offset,
                                 std::initializer_list<std::pair<uint64_t, int>> holders) {
  SurfaceBlock b;
  b.surface = sid;
  b.offset = offset;
  b.size = 0x4000;
  b.making = false;
  for (auto [cid, cnt] : holders) b.holds[cid] = cnt;
  auto [it, ok] = h.surfaces_.emplace(sid, std::move(b));
  assert(ok);
  h.surfaces_by_offset_[offset] = &it->second;
  return it->second;
}

// 1. First drop of multi-holder sends BLOCK_UNSHARE and never enqueues SurfaceReturn.
void test_multi_holder_unshare() {
  Host h;
  h.free_[0x100000] = 64 * 1024 * 1024;
  Client a{1, 10}, b{2, 20};
  make_surface(h, 1, 0x1000, {{a.id, 1}, {b.id, 1}});
  assert(h.surface_let_go(a, 0x1000) == kIOReturnSuccess);

  assert(h.posted_cmds.size() == 1);
  assert(h.posted_cmds[0].msg.type == RGFX_CMD_BLOCK_UNSHARE);
  assert(h.posted_cmds[0].reply_type == 0);
  assert(load32(h.region_ + 0x1000 + kSurfaceClientsAt) == 1);
  assert(h.surface_returns_count_ == 0 && h.surface_returns_pending_ == 0 && a.calls == 0);
  assert(h.surfaces_.at(1).releasing == false);
  assert(h.surfaces_.at(1).holds.size() == 1 && h.surfaces_.at(1).holds.count(b.id) == 1);
}

// 2 & 3. Last drop sync-waits, submits BLOCK_RELEASE before return, returns immediately,
// and release_loop finishes reclamation only on RGFX_STATUS_OK.
void test_async_drop_and_ok_completion() {
  Host* hp = new Host();
  Host& h = *hp;
  h.free_[0x100000] = 64 * 1024 * 1024;
  std::thread worker([&] { h.release_loop(); });

  Client c{1, 11};
  make_surface(h, 42, 0x4000, {{c.id, 1}});
  h.surface_writes_.add(h.surfaces_.at(42).writes, 99, 5);
  h.surfaces_.at(42).syncing = true;

  std::atomic<bool> drop_returned{false};
  std::thread dropper([&] {
    assert(h.surface_let_go(c, 0x4000) == kIOReturnSuccess);
    drop_returned.store(true, std::memory_order_release);
  });

  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  assert(!drop_returned.load(std::memory_order_acquire) && "surface_drop must wait for b.syncing");
  {
    std::lock_guard<TrackedMutex> hold(h.surface_lock_);
    h.surfaces_.at(42).syncing = false;
  }
  h.surface_changed_.notify_all();
  dropper.join();

  // Returned immediately without waiting for device reply, but BLOCK_RELEASE is already posted.
  assert(h.posted_cmds.size() == 1);
  const uint64_t seq = h.posted_cmds[0].seqno;
  assert(h.posted_cmds[0].msg.type == RGFX_CMD_BLOCK_RELEASE);
  assert(h.posted_cmds[0].msg.context == c.context && h.posted_cmds[0].msg.offset == 0x4000);
  assert(h.posted_cmds[0].reply_type == RGFX_EVT_COMPLETE);
  assert(h.surfaces_.count(42) == 1 && h.surfaces_.at(42).releasing == true);
  assert(h.surfaces_by_offset_.count(0x4000) == 1);
  assert(h.surface_returns_count_ == 1 && h.surface_returns_pending_ == 1 && c.calls == 1);
  assert(h.zeroed_blocks.empty() && h.free_.count(0x4000) == 0 && "no reclaim before RGFX_STATUS_OK");

  // Concurrently wait on surface_changed_ (simulating kSurfaceGone / surface_block reuse).
  std::atomic<bool> waiter_woke{false};
  std::thread gone_waiter([&] {
    std::unique_lock<TrackedMutex> hold(h.surface_lock_);
    h.surface_changed_.wait(hold, [&] { return h.surfaces_.count(42) == 0; });
    waiter_woke.store(true, std::memory_order_release);
  });

  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  assert(!waiter_woke.load(std::memory_order_acquire));

  h.answer_control(seq, RGFX_STATUS_OK);
  gone_waiter.join();

  // Wait for pop_surface_return to clear c.calls and surface_returns_pending_.
  {
    std::unique_lock<TrackedMutex> hold(h.lock_);
    c.closed = true;
    c.wakes_changed.wait(hold, [&] { return c.calls == 0; });
  }
  assert(h.surfaces_.empty() && h.surfaces_by_offset_.empty());
  assert(h.surface_returns_count_ == 0 && h.surface_returns_pending_ == 0);
  assert(h.zeroed_blocks.size() == 1 && h.zeroed_blocks[0].first == 0x4000 &&
         h.zeroed_blocks[0].second == kSurfaceTaken);
  assert(h.free_.at(0x4000) == kSurfaceTaken);

  worker.detach();
}

// 4. RGFX_STATUS_REFUSED keeps block, clears releasing, and surfaces_release_unheld
// waits on b.releasing so concurrent CONTEXT_CLOSE(B) never leaks the unheld surface.
void test_refused_and_unheld_race() {
  Host* hp = new Host();
  Host& h = *hp;
  h.free_[0x100000] = 64 * 1024 * 1024;
  std::thread worker([&] { h.release_loop(); });

  Client a{1, 10}, b{2, 20};
  make_surface(h, 77, 0x8000, {{a.id, 1}});
  assert(h.surface_let_go(a, 0x8000) == kIOReturnSuccess);
  assert(h.surface_returns_count_ == 1 && h.surfaces_.at(77).releasing == true);
  const uint64_t seq_refused = h.posted_cmds[0].seqno;

  // Client B starts close_context(B) -> surfaces_release_unheld(B) BEFORE block_worker_
  // processes RGFX_STATUS_REFUSED. Next auto-reply for B's retry is RGFX_STATUS_OK.
  std::atomic<bool> unheld_done{false};
  std::thread closer_b([&] {
    h.surfaces_release_unheld(b);
    unheld_done.store(true, std::memory_order_release);
  });

  // Wait until closer_b enters surface_retire_waiters_ waiting on b.releasing.
  for (int i = 0; i < 100; ++i) {
    {
      std::lock_guard<TrackedMutex> hold(h.surface_lock_);
      if (h.surface_retire_waiters_ > 0) break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  assert(!unheld_done.load(std::memory_order_acquire) &&
         "unheld surface must never be skipped/leaked");

  // Prepare auto OK for B's retry, then deliver REFUSED for A's in-flight release.
  h.auto_reply_status.store(RGFX_STATUS_OK, std::memory_order_release);
  h.answer_control(seq_refused, RGFX_STATUS_REFUSED);
  closer_b.join();

  assert(h.surfaces_.empty() && h.surfaces_by_offset_.empty() &&
         "unheld surface must never be skipped/leaked across concurrent REFUSED");
  assert(h.zeroed_blocks.size() == 1 && h.zeroed_blocks[0].first == 0x8000);
  assert(h.free_.at(0x8000) == kSurfaceTaken);
  assert(h.posted_cmds.size() == 2 && h.posted_cmds[1].msg.context == b.context);
  for (int i = 0; i < 100; ++i) {
    {
      std::lock_guard<TrackedMutex> hold(h.lock_);
      if (h.surface_returns_count_ == 0 && a.calls == 0) break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  assert(h.surface_returns_count_ == 0 && h.surface_returns_pending_ == 0 && a.calls == 0);

  worker.detach();
}

// 5. 200ms timeout in release_loop calls present_none for all unasked SurfaceReturns
// (including non-[0] entries and while returns_[0] is also waiting), once per entry.
void test_timeout_present_none_all_slots() {
  Host* hp = new Host();
  Host& h = *hp;
  h.free_[0x100000] = 64 * 1024 * 1024;
  std::thread worker([&] { h.release_loop(); });

  Client c{1, 30};
  // Place a pending BlockReturn at returns_[0] too, so SurfaceReturns are not first overall.
  {
    std::lock_guard<TrackedMutex> posting(h.post_lock_);
    uint64_t bseq = h.submit_control({RGFX_CMD_BLOCK_RELEASE, c.context, 0x1000, 0x400000}, RGFX_EVT_COMPLETE);
    std::lock_guard<TrackedMutex> hold(h.lock_);
    h.returns_[0] = {&c, bseq, 0x1000, 0x400000};
    h.returns_count_ = 1;
    ++c.calls;
  }

  make_surface(h, 1, 0x10000, {{c.id, 1}});
  make_surface(h, 2, 0x20000, {{c.id, 1}});
  assert(h.surface_let_go(c, 0x10000) == kIOReturnSuccess);
  assert(h.surface_let_go(c, 0x20000) == kIOReturnSuccess);
  assert(h.surface_returns_count_ == 2);

  // Wait > 250ms for first 200ms timeout wave, then > 250ms more to verify asked==true prevents repeats.
  std::this_thread::sleep_for(std::chrono::milliseconds(480));
  {
    std::lock_guard<TrackedMutex> hold(h.lock_);
    int s1 = 0, s2 = 0;
    for (const auto& [why, off] : h.present_none_calls) {
      if (off == 0x10000) ++s1;
      if (off == 0x20000) ++s2;
    }
    assert(s1 == 1 && s2 == 1 && "present_none must fire exactly once for every waiting SurfaceReturn");
  }

  h.answer_control(h.returns_[0].seqno, RGFX_STATUS_OK);
  h.answer_control(h.posted_cmds[1].seqno, RGFX_STATUS_OK);
  h.answer_control(h.posted_cmds[2].seqno, RGFX_STATUS_OK);
  for (int i = 0; i < 100; ++i) {
    {
      std::lock_guard<TrackedMutex> hold(h.lock_);
      if (c.calls == 0 && h.returns_count_ == 0 && h.surface_returns_count_ == 0) break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  assert(c.calls == 0 && h.surface_returns_count_ == 0 && h.surface_returns_pending_ == 0);

  worker.detach();
}

// 6. Sync fallbacks (closed, let_go_all, 64-slot full, low free_) and wait_for_blocks_with_surfaces.
void test_fallbacks_and_bounded_alloc_wait() {
  // 6a. c.closed == true (and surface_let_go_all) runs synchronous fallback.
  {
    Host h;
    h.free_[0x100000] = 64 * 1024 * 1024;
    h.auto_reply_status.store(RGFX_STATUS_OK, std::memory_order_release);
    Client c{1, 40};
    c.closed = true;
    make_surface(h, 5, 0x30000, {{c.id, 1}});
    make_surface(h, 6, 0x40000, {{c.id, 1}});
    h.surface_let_go_all(c);
    assert(h.surface_returns_count_ == 0 && h.surface_returns_pending_ == 0 && c.calls == 0);
    assert(h.surfaces_.empty() && h.zeroed_blocks.size() == 2);
  }

  // 6b. Low free_ (< 4 MiB) falls back synchronously.
  {
    Host h;
    h.free_[0x100000] = (1 << 20);  // 1 MiB < kDeferredBlock (4 MiB)
    h.auto_reply_status.store(RGFX_STATUS_OK, std::memory_order_release);
    Client c{1, 41};
    make_surface(h, 7, 0x50000, {{c.id, 1}});
    assert(h.surface_let_go(c, 0x50000) == kIOReturnSuccess);
    assert(h.surface_returns_count_ == 0 && h.surface_returns_pending_ == 0 && c.calls == 0);
    assert(h.surfaces_.empty() && h.zeroed_blocks.size() == 1);
  }

  // 6c. 64-slot saturation falls back synchronously on the 65th drop, then wait_for_blocks_with_surfaces
  // waits when surface_returns_pending_ > 0 and wakes on pop_surface_return.
  {
    Host* hp = new Host();
    Host& h = *hp;
    h.free_[0x1000000] = 64 * 1024 * 1024;
    std::thread worker([&] { h.release_loop(); });

    Client c{1, 42};
    for (uint32_t i = 1; i <= Host::kSurfaceReturnSlots; ++i) {
      const uint64_t off = static_cast<uint64_t>(i) * 0x10000;
      make_surface(h, i, off, {{c.id, 1}});
      assert(h.surface_let_go(c, off) == kIOReturnSuccess);
    }
    assert(h.surface_returns_count_ == Host::kSurfaceReturnSlots);
    assert(h.surface_returns_pending_ == Host::kSurfaceReturnSlots);
    assert(c.calls == Host::kSurfaceReturnSlots);

    // 65th surface drops synchronously once its own reply completes.
    const uint64_t off65 = 65ull * 0x10000;
    make_surface(h, 65, off65, {{c.id, 1}});
    std::thread sync_drop([&] {
      assert(h.surface_let_go(c, off65) == kIOReturnSuccess);
    });
    for (int i = 0; i < 100; ++i) {
      if (h.posted_count.load(std::memory_order_acquire) >= 65) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(h.posted_count.load(std::memory_order_acquire) == 65);
    uint64_t seq65 = 0;
    {
      std::lock_guard<std::mutex> m(h.mock_lock_);
      seq65 = h.posted_cmds[64].seqno;
    }
    h.answer_control(seq65, RGFX_STATUS_OK);
    sync_drop.join();
    assert(h.surfaces_.count(65) == 0 && h.zeroed_blocks.size() == 1);

    // wait_for_blocks_with_surfaces returns true while waiting on surface_returns_pending_,
    // wakes promptly when slots drain, and returns false immediately when pending == 0.
    {
      std::unique_lock<TrackedMutex> blocks(h.blocks_lock_);
      Host::BlockDeadline d{};
      std::thread drainer([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        for (size_t i = 0; i < Host::kSurfaceReturnSlots; ++i)
          h.answer_control(h.posted_cmds[i].seqno, RGFX_STATUS_OK);
      });
      assert(h.wait_for_blocks_with_surfaces(blocks, d, &c, kSurfaceTaken, 0x4000));
      drainer.join();
    }
    for (int i = 0; i < 200; ++i) {
      {
        std::lock_guard<TrackedMutex> hold(h.lock_);
        if (h.surface_returns_count_ == 0 && c.calls == 0) break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(h.surface_returns_count_ == 0 && h.surface_returns_pending_ == 0 && c.calls == 0);
    {
      std::unique_lock<TrackedMutex> blocks(h.blocks_lock_);
      Host::BlockDeadline d{};
      assert(!h.wait_for_blocks_with_surfaces(blocks, d, &c, kSurfaceTaken, 0x4000));
    }

    worker.detach();
  }
}

int main() {
  test_multi_holder_unshare();
  test_async_drop_and_ok_completion();
  test_refused_and_unheld_race();
  test_timeout_present_none_all_slots();
  test_fallbacks_and_bounded_alloc_wait();
  return 0;
}
'''


class SurfaceReleaseTest(unittest.TestCase):
    def compile_and_run(self, source, negative=False):
        code = build_harness(source)
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'surface-release'
            subprocess.run(
                [os.environ.get('CXX', 'c++'), '-std=gnu++17', '-O1', '-UNDEBUG', '-pthread',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-parameter',
                 '-I', str(ROOT), '-x', 'c++', '-', '-o', binary],
                input=code, text=True, check=True, timeout=60,
            )
            res = subprocess.run(
                [binary], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=15
            )
            if negative:
                self.assertNotEqual(res.returncode, 0, res.stdout)
                self.assertIn('unheld surface must never be skipped/leaked', res.stdout)
            else:
                self.assertEqual(res.returncode, 0, res.stdout)

    def test_block_return_slices_remain_isolated(self):
        s1 = slice_between(SOURCE, '  struct BlockReturn {', '  void release_loop()')
        s2 = slice_between(SOURCE, '  struct BlockDeadline', '  // Reclaim detached pages')
        s3 = slice_between(SOURCE, '  void reclaim_block(', '  static bool in_blocks(')
        for idx, s in enumerate((s1, s2, s3), 1):
            for sym in FORBIDDEN_IN_BLOCK_RETURN_SLICES:
                self.assertIsNone(
                    re.search(rf'\b{re.escape(sym)}\b', s),
                    f'slice {idx} must not reference {sym}',
                )

    def test_async_surface_release_and_invariants(self):
        self.compile_and_run(SOURCE)

    def test_missing_releasing_wait_in_unheld_is_detected(self):
        unheld = extract_by_regex(SOURCE, r'^  void surfaces_release_unheld\(')
        m = re.search(r'if\s*\(\s*(?:b\.syncing\s*\|\|\s*b\.releasing|b\.releasing\s*\|\|\s*b\.syncing)\s*\)', unheld)
        self.assertIsNotNone(m, 'surfaces_release_unheld must wait on b.releasing')
        mutated_unheld = (
            unheld
            .replace('if (b.making || !b.holds.empty()) {', 'if (b.making || b.releasing || !b.holds.empty()) {', 1)
            .replace(m.group(0), 'if (b.syncing)', 1)
        )
        mutated = SOURCE.replace(unheld, mutated_unheld, 1)
        self.compile_and_run(mutated, negative=True)


if __name__ == '__main__':
    unittest.main()
