// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of PendingPresents invariants and DisplayPace in-flight present backpressure:
// depth capping (N=2, N=3, disabled=0, guest_period_ns==0), 60 Hz pacing + backpressure,
// 120 Hz recovery while backpressured, step-2 defer_release re-check race, lifecycle
// deadlock prevention (hide/showing=0, disconnect, begin_unname/end_unname, stop,
// refused/timed_out + early-acquire races), and multi-threaded stress.
//   scripts/test-host.sh
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "../../gpu/host/display_pace.hpp"

namespace {

constexpr int64_t k120Hz = 8333333;
constexpr int64_t k60Hz = 16666666;
constexpr int64_t kLongCapNs = 400000000;

int failures;

void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

int64_t ms_since(std::chrono::steady_clock::time_point start) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - start)
      .count();
}

struct Sink {
  std::mutex lock;
  std::condition_variable cv;
  bool block_first = false;
  bool entered_blocked = false;
  bool allow_unblock = false;
  DisplayPace* set_inflight_on_first_pace = nullptr;
  size_t set_inflight_on_first_value = 0;

  struct Event {
    uint64_t name;
    uint64_t value;
    std::chrono::steady_clock::time_point at;
  };
  std::vector<Event> events;

  static void on_release(void* ctx, uint64_t name, uint64_t value) {
    static_cast<Sink*>(ctx)->record(name, value);
  }

  void record(uint64_t name, uint64_t value) {
    DisplayPace* hook_pace = nullptr;
    size_t hook_inflight = 0;
    {
      std::unique_lock<std::mutex> hold(lock);
      if (block_first) {
        block_first = false;
        entered_blocked = true;
        cv.notify_all();
        cv.wait(hold, [&] { return allow_unblock; });
      }
      if (set_inflight_on_first_pace) {
        hook_pace = set_inflight_on_first_pace;
        hook_inflight = set_inflight_on_first_value;
        set_inflight_on_first_pace = nullptr;
      }
      events.push_back({name, value, std::chrono::steady_clock::now()});
      cv.notify_all();
    }
    if (hook_pace) hook_pace->set_inflight(hook_inflight);
  }

  bool wait_count(size_t n, int timeout_ms = 500) {
    std::unique_lock<std::mutex> hold(lock);
    return cv.wait_for(hold, std::chrono::milliseconds(timeout_ms),
                       [&] { return events.size() >= n; });
  }

  bool wait_blocked(int timeout_ms = 500) {
    std::unique_lock<std::mutex> hold(lock);
    return cv.wait_for(hold, std::chrono::milliseconds(timeout_ms),
                       [&] { return entered_blocked; });
  }

  void unblock() {
    {
      std::lock_guard<std::mutex> hold(lock);
      allow_unblock = true;
    }
    cv.notify_all();
  }

  size_t count() {
    std::lock_guard<std::mutex> hold(lock);
    return events.size();
  }

  std::vector<Event> snapshot() {
    std::lock_guard<std::mutex> hold(lock);
    return events;
  }

  void clear() {
    std::lock_guard<std::mutex> hold(lock);
    events.clear();
    block_first = false;
    entered_blocked = false;
    allow_unblock = false;
    set_inflight_on_first_pace = nullptr;
    set_inflight_on_first_value = 0;
  }
};

// Group 1: PendingPresents invariants & races.
void test_pending_presents_invariants() {
  // Normal posted -> drawn -> acquired lifecycle (swap != 0 and swap == 0).
  {
    PendingPresents pp;
    check(pp.active() == 0 && pp.size() == 0, "PendingPresents starts empty");

    pp.posted(101);
    check(pp.active() == 1 && pp.size() == 1, "posted(101) activates one entry");
    pp.drawn(101);
    check(pp.active() == 1 && pp.size() == 1, "drawn(101) keeps entry active until acquired");
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0, "acquired() retires swap 101");

    pp.posted(0);
    pp.posted(0);
    check(pp.active() == 2 && pp.size() == 2, "two swap==0 presents tracked independently");
    pp.drawn(0);
    pp.drawn(0);
    check(pp.active() == 2 && pp.size() == 2, "drawn(0) marks undrawn entries without retiring");
    pp.acquired();
    check(pp.active() == 1 && pp.size() == 1, "first acquired() retires one swap==0 entry");
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0, "second acquired() retires remaining swap==0 entry");
  }

  // Out-of-order posted -> acquired -> drawn (image_available before note_drawn).
  {
    PendingPresents pp;
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0, "acquired() on empty queue does not underflow");

    pp.posted(201);
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0, "early acquired() retires swap 201");
    pp.drawn(201);
    check(pp.active() == 0 && pp.size() == 0, "late drawn(201) after acquired() is a safe no-op");

    pp.posted(0);
    pp.acquired();
    pp.drawn(0);
    check(pp.active() == 0 && pp.size() == 0, "early acquired() + late drawn(0) leaves zero leak");

    pp.posted(202);
    pp.posted(203);
    pp.acquired();
    pp.drawn(202);
    check(pp.active() == 1 && pp.size() == 1,
          "late drawn(202) after early acquired(202) does not disturb pending 203");
    pp.drawn(203);
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0, "203 retires cleanly after 202 race");
  }

  // refused() and timed_out() with swap != 0 and swap == 0.
  {
    PendingPresents pp;
    pp.refused(999);
    pp.timed_out(999);
    check(pp.active() == 0 && pp.size() == 0, "refused/timed_out on empty queue do not underflow");

    pp.posted(301);
    pp.posted(302);
    pp.refused(301);
    check(pp.active() == 1 && pp.size() == 1, "refused(301) removes 301 and decrements active");
    pp.refused(301);
    check(pp.active() == 1 && pp.size() == 1, "duplicate refused(301) is a no-op");
    pp.refused(302);
    check(pp.active() == 0 && pp.size() == 0, "refused(302) drains remaining entry");

    // For swap == 0, refused(0) skips already-drawn entries and matches !drawn && !timed_out.
    pp.posted(0);
    pp.posted(0);
    pp.drawn(0);  // marks back entry drawn
    pp.refused(0);
    check(pp.active() == 1 && pp.size() == 1, "refused(0) removes undrawn swap==0 entry");
    pp.refused(0);
    check(pp.active() == 1 && pp.size() == 1, "refused(0) does not remove already-drawn entry");
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0, "drawn swap==0 entry retires on acquired()");

    // timed_out(swap != 0) and idempotency + drawn-entry guard.
    pp.posted(401);
    pp.timed_out(401);
    check(pp.active() == 0 && pp.size() == 1, "timed_out(401) drops active to 0 while keeping entry");
    pp.timed_out(401);
    check(pp.active() == 0 && pp.size() == 1, "duplicate timed_out(401) does not underflow");
    pp.refused(401);
    check(pp.active() == 0 && pp.size() == 0,
          "refused(401) after timed_out(401) erases entry without double-decrement");

    pp.posted(402);
    pp.drawn(402);
    pp.timed_out(402);
    check(pp.active() == 1 && pp.size() == 1, "timed_out(402) ignores already-drawn entry");
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0, "drawn 402 still retires cleanly");

    // timed_out(0) decrements once per undrawn untimed_out entry.
    pp.posted(0);
    pp.posted(0);
    pp.timed_out(0);
    check(pp.active() == 1 && pp.size() == 2, "first timed_out(0) marks back entry");
    pp.timed_out(0);
    check(pp.active() == 0 && pp.size() == 2, "second timed_out(0) marks front entry");
    pp.timed_out(0);
    check(pp.active() == 0 && pp.size() == 2, "third timed_out(0) does not underflow");
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0,
          "acquired() drains all leading timed_out swap==0 entries");
  }

  // Lost P1 + early I2 race, late I1 + I2, and late drawn(P1) recovery.
  {
    // Lost P1 + early I2 before drawn(P2): swap != 0.
    PendingPresents pp;
    pp.posted(1);
    pp.timed_out(1);
    pp.posted(2);
    pp.acquired();  // I2 arrives before drawn(2): evicts P1(timed_out) AND consumes P2(active)
    check(pp.active() == 0 && pp.size() == 0,
          "lost P1 + early I2 evicts timed_out P1 and consumes P2");
    pp.drawn(2);
    check(pp.active() == 0 && pp.size() == 0, "subsequent drawn(P2) leaves zero leak");

    // Late I1 + I2 after lost P1 + posted P2: no underflow, zero leak.
    pp.posted(11);
    pp.timed_out(11);
    pp.posted(12);
    pp.acquired();  // I1 arrives: evicts P11(timed_out) and consumes P12(active)
    check(pp.active() == 0 && pp.size() == 0, "late I1 retires P11(timed_out) + P12");
    pp.acquired();  // I2 arrives: entries_ already empty
    check(pp.active() == 0 && pp.size() == 0, "subsequent I2 does not underflow");

    // Same lost P1 + early I2 race with swap == 0.
    pp.posted(0);
    pp.timed_out(0);
    pp.posted(0);
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0, "swap==0 lost P1 + early I2 leaves active==0");
    pp.drawn(0);
    check(pp.active() == 0 && pp.size() == 0, "swap==0 late drawn(P2) leaves zero leak");

    // Late drawn(P1) after timed_out(P1) restores active_ until acquired().
    pp.posted(21);
    pp.timed_out(21);
    check(pp.active() == 0 && pp.size() == 1, "P21 timed_out sets active==0");
    pp.drawn(21);
    check(pp.active() == 1 && pp.size() == 1, "late drawn(P21) restores active==1");
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0, "acquired() retires recovered P21");
  }

  // drawn(P2) evicts leading timed_out entries; clear() and kMaxEntries bound.
  {
    PendingPresents pp;
    pp.posted(1);
    pp.timed_out(1);
    pp.posted(2);
    pp.timed_out(2);
    pp.posted(3);
    check(pp.active() == 1 && pp.size() == 3, "two timed_out + one active yields active==1 size==3");
    pp.drawn(3);
    check(pp.active() == 1 && pp.size() == 1,
          "drawn(3) evicts leading timed_out entries P1 and P2");
    pp.clear();
    check(pp.active() == 0 && pp.size() == 0, "clear() resets active and size to 0");

    // Non-leading timed_out stays behind an active front entry until front is acquired.
    pp.posted(10);
    pp.posted(11);
    pp.timed_out(11);
    pp.posted(12);
    pp.drawn(12);
    check(pp.active() == 2 && pp.size() == 3,
          "drawn(12) stops evicting at active front entry 10");
    pp.acquired();
    check(pp.active() == 1 && pp.size() == 2, "first acquired() retires active front 10");
    pp.acquired();
    check(pp.active() == 0 && pp.size() == 0,
          "second acquired() evicts timed_out 11 and retires 12");

    // kMaxEntries overflow keeps active_ exact regardless of whether evicted front was timed_out.
    pp.posted(1);
    pp.posted(2);
    pp.timed_out(2);
    for (uint32_t s = 3; s <= PendingPresents::kMaxEntries; ++s) pp.posted(s);
    check(pp.size() == PendingPresents::kMaxEntries && pp.active() == PendingPresents::kMaxEntries - 1,
          "filling to kMaxEntries preserves exact active count");
    pp.posted(100);  // evicts active entry 1
    check(pp.size() == PendingPresents::kMaxEntries && pp.active() == PendingPresents::kMaxEntries - 1,
          "evicting active front keeps active==kMaxEntries-1");
    pp.posted(101);  // evicts timed_out entry 2
    check(pp.size() == PendingPresents::kMaxEntries && pp.active() == PendingPresents::kMaxEntries,
          "evicting timed_out front updates active==kMaxEntries");
    for (size_t i = 0; i < PendingPresents::kMaxEntries; ++i) pp.acquired();
    check(pp.active() == 0 && pp.size() == 0, "draining kMaxEntries returns active and size to 0");
  }
}

// Group 2: Depth backpressure (N=2, N=3, 0 disabled, guest_period_ns==0) without 60 Hz throttle.
void test_depth_backpressure() {
  Sink sink;
  DisplayPace pace;
  pace.set_release_callback(&Sink::on_release, &sink);
  pace.set_active(true);
  pace.set_period(k120Hz);

  // N = 0 disables backpressure even at high inflight.
  pace.set_max_inflight(0);
  pace.set_inflight(10);
  check(!pace.defer_release(k120Hz, 1, 1) && !pace.defer_release(k120Hz, 1, 2),
        "N=0 disables backpressure even when inflight is high");
  check(sink.count() == 0, "N=0 does not enqueue async callbacks");

  // N = 2: inflight=1 releases immediately, inflight=2 defers in FIFO order.
  sink.clear();
  pace.set_max_inflight(2);
  pace.set_inflight(1);
  check(!pace.defer_release(k120Hz, 10, 1), "N=2 with inflight=1 releases immediately");

  pace.set_inflight(2);
  check(pace.defer_release(k120Hz, 10, 2), "N=2 with inflight=2 defers release 2");
  check(pace.defer_release(k120Hz, 10, 3), "N=2 with inflight=2 defers release 3");
  check(pace.defer_release(k120Hz, 10, 4), "N=2 with inflight=2 defers release 4");
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  check(sink.count() == 0, "N=2 holds deferred releases while inflight >= 2");

  // Raise inflight back to 2 after release 2 fires to verify worker pops one item at a time.
  {
    std::lock_guard<std::mutex> hold(sink.lock);
    sink.set_inflight_on_first_pace = &pace;
    sink.set_inflight_on_first_value = 2;
  }
  pace.set_inflight(1);
  check(sink.wait_count(1, 300), "N=2 drop inflight->1 emits first queued release");
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  check(sink.count() == 1,
        "concurrent inflight rise to 2 after item 2 halts remaining queued items 3 and 4");
  pace.set_inflight(1);
  check(sink.wait_count(3, 300), "N=2 drop inflight->1 emits remaining queued releases");
  {
    const auto ev = sink.snapshot();
    check(ev.size() == 3 && ev[0].value == 2 && ev[1].value == 3 && ev[2].value == 4,
          "N=2 emits deferred releases in strict FIFO order");
  }

  // N = 3: inflight=1,2 release immediately; inflight=3 defers; drop to 2 releases.
  sink.clear();
  pace.set_max_inflight(3);
  pace.set_inflight(1);
  check(!pace.defer_release(k120Hz, 20, 1), "N=3 with inflight=1 releases immediately");
  pace.set_inflight(2);
  check(!pace.defer_release(k120Hz, 20, 2), "N=3 with inflight=2 releases immediately");
  pace.set_inflight(3);
  check(pace.defer_release(k120Hz, 20, 3), "N=3 with inflight=3 defers");
  check(pace.defer_release(k120Hz, 20, 4), "N=3 with inflight=3 defers second item");
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  check(sink.count() == 0, "N=3 holds deferred releases while inflight == 3");
  pace.set_inflight(2);
  check(sink.wait_count(2, 300), "N=3 drop inflight->2 emits deferred releases");
  {
    const auto ev = sink.snapshot();
    check(ev.size() == 2 && ev[0].value == 3 && ev[1].value == 4,
          "N=3 emits deferred releases in FIFO order");
  }

  // guest_period_ns == 0 still enforces backpressure when active_ && max_inflight_ > 0.
  sink.clear();
  pace.set_max_inflight(2);
  pace.set_inflight(1);
  check(!pace.defer_release(0, 30, 1), "guest_period_ns==0 releases immediately when inflight<N");
  pace.set_inflight(2);
  check(pace.defer_release(0, 30, 2), "guest_period_ns==0 still defers when inflight>=N");
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  check(sink.count() == 0, "guest_period_ns==0 stays deferred while backpressured");
  pace.set_inflight(1);
  check(sink.wait_count(1, 300) && sink.snapshot()[0].value == 2,
        "guest_period_ns==0 releases promptly once inflight drops below N");
}

// Group 3: Combined 60 Hz throttle + backpressure, 120 Hz recovery, and step-2 re-check race.
void test_throttle_plus_backpressure_and_race() {
  Sink sink;
  DisplayPace pace;
  pace.set_release_callback(&Sink::on_release, &sink);
  pace.set_active(true);
  pace.set_max_inflight(2);

  // 1. Both 60 Hz throttled and backpressured: immediate-anchor fast path must NOT fire while
  // inflight >= max_inflight, and deadline expiry must NOT fire while backpressured.
  pace.set_period(k60Hz);
  pace.set_inflight(2);
  check(pace.defer_release(k120Hz, 10, 1),
        "60 Hz + inflight>=N skips immediate-anchor fast path and defers");
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  check(sink.count() == 0,
        "60 Hz + inflight>=N does not fire even after 16.67 ms pace deadline elapses");
  pace.set_inflight(1);
  check(sink.wait_count(1, 300) && sink.snapshot()[0].value == 1,
        "clearing backpressure with no prior anchor fires promptly at 60 Hz");

  // With an anchor already set, clearing backpressure respects the 60 Hz pace cadence.
  std::this_thread::sleep_for(std::chrono::milliseconds(40));
  sink.clear();
  pace.set_inflight(1);
  const auto anchor_t = std::chrono::steady_clock::now();
  check(!pace.defer_release(k120Hz, 11, 1), "60 Hz anchor frame fires when inflight < N");
  pace.set_inflight(2);
  check(pace.defer_release(k120Hz, 11, 2), "second throttled+backpressured frame defers");
  check(pace.defer_release(k120Hz, 11, 3), "third throttled+backpressured frame defers");
  std::this_thread::sleep_for(std::chrono::milliseconds(5));
  pace.set_inflight(1);
  check(sink.wait_count(2, 300), "60 Hz + cleared backpressure emits queued frames");
  {
    const auto ev = sink.snapshot();
    if (ev.size() >= 2) {
      const auto span =
          std::chrono::duration_cast<std::chrono::milliseconds>(ev[1].at - anchor_t).count();
      check(span >= 24 && span < 150 && ev[0].value == 2 && ev[1].value == 3,
            "cleared backpressure at 60 Hz preserves ~16.7 ms pacing cadence in FIFO order");
    }
  }

  // 2. Recovery to 120 Hz while still backpressured remains deferred until inflight < N,
  // then drains immediately without waiting 16.67 ms.
  pace.set_active(false);
  pace.set_active(true);
  sink.clear();
  pace.set_period(kLongCapNs);
  pace.set_inflight(1);
  check(!pace.defer_release(k120Hz, 20, 1), "anchor before 120 Hz recovery while backpressured");
  pace.set_inflight(2);
  check(pace.defer_release(k120Hz, 20, 2), "queue item 2 under cap + backpressure");
  check(pace.defer_release(k120Hz, 20, 3), "queue item 3 under cap + backpressure");
  pace.set_period(k120Hz);
  std::this_thread::sleep_for(std::chrono::milliseconds(25));
  check(sink.count() == 0,
        "120 Hz recovery keeps releases deferred while inflight >= max_inflight");
  const auto drop_t = std::chrono::steady_clock::now();
  pace.set_inflight(1);
  check(sink.wait_count(2, 200), "dropping inflight after 120 Hz recovery drains queued items");
  {
    const auto ev = sink.snapshot();
    const auto drain_ms =
        ev.size() >= 2
            ? std::chrono::duration_cast<std::chrono::milliseconds>(ev[1].at - drop_t).count()
            : 999;
    check(ev.size() == 2 && ev[0].value == 2 && ev[1].value == 3 && drain_ms < 50,
          "post-recovery drain emits immediately in FIFO order without 16.67 ms wait");
  }

  // 3. Step-2 re-check race in defer_release:
  // While release_fn_ is blocked (in_flight_ > 0) and pending_ is non-empty, call defer_release
  // at 120 Hz (!throttled && !backpressured), raise inflight to max_inflight before unblocking
  // release_fn_, and verify pending_ is NOT flushed prematurely and new item is deferred.
  sink.clear();
  pace.set_period(k120Hz);
  pace.set_max_inflight(2);
  pace.set_inflight(2);
  check(pace.defer_release(k120Hz, 30, 101), "queue 101 under backpressure for step-2 race");
  check(pace.defer_release(k120Hz, 30, 102), "queue 102 under backpressure for step-2 race");

  sink.block_first = true;
  pace.set_inflight(1);  // worker pops only 101 (leaving 102 in pending_) and blocks in release_fn_
  check(sink.wait_blocked(300), "worker entered blocked release_fn_ for 101 with 102 pending");

  std::atomic<bool> caller_done{false};
  bool caller_deferred = false;
  std::thread caller([&] {
    caller_deferred = pace.defer_release(k120Hz, 30, 103);
    caller_done.store(true, std::memory_order_release);
  });

  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  check(!caller_done.load(std::memory_order_acquire),
        "unthrottled/unbackpressured defer_release waits on in_flight_ > 0");

  // Raise inflight to max_inflight before unblocking 101.
  pace.set_inflight(2);
  sink.unblock();
  caller.join();

  check(caller_deferred,
        "step-2 re-check sees inflight>=max_inflight after wait and defers 103");
  std::this_thread::sleep_for(std::chrono::milliseconds(25));
  check(sink.count() == 1 && sink.snapshot()[0].value == 101,
        "102 and 103 are NOT flushed prematurely when inflight rose during step-2 wait");

  pace.set_inflight(1);
  check(sink.wait_count(3, 300), "clearing inflight emits remaining 102 and 103");
  {
    const auto ev = sink.snapshot();
    check(ev.size() == 3 && ev[0].value == 101 && ev[1].value == 102 && ev[2].value == 103,
          "step-2 race preserves strict FIFO order (101, 102, 103)");
  }
}

// Group 4: Deadlock-prevention lifecycle cases.
void test_lifecycle_deadlock_prevention() {
  Sink sink;

  // 1. hide / showing=0 (set_active(false)) flushes backpressured releases in FIFO order.
  {
    DisplayPace pace;
    pace.set_release_callback(&Sink::on_release, &sink);
    pace.set_active(true);
    pace.set_period(k120Hz);
    pace.set_max_inflight(2);
    pace.set_inflight(2);

    check(pace.defer_release(k120Hz, 40, 1) && pace.defer_release(k120Hz, 40, 2) &&
              pace.defer_release(k120Hz, 40, 3),
          "queue three releases while active and backpressured");
    const auto hide_t = std::chrono::steady_clock::now();
    pace.set_active(false);
    check(sink.wait_count(3, 200), "set_active(false) flushes all backpressured releases");
    const auto ev = sink.snapshot();
    check(ev.size() == 3 && ev[0].value == 1 && ev[1].value == 2 && ev[2].value == 3 &&
              ms_since(hide_t) < 150,
          "hide flush completes promptly in FIFO order");
    check(!pace.defer_release(k120Hz, 40, 4),
          "defer_release while inactive returns false even when inflight>=N");
  }

  // 2. disconnect (set_active(false) + set_period(0)) flushes throttled+backpressured releases.
  {
    sink.clear();
    DisplayPace pace;
    pace.set_release_callback(&Sink::on_release, &sink);
    pace.set_active(true);
    pace.set_period(kLongCapNs);
    pace.set_max_inflight(2);
    pace.set_inflight(2);

    check(pace.defer_release(k120Hz, 50, 1) && pace.defer_release(k120Hz, 50, 2),
          "queue releases under throttle + backpressure before disconnect");
    pace.set_active(false);
    pace.set_period(0);
    check(sink.wait_count(2, 200), "disconnect flushes throttled+backpressured releases");
    const auto ev = sink.snapshot();
    check(ev.size() == 2 && ev[0].value == 1 && ev[1].value == 2,
          "disconnect flush preserves FIFO order");
  }

  // 3. begin_unname / end_unname flushes only target port while still backpressured.
  {
    struct Admitter {
      Sink* sink = nullptr;
      std::mutex lock;
      std::set<uint64_t> live = {60, 70, 80};
      static void on_release(void* ctx, uint64_t name, uint64_t value) {
        static_cast<Admitter*>(ctx)->sink->record(name, value);
      }
      static bool admit(void* ctx, uint64_t name) {
        auto* self = static_cast<Admitter*>(ctx);
        std::lock_guard<std::mutex> hold(self->lock);
        return self->live.count(name) != 0;
      }
    } admitter;
    admitter.sink = &sink;

    sink.clear();
    DisplayPace pace;
    pace.set_release_callback(&Admitter::on_release, &admitter, &Admitter::admit);
    pace.set_active(true);
    pace.set_period(k120Hz);
    pace.set_max_inflight(2);
    pace.set_inflight(2);

    check(pace.defer_release(k120Hz, 60, 1) && pace.defer_release(k120Hz, 70, 1) &&
              pace.defer_release(k120Hz, 60, 2),
          "queue ports 60 and 70 while backpressured");

    const auto unname_t = std::chrono::steady_clock::now();
    pace.begin_unname(60);
    check(ms_since(unname_t) < 100 && sink.count() == 2,
          "begin_unname(60) flushes only port 60 without waiting on inflight_ or port 70");
    {
      const auto ev = sink.snapshot();
      check(ev.size() == 2 && ev[0].name == 60 && ev[0].value == 1 &&
                ev[1].name == 60 && ev[1].value == 2,
            "begin_unname(60) preserves FIFO order for port 60");
    }

    // Re-deferral on closing port 60 is rejected immediately even while backpressured.
    check(!pace.defer_release(k120Hz, 60, 3),
          "defer_release rejects port 60 during closing_ even while backpressured");
    {
      std::lock_guard<std::mutex> hold(admitter.lock);
      admitter.live.erase(60);
    }
    pace.end_unname(60);
    check(!pace.defer_release(k120Hz, 60, 4),
          "defer_release rejects port 60 after end_unname and erasure");

    // Unrelated port 80 with nothing pending returns immediately; port 70 stays deferred until inflight drops.
    const auto u80 = std::chrono::steady_clock::now();
    pace.begin_unname(80);
    pace.end_unname(80);
    check(ms_since(u80) < 50 && sink.count() == 2,
          "unrelated begin_unname(80) returns immediately and leaves port 70 deferred");

    pace.set_inflight(1);
    check(sink.wait_count(3, 200) && sink.snapshot()[2].name == 70 && sink.snapshot()[2].value == 1,
          "dropping inflight emits remaining port 70 release");
  }

  // 4. stop() while worker is blocked on inflight >= max_inflight joins and flushes cleanly.
  {
    sink.clear();
    DisplayPace pace;
    pace.set_release_callback(&Sink::on_release, &sink);
    pace.set_active(true);
    pace.set_period(k120Hz);
    pace.set_max_inflight(2);
    pace.set_inflight(2);

    check(pace.defer_release(k120Hz, 90, 1) && pace.defer_release(k120Hz, 90, 2),
          "queue releases while backpressured before stop()");
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    const auto stop_t = std::chrono::steady_clock::now();
    pace.stop();
    const auto ev = sink.snapshot();
    check(ms_since(stop_t) < 200 && ev.size() == 2 && ev[0].value == 1 && ev[1].value == 2,
          "stop() joins worker and flushes remaining backpressured releases without deadlock");
  }

  // 5. forget_presented (refused) / timed_out dropping inflight wakes deferred releases.
  {
    sink.clear();
    PendingPresents pp;
    size_t held = 0;
    DisplayPace pace;
    pace.set_release_callback(&Sink::on_release, &sink);
    pace.set_active(true);
    pace.set_period(k120Hz);
    pace.set_max_inflight(2);
    auto sync_inflight = [&] { pace.set_inflight(held + pp.active()); };

    pp.posted(1);
    sync_inflight();
    check(!pace.defer_release(k120Hz, 100, 1), "P1 inflight=1 releases immediately");

    pp.posted(2);
    sync_inflight();
    check(pace.defer_release(k120Hz, 100, 2), "P2 inflight=2 defers");
    pp.refused(2);
    sync_inflight();
    check(sink.wait_count(1, 200) && sink.snapshot()[0].value == 2,
          "forget_presented/refused(2) drops inflight and wakes deferred release");

    pp.posted(3);
    sync_inflight();
    check(pace.defer_release(k120Hz, 100, 3), "P3 inflight=2 defers");
    pp.timed_out(3);
    sync_inflight();
    check(sink.wait_count(2, 200) && sink.snapshot()[1].value == 3,
          "note_present_timed_out(3) drops inflight and wakes deferred release");

    // Same wake behavior with swap == 0.
    pp.posted(0);
    sync_inflight();
    check(pace.defer_release(k120Hz, 100, 4), "swap==0 inflight=2 defers");
    pp.refused(0);
    sync_inflight();
    check(sink.wait_count(3, 200) && sink.snapshot()[2].value == 4,
          "refused(0) drops inflight and wakes deferred release");

    pp.posted(0);
    sync_inflight();
    check(pace.defer_release(k120Hz, 100, 5), "second swap==0 inflight=2 defers");
    pp.timed_out(0);
    sync_inflight();
    check(sink.wait_count(4, 200) && sink.snapshot()[3].value == 5,
          "timed_out(0) drops inflight and wakes deferred release");
  }
}

// Group 5: Multi-threaded concurrency stress (producers, acquirer/releaser, lifecycle).
void test_concurrency_stress() {
  constexpr int kFramesPerPort = 400;
  constexpr uint64_t kEphemeralBase = 100;

  struct StressState {
    std::mutex lock;
    PendingPresents pp;
    size_t held = 0;
  } state;

  struct StressAdmitter {
    Sink* sink = nullptr;
    std::mutex lock;
    std::set<uint64_t> live = {1, 2};

    static void on_release(void* ctx, uint64_t name, uint64_t value) {
      static_cast<StressAdmitter*>(ctx)->sink->record(name, value);
    }

    static bool admit(void* ctx, uint64_t name) {
      auto* self = static_cast<StressAdmitter*>(ctx);
      std::lock_guard<std::mutex> hold(self->lock);
      return self->live.count(name) != 0;
    }
  } admitter;

  Sink sink;
  admitter.sink = &sink;
  DisplayPace pace;
  pace.set_release_callback(&StressAdmitter::on_release, &admitter, &StressAdmitter::admit);
  pace.set_active(true);
  pace.set_period(k120Hz);
  pace.set_max_inflight(2);

  std::atomic<int> active_producers{2};
  std::vector<uint64_t> ephemeral_counts;

  auto run_producer = [&](uint64_t port, uint32_t swap_base, bool mix_zero_swap) {
    for (int i = 1; i <= kFramesPerPort; ++i) {
      const uint32_t swap =
          (mix_zero_swap && (i % 4 == 0)) ? 0u : (swap_base + static_cast<uint32_t>(i));
      {
        std::lock_guard<std::mutex> hold(state.lock);
        state.pp.posted(swap);
        if (i % 7 == 0) state.pp.drawn(swap);
        if (i % 19 == 0) state.pp.refused(swap);
        else if (i % 23 == 0) state.pp.timed_out(swap);
        pace.set_inflight(state.held + state.pp.active());
      }
      const uint64_t guest_ns = (i % 9 == 0) ? 0ULL : static_cast<uint64_t>(k120Hz);
      if (!pace.defer_release(guest_ns, port, static_cast<uint64_t>(i))) {
        sink.record(port, static_cast<uint64_t>(i));
      }
      if (i % 13 == 0) std::this_thread::yield();
    }
    active_producers.fetch_sub(1, std::memory_order_acq_rel);
  };

  std::thread prod1(run_producer, 1ULL, 1000u, false);
  std::thread prod2(run_producer, 2ULL, 5000u, true);

  std::thread acquirer([&] {
    int iter = 0;
    while (active_producers.load(std::memory_order_acquire) > 0) {
      {
        std::lock_guard<std::mutex> hold(state.lock);
        if (state.pp.size() > 0 && (iter % 3 != 0)) {
          state.pp.acquired();
          if (state.held < 8) ++state.held;
        }
        if (state.held > 0 && (iter % 2 == 0 || state.held >= 2)) {
          --state.held;
        }
        pace.set_inflight(state.held + state.pp.active());
      }
      ++iter;
      if (iter % 5 == 0) std::this_thread::sleep_for(std::chrono::microseconds(100));
      else std::this_thread::yield();
    }
    // Drain all remaining in-flight presents once producers finish.
    {
      std::lock_guard<std::mutex> hold(state.lock);
      while (state.pp.size() > 0) state.pp.acquired();
      state.held = 0;
      pace.set_inflight(0);
    }
  });

  bool ephemeral_rejected_ok = true;
  std::thread lifecycle([&] {
    int step = 0;
    while (active_producers.load(std::memory_order_acquire) > 0) {
      switch (step % 6) {
        case 0:
          pace.set_period(k60Hz);
          break;
        case 1:
          pace.set_period(k120Hz);
          break;
        case 2:
          pace.set_max_inflight(3);
          break;
        case 3:
          pace.set_max_inflight(2);
          break;
        case 4:
          pace.set_active(false);
          pace.set_active(true);
          break;
        case 5: {
          const uint64_t eport = kEphemeralBase + ephemeral_counts.size();
          {
            std::lock_guard<std::mutex> hold(admitter.lock);
            admitter.live.insert(eport);
          }
          constexpr uint64_t kBurst = 3;
          for (uint64_t v = 1; v <= kBurst; ++v) {
            if (!pace.defer_release(k120Hz, eport, v)) {
              sink.record(eport, v);
            }
          }
          pace.begin_unname(eport);
          {
            std::lock_guard<std::mutex> hold(admitter.lock);
            admitter.live.erase(eport);
          }
          pace.end_unname(eport);
          if (pace.defer_release(k120Hz, eport, kBurst + 1)) ephemeral_rejected_ok = false;
          ephemeral_counts.push_back(kBurst);
          break;
        }
      }
      ++step;
      std::this_thread::sleep_for(std::chrono::microseconds(250));
    }
  });

  prod1.join();
  prod2.join();
  acquirer.join();
  lifecycle.join();
  pace.stop();

  const auto ev = sink.snapshot();
  uint64_t next_expected[3] = {0, 1, 1};
  std::vector<uint64_t> eph_next(ephemeral_counts.size(), 1);
  bool fifo_ok = true;
  bool port_ok = true;
  size_t total_ephemeral = 0;
  for (uint64_t c : ephemeral_counts) total_ephemeral += static_cast<size_t>(c);

  for (const auto& e : ev) {
    if (e.name == 1 || e.name == 2) {
      if (e.value != next_expected[e.name]) fifo_ok = false;
      ++next_expected[e.name];
    } else if (e.name >= kEphemeralBase &&
               e.name < kEphemeralBase + ephemeral_counts.size()) {
      const size_t idx = static_cast<size_t>(e.name - kEphemeralBase);
      if (e.value != eph_next[idx]) fifo_ok = false;
      ++eph_next[idx];
    } else {
      port_ok = false;
    }
  }
  for (size_t i = 0; i < ephemeral_counts.size(); ++i) {
    if (eph_next[i] != ephemeral_counts[i] + 1) fifo_ok = false;
  }

  check(port_ok && ephemeral_rejected_ok,
        "stress emits only expected ports and rejects post-unname deferrals");
  check(fifo_ok && next_expected[1] == kFramesPerPort + 1 &&
            next_expected[2] == kFramesPerPort + 1 &&
            ev.size() == 2 * kFramesPerPort + total_ephemeral,
        "stress emits every release once in strict per-port FIFO order without deadlock");
  check(state.pp.active() == 0 && state.pp.size() == 0,
        "stress leaves PendingPresents clean after final drain");
}

}  // namespace

int main() {
  test_pending_presents_invariants();
  test_depth_backpressure();
  test_throttle_plus_backpressure_and_race();
  test_lifecycle_deadlock_prevention();
  test_concurrency_stress();
  if (failures) {
    fprintf(stderr, "%d failed\n", failures);
    return 1;
  }
  printf("all passed\n");
  return 0;
}
