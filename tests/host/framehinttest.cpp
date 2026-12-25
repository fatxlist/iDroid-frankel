// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of the frame hint's timing, thread selection and fallback on service refusal.
//   scripts/test-host.sh
#include <pthread.h>

#include <cstdarg>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "../../gpu/host/frame_hint.hpp"

static int failures;

static void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

namespace {

// What the test's hint service is: its cap, the sessions it takes, and this process's threads.
struct Fake {
  std::vector<int32_t> threads;
  std::vector<int32_t> workers;  // the library's background threads among them
  std::vector<int32_t> window;   // the library's window thread among them
  std::vector<int32_t> frame;    // the core translation/display threads among them
  std::vector<int32_t> vgpu;     // the frame-critical vGPU control/queue/lane/surface threads
  int32_t self = 0;
  int64_t now = 0;
  int cap = 0;                                        // 0: no advertised limit
  int64_t rate = 16666666;                            // the preferred update rate (-1: no HAL)
  size_t refuse_above = static_cast<size_t>(-1);      // sessions over more threads are refused
  int32_t refuse_tid = 0;                             // if present in tids, refuse create/setThreads
  bool drop_refused_tid_on_next_scan = false;         // remove refuse_tid after first refusal
  int creates = 0, sets = 0, closes = 0, scans = 0;
  std::vector<int64_t> targets, reports;
  struct WorkloadIncrease {
    bool cpu;
    bool gpu;
    std::string name;
  };
  std::vector<WorkloadIncrease> workload_increases;
  std::vector<size_t> asked;                        // each session's threads, as asked for
  std::vector<std::vector<int32_t>> made;           // each create attempt
  std::vector<std::vector<int32_t>> set_to;         // each setThreads'
  std::vector<std::string> log;
  std::map<int32_t, std::string> guests;  // iOS's threads that stand, by id, with their names
};

Fake* g;

std::vector<int32_t> seam_threads() { ++g->scans; return g->threads; }
int64_t seam_now() { return g->now; }
int32_t seam_self() { return g->self; }
FrameHint::ThreadKind seam_thread_kind(int32_t tid) {
  for (int32_t window : g->window)
    if (window == tid) return FrameHint::ThreadKind::kWindow;
  for (int32_t frame : g->frame)
    if (frame == tid) return FrameHint::ThreadKind::kFrame;
  for (int32_t vgpu : g->vgpu)
    if (vgpu == tid) return FrameHint::ThreadKind::kVgpuCore;
  for (int32_t worker : g->workers)
    if (worker == tid) return FrameHint::ThreadKind::kLibrary;
  return FrameHint::ThreadKind::kHost;
}
bool seam_guest_comm(int32_t tid, char (&comm)[64]) {
  auto it = g->guests.find(tid);
  if (it == g->guests.end()) return false;
  snprintf(comm, sizeof comm, "%s\n", it->second.c_str());
  return true;
}
bool has_refused_tid(const int32_t* tids, size_t size) {
  if (!g->refuse_tid) return false;
  for (size_t i = 0; i < size; ++i)
    if (tids[i] == g->refuse_tid) return true;
  return false;
}
void* seam_create(void*, const int32_t* tids, size_t size, int64_t) {
  ++g->creates;
  g->asked.push_back(size);
  g->made.emplace_back(tids, tids + size);
  if (has_refused_tid(tids, size)) {
    if (g->drop_refused_tid_on_next_scan) {
      g->threads.erase(std::remove(g->threads.begin(), g->threads.end(), g->refuse_tid),
                       g->threads.end());
      g->drop_refused_tid_on_next_scan = false;
    }
    return nullptr;
  }
  return size > g->refuse_above ? nullptr : static_cast<void*>(g);
}
int seam_update_target(void*, int64_t target) { g->targets.push_back(target); return 0; }
int seam_report(void*, int64_t actual) { g->reports.push_back(actual); return 0; }
void seam_close(void*) { ++g->closes; }
int seam_set_threads(void*, const pid_t* tids, size_t size) {
  ++g->sets;
  g->set_to.emplace_back(tids, tids + size);
  if (has_refused_tid(tids, size)) {
    if (g->drop_refused_tid_on_next_scan) {
      g->threads.erase(std::remove(g->threads.begin(), g->threads.end(), g->refuse_tid),
                       g->threads.end());
      g->drop_refused_tid_on_next_scan = false;
    }
    return -1;
  }
  return size > g->refuse_above ? -1 : 0;
}
int seam_max_threads(void*) { return g->cap; }
int seam_notify_workload_increase(void*, bool cpu, bool gpu, const char* name) {
  g->workload_increases.push_back({cpu, gpu, name ? name : ""});
  return 0;
}
int64_t seam_preferred_rate(void*) { return g->rate; }

void seam_say(const char* fmt, ...) {
  char line[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  g->log.push_back(line);
}

FrameHint::Seams test_seams() {
  FrameHint::Seams seams;
  seams.threads = seam_threads;
  seams.now = seam_now;
  seams.self = seam_self;
  seams.thread_kind = seam_thread_kind;
  seams.guest_comm = seam_guest_comm;
  seams.create = seam_create;
  seams.update_target = seam_update_target;
  seams.report = seam_report;
  seams.close = seam_close;
  seams.set_threads = seam_set_threads;
  seams.max_threads = seam_max_threads;
  seams.notify_workload_increase = seam_notify_workload_increase;
  seams.preferred_rate = seam_preferred_rate;
  return seams;
}

size_t logged(const char* text) {
  size_t n = 0;
  for (const std::string& line : g->log)
    if (line.find(text) != std::string::npos) ++n;
  return n;
}

// A second of a frame stream: a 5 ms frame against 120 Hz's target.
void second(FrameHint& hint) {
  g->now += 1000000000;
  hint.report(5000000, 8333333);
}

void test_frame_policy() {
  Fake fake;
  g = &fake;
  fake.threads = {101, 102, 103};
  fake.cap = 1;
  FrameHint hint(seam_say, test_seams(), &fake);
  hint.report(5000000, 8000000);
  check(fake.asked == std::vector<size_t>({3}), "ordinary session takes all threads despite a smaller graphics cap");
  fake.now = 250000000;
  hint.report(4000000, 8000000);
  fake.now += 250000001;
  hint.report(3000000, 8000000);
  fake.now += 10000000;
  hint.report(3000000, 16000000);
  check(fake.targets == std::vector<int64_t>({6000000, 12000000}), "target follows 75% of the frame period");
  check(fake.reports == std::vector<int64_t>({5000000, 4000000, 12000000, 3000000}),
        "only the first frame after more than 250 ms idle gets a boost");
  fake.now = 1999999999;
  hint.report(5000000, 16000000);
  check(fake.scans == 1 && logged("longest 5.0") == 1, "scan immediately and log measured frame times");
  fake.now++;
  hint.report(5000000, 16000000);
  check(fake.scans == 2 && fake.sets == 0, "refresh at two seconds with no change to the session");
}

void test_cap_after_refusal() {
  Fake fake;
  g = &fake;
  fake.self = 130;
  fake.cap = 5;
  fake.refuse_above = 5;
  for (int32_t tid = 101; tid <= 146; ++tid) fake.threads.push_back(tid);
  FrameHint hint(seam_say, test_seams(), &fake);
  second(hint);
  check(fake.asked == std::vector<size_t>({32, 5}),
        "try the advertised five after 32 of the 46 were refused");
  check(fake.made.size() == 2 && fake.made[1].size() == 5 && fake.made[1][0] == 130,
        "and takes the thread reporting the frame first");
  check(logged("refused") == 0, "no final refusal");
}

void test_thread_cap() {
  Fake fake;
  g = &fake;
  fake.self = 130;
  for (int32_t tid = 101; tid <= 145; ++tid) fake.threads.push_back(tid);  // 45 threads, none refused
  FrameHint hint(seam_say, test_seams(), &fake);
  second(hint);
  check(fake.asked == std::vector<size_t>({32}), "never more than 32 ids are handed over");
  check(fake.made[0].size() == 32 && fake.made[0][0] == 130 && fake.made[0].back() == 132,
        "over the cap, the preferred threads truncated: the reporter's first, then the host's in order");
  check(logged("takes 32 of the 45 threads") == 1, "one line for the truncated session");
  for (int32_t tid = 146; tid <= 150; ++tid) fake.threads.push_back(tid);
  second(hint);
  second(hint);
  check(fake.sets == 0, "growth beyond the selected 32 keeps the active session");
  fake.threads.erase(fake.threads.begin());
  second(hint);
  second(hint);
  check(fake.sets == 1 && fake.set_to[0].size() == 32,
        "a selected thread leaving updates the capped session");
}

void test_refused_then_smaller() {
  Fake fake;
  g = &fake;
  fake.refuse_above = 5;
  for (int32_t tid = 101; tid <= 110; ++tid) fake.threads.push_back(tid);
  auto seams = test_seams();
  seams.max_threads = nullptr;
  FrameHint hint(seam_say, seams, &fake);
  second(hint);
  check(fake.asked == std::vector<size_t>({10, 5}), "10 threads were refused and 5 taken");
  check(fake.made.size() == 2 && fake.made[1] == std::vector<int32_t>({101, 102, 103, 104, 105}),
        "the session's 5 are the first of the set");
  check(logged("was refused") == 0, "a refusal that was recovered from is not a line of its own");
  check(logged("takes 5 of the 10 threads") == 1, "one line for the session that was taken");
}

void test_no_retry_while_threads_stand() {
  Fake fake;
  g = &fake;
  fake.refuse_above = 5;
  for (int32_t tid = 101; tid <= 110; ++tid) fake.threads.push_back(tid);
  FrameHint hint(seam_say, test_seams(), &fake);
  second(hint);
  const int creates = fake.creates;
  for (int i = 0; i < 20; ++i) second(hint);
  check(fake.creates == creates && fake.sets == 0, "the session is not asked for again");
  check(logged("takes 5 of the 10 threads") == 1, "and no line is written again");
}

void test_all_refused_is_not_retried() {
  Fake fake;
  g = &fake;
  fake.refuse_above = 0;
  for (int32_t tid = 101; tid <= 110; ++tid) fake.threads.push_back(tid);
  FrameHint hint(seam_say, test_seams(), &fake);
  second(hint);
  check(fake.asked == std::vector<size_t>({10, 5, 3, 2, 1}), "down to one thread, then nothing");
  for (int i = 0; i < 20; ++i) second(hint);
  check(fake.creates == 5, "no session is asked for again while the threads stand");
  check(logged("was refused") == 1, "one refusal line");
  fake.threads.push_back(111);
  second(hint);
  check(fake.scans == 12 && fake.creates == 5, "a refusal also respects the two-second scan interval");
  second(hint);
  check(fake.creates == 10 && fake.asked.size() == 10 && fake.asked[5] == 11,
        "a changed set asks once more, from its size down");
  check(logged("was refused") == 1, "still one refusal line");
}

// A Galaxy S21 Ultra's service: no HAL, every session refused.
void test_no_hal_is_not_retried() {
  Fake fake;
  g = &fake;
  fake.rate = -1;
  fake.refuse_above = 0;
  for (int32_t tid = 101; tid <= 140; ++tid) fake.threads.push_back(tid);
  FrameHint hint(seam_say, test_seams(), &fake);
  second(hint);
  check(fake.asked == std::vector<size_t>({32, 16, 8, 4, 2, 1}), "without a HAL, down to one thread once");
  check(logged("has no hint sessions") == 1 && logged("was refused") == 0, "one line naming the HAL");
  fake.threads.push_back(141);
  for (int i = 0; i < 10; ++i) second(hint);
  check(fake.creates == 6 && fake.scans == 2 && fake.reports.empty(),
        "and nothing more: no scan, no session, no report, even when the threads change");
}

// A negative rate alone does not stop a service that takes the session.
void test_no_rate_but_session_taken() {
  Fake fake;
  g = &fake;
  fake.rate = -1;
  fake.refuse_above = 5;
  for (int32_t tid = 101; tid <= 110; ++tid) fake.threads.push_back(tid);
  auto seams = test_seams();
  seams.max_threads = nullptr;
  FrameHint hint(seam_say, seams, &fake);
  second(hint);
  check(fake.asked == std::vector<size_t>({10, 5}) && fake.reports.size() == 1,
        "a negative rate still halves a refusal, and the smaller session is used");
  check(logged("has no hint sessions") == 0, "with no line naming the HAL");
  Fake taken;
  g = &taken;
  taken.rate = -1;
  for (int32_t tid = 101; tid <= 103; ++tid) taken.threads.push_back(tid);
  FrameHint other(seam_say, test_seams(), &taken);
  second(other);
  check(taken.creates == 1 && taken.reports.size() == 1 && logged("has no hint sessions") == 0,
        "a session taken despite a negative rate is used as usual");
}

void test_growth_after_a_session() {
  Fake fake;
  g = &fake;
  fake.cap = 5;
  fake.refuse_above = 5;
  fake.workers = {201, 202, 203, 301};
  fake.threads = {101, 102, 103, 201, 202, 203, 301};
  FrameHint hint(seam_say, test_seams(), &fake);
  second(hint);
  check(fake.made.size() == 1 && fake.made[0] == std::vector<int32_t>({101, 102, 103}),
        "library workers are excluded even when total threads are under the cap");
  fake.threads = {101, 102, 103, 104, 105, 106, 201, 202, 203, 301};
  second(hint);
  second(hint);
  check(fake.creates == 1 && fake.closes == 0, "the session is changed in place");
  check(fake.sets == 2 && fake.set_to[0] == std::vector<int32_t>({101, 102, 103, 104, 105, 106}) &&
            fake.set_to[1] == std::vector<int32_t>({101, 102, 103, 104, 105}),
        "and grows in place with non-library threads while respecting the cap");
  fake.refuse_above = 10;
  fake.threads.push_back(107);
  second(hint);
  second(hint);
  check(fake.sets == 3 &&
            fake.set_to.back() == std::vector<int32_t>({101, 102, 103, 104, 105, 106, 107}),
        "a changed set can grow past the old fallback without adding workers");
}

void test_recreate_without_set_threads() {
  Fake fake;
  g = &fake;
  fake.threads = {101, 102, 103, 104, 105, 106};
  fake.cap = 4;
  fake.refuse_above = 2;
  auto seams = test_seams();
  seams.set_threads = nullptr;
  FrameHint hint(seam_say, seams, &fake);
  second(hint);
  check(fake.asked == std::vector<size_t>({6, 4, 2}), "keep shrinking if the advertised count also fails");
  fake.threads.push_back(107);
  fake.refuse_above = 7;
  second(hint);
  second(hint);
  check(fake.closes == 1 && fake.sets == 0 && fake.made.back() == fake.threads,
        "without setThreads, recreate with the new full set");
}

void test_frame_threads_prioritized() {
  Fake fake;
  g = &fake;
  fake.self = 950;
  fake.cap = 5;
  fake.refuse_above = 5;
  fake.workers = {901, 902, 903, 904};  // the library's background (compile) threads
  fake.window = {915};                  // reims-vgpu.wind, last in TID order
  fake.frame = {911, 912, 913, 914};    // m2v-submit, m2v-complete, gpu-service, display-link
  fake.vgpu = {50, 51, 52};             // early-TID rvg-control, rvg-queue-, rvg-lane- threads
  fake.threads = {50, 51, 52, 950, 901, 911, 101, 902, 912, 102, 903, 913, 103, 904, 914, 104, 105, 915, 106};
  FrameHint hint(seam_say, test_seams(), &fake);
  second(hint);
  check(fake.asked == std::vector<size_t>({15, 5}),
        "a capped hint session excludes kLibrary workers first and falls back to five threads");
  check(fake.made.size() == 2 &&
            fake.made[1] == std::vector<int32_t>({950, 915, 911, 912, 913}),
        "the window thread is taken ahead of core frame threads, and early vGPU threads do not displace kFrame");
}

void test_vgpu_threads_above_host_and_workers() {
  Fake fake;
  g = &fake;
  fake.self = 950;
  fake.cap = 6;
  fake.refuse_above = 6;
  fake.workers = {901, 902};
  fake.window = {915};
  fake.frame = {911, 912};
  fake.vgpu = {801, 802, 803};
  fake.threads = {101, 102, 801, 802, 803, 901, 902, 911, 912, 915, 950};
  FrameHint hint(seam_say, test_seams(), &fake);
  second(hint);
  check(fake.made.size() == 2 &&
            fake.made[1] == std::vector<int32_t>({950, 915, 911, 912, 801, 802}),
        "kVgpu threads sit below kFrame and ahead of host and background library threads");
}

void test_workload_increase_on_idle_resume() {
  Fake fake;
  g = &fake;
  fake.threads = {101, 102};
  FrameHint hint(seam_say, test_seams(), &fake);
  hint.report(4000000, 8000000);
  fake.now += 250000000;
  hint.report(4000000, 8000000);
  check(fake.workload_increases.empty(), "no workload increase notification at or under idle gap threshold");
  fake.now += 250000001;
  hint.report(3000000, 8000000);
  check(fake.workload_increases.size() == 1 && fake.workload_increases[0].cpu &&
            fake.workload_increases[0].gpu,
        "idle resume notifies CPU and GPU workload increase");
  fake.now += 10000000;
  hint.report(3000000, 8000000);
  check(fake.workload_increases.size() == 1, "active follow-up frames do not repeat workload increase");

  Fake legacy;
  g = &legacy;
  legacy.threads = {101, 102};
  auto seams = test_seams();
  seams.notify_workload_increase = nullptr;
  FrameHint legacy_hint(seam_say, seams, &legacy);
  legacy_hint.report(4000000, 8000000);
  legacy.now += 250000001;
  legacy_hint.report(3000000, 8000000);
  check(legacy.reports == std::vector<int64_t>({4000000, 12000000}),
        "without API 36 workload increase, idle resume still keeps boosted duration fallback");
}

// Exercise the real /proc name reader. An ordinary host thread precedes the
// decoder helper in the list, but only one slot is left after the reporting thread.
void test_decoder_name() {
  Fake fake;
  g = &fake;
  const auto decoder = static_cast<int32_t>(syscall(SYS_gettid));
  fake.self = 10000001;
  fake.threads = {fake.self, 10000002, decoder};
  fake.refuse_above = 2;
  auto seams = test_seams();
  seams.thread_kind = nullptr;
  FrameHint hint(seam_say, seams, &fake);
  char saved[16] = {};
  pthread_getname_np(pthread_self(), saved, sizeof saved);
  pthread_setname_np(pthread_self(), "rvg-helper");
  second(hint);
  pthread_setname_np(pthread_self(), saved);
  check(fake.made.size() == 2 && fake.made.back() == std::vector<int32_t>({fake.self, decoder}),
        "a command buffer decoder helper precedes ordinary host threads");
}

void test_timeout_samples() {
  Fake fake;
  g = &fake;
  fake.threads = {101, 102};
  fake.now = 5000000000;
  FrameHint hint(seam_say, test_seams(), &fake);
  hint.report(5000000, 8000000);
  fake.now += 50000000;
  hint.report(50000000, 8000000, false);
  check(fake.reports == std::vector<int64_t>({5000000, 50000000}),
        "a timed-out present still reports its elapsed time to the hint service");
  fake.now += 950000000;
  hint.report(6000000, 8000000);
  check(logged("2 frames in") == 1 && logged("longest 6.0") == 1 && logged("longest 50.0") == 0,
        "only confirmed draws enter swap-to-picture median and longest times");
  check(logged("1 presents timed out") == 1,
        "timed-out presents are counted separately");

  Fake only_timeouts;
  g = &only_timeouts;
  only_timeouts.threads = {101};
  only_timeouts.now = 1000000000;
  FrameHint timeout_hint(seam_say, test_seams(), &only_timeouts);
  timeout_hint.report(50000000, 8000000, false);
  only_timeouts.now += 1000000000;
  timeout_hint.report(50000000, 8000000, false);
  check(only_timeouts.reports.size() == 2 && logged("0 frames drawn") == 1 &&
            logged("2 presents timed out") == 1,
        "a second of only timeouts logs them without a swap-to-picture sample");
}

void test_reporter_moves() {
  Fake fake;
  g = &fake;
  fake.threads = {101, 102, 103, 104, 105};
  fake.window = {105};
  fake.self = 101;
  fake.refuse_above = fake.cap = 3;
  FrameHint hint(seam_say, test_seams(), &fake);
  second(hint);
  fake.self = 104;
  second(hint);
  check(fake.sets == 0, "a reporter handoff respects the scan interval");
  second(hint);
  check(fake.sets == 1 && fake.set_to.back() == std::vector<int32_t>({104, 105, 101}),
        "a different reporter joins the capped set without changing the process roster");
  fake.refuse_above = 0;
  fake.self = 103;
  for (int i = 0; i < 6; ++i) second(hint);
  check(fake.sets == 2 && fake.closes == 0 && fake.reports.size() == 9,
        "a refused reporter update keeps reporting without retrying every scan");
}

void test_reporter_after_worker_rename() {
  Fake fake;
  g = &fake;
  fake.threads = {101, 102, 103, 104};
  fake.self = 101;
  fake.refuse_above = fake.cap = 3;
  FrameHint hint(seam_say, test_seams(), &fake);
  second(hint);
  fake.workers = {102};
  fake.self = 104;
  second(hint);
  second(hint);
  check(fake.sets == 1 && fake.set_to.back() == std::vector<int32_t>({104, 101, 103}),
        "renaming a selected worker allows an equal-sized reporter handoff");
}


void test_guest_session() {
  Fake fake;
  g = &fake;
  fake.threads = {101, 102};
  fake.guests = {{500, "SpringBoard"}, {501, "backboardd"}};
  FrameHint hint(seam_say, test_seams(), &fake);
  hint.add_guest(500);
  hint.add_guest(501);
  hint.add_guest(777);  // no such thread
  hint.report(5000000, 8000000);
  check(fake.made.size() == 2 && fake.made[0] == std::vector<int32_t>({101, 102}) &&
            fake.made[1] == std::vector<int32_t>({500, 501}),
        "iOS's threads get a session of their own beside the host's");
  check(fake.reports == std::vector<int64_t>({5000000, 5000000}), "each frame is reported to both sessions");
  check(fake.targets == std::vector<int64_t>({6000000, 6000000}), "both sessions take the frame's target");

  fake.guests.erase(500);
  fake.now += 1000000000;
  hint.report(5000000, 8000000);
  check(fake.sets == 0, "a guest thread's end waits for the two-second scan");
  fake.now += 1000000000;
  hint.report(5000000, 8000000);
  check(fake.set_to.size() == 1 && fake.set_to[0] == std::vector<int32_t>({501}),
        "a guest thread that ended leaves the session");

  fake.guests[501] = "SpringBoard";  // the id is another thread's now
  fake.guests[502] = "MobileSafari";
  hint.add_guest(502);
  fake.now += 10000000;
  hint.report(5000000, 8000000);
  check(fake.set_to.size() == 2 && fake.set_to[1] == std::vector<int32_t>({502}),
        "a newly named thread joins at once, a renamed id leaves");

  fake.guests.clear();
  fake.now += 2000000000;
  hint.report(5000000, 8000000);
  check(fake.closes == 1, "with none of iOS's threads left, its session closes");
}

void test_guest_resume_and_refusal() {
  Fake fake;
  g = &fake;
  fake.threads = {101};
  fake.guests = {{500, "a"}, {501, "b"}, {502, "c"}, {503, "d"}};
  fake.refuse_above = 1;
  FrameHint hint(seam_say, test_seams(), &fake);
  for (int32_t tid : {500, 501, 502, 503}) hint.add_guest(tid);
  hint.report(5000000, 8000000);
  check(fake.made.size() == 4 && fake.made[3] == std::vector<int32_t>({503}),
        "a refused guest session is tried with the latest named half, down to one");
  fake.now += 300000000;
  hint.report(5000000, 8000000);
  check(fake.workload_increases.size() == 2, "idle resume notifies both sessions");
}
void test_library_threads_excluded_at_all_counts() {
  // <= 32 total threads: kLibrary workers never enter the session, and worker churn does not call setThreads.
  {
    Fake fake;
    g = &fake;
    fake.window = {101};
    fake.frame = {102, 103};
    fake.vgpu = {104};
    fake.workers = {201, 202, 203, 204};
    fake.threads = {101, 102, 103, 104, 201, 202, 203};
    FrameHint hint(seam_say, test_seams(), &fake);
    second(hint);
    check(fake.made.size() == 1 && fake.made[0] == std::vector<int32_t>({101, 102, 103, 104}),
          "kLibrary workers are excluded when total threads <= 32");
    fake.threads.push_back(204);
    second(hint);
    second(hint);
    check(fake.sets == 0, "spawning a kLibrary worker does not churn the ADPF session");
  }
  // > 32 total threads: kLibrary workers are excluded and 32-thread ceiling is preserved.
  {
    Fake fake;
    g = &fake;
    fake.self = 500;
    for (int32_t tid = 101; tid <= 135; ++tid) fake.threads.push_back(tid);
    for (int32_t tid = 201; tid <= 208; ++tid) {
      fake.workers.push_back(tid);
      fake.threads.push_back(tid);
    }
    fake.threads.push_back(500);
    FrameHint hint(seam_say, test_seams(), &fake);
    second(hint);
    bool has_worker = false;
    if (!fake.made.empty()) {
      for (int32_t tid : fake.made[0])
        if (tid >= 201 && tid <= 208) has_worker = true;
    }
    check(fake.made.size() == 1 && fake.made[0].size() == 32 && !has_worker,
          "over 32 threads, session preserves the 32-thread cap and excludes all kLibrary workers");
  }
}

void test_live_tid_retry_on_transient_exit() {
  // On create: a transient exited TID causes EINVAL, live refresh drops it and succeeds without shrinking.
  {
    Fake fake;
    g = &fake;
    fake.cap = 5;
    fake.refuse_tid = 999;
    fake.drop_refused_tid_on_next_scan = true;
    fake.threads = {101, 102, 103, 104, 105, 106, 107, 108, 109, 999};
    FrameHint hint(seam_say, test_seams(), &fake);
    second(hint);
    check(fake.asked == std::vector<size_t>({10, 9}),
          "transient exited TID triggers one live-TID refresh and retries without shrinking");
    check(fake.made.size() == 2 &&
              fake.made[1] == std::vector<int32_t>({101, 102, 103, 104, 105, 106, 107, 108, 109}),
          "retried session keeps all nine live threads");
    check(logged("was refused") == 0, "recovered transient-TID refusal is not logged as a refusal");
  }
  // On setThreads: same recovery without shrinking an existing session.
  {
    Fake fake;
    g = &fake;
    fake.cap = 5;
    fake.threads = {101, 102, 103, 104, 105, 106};
    FrameHint hint(seam_say, test_seams(), &fake);
    second(hint);
    fake.refuse_tid = 888;
    fake.drop_refused_tid_on_next_scan = true;
    fake.threads = {101, 102, 103, 104, 105, 106, 107, 888};
    second(hint);
    second(hint);
    check(fake.sets == 2 &&
              fake.set_to.back() == std::vector<int32_t>({101, 102, 103, 104, 105, 106, 107}),
          "setThreads failure from a transient exited TID recovers via live-TID retry without shrinking");
  }
}

void test_concurrent_rename_during_adpf_selection() {
  static int calls = 0;
  calls = 0;
  Fake fake;
  g = &fake;
  // 33 threads initially qualify (> kMaxSessionThreads = 32), triggering preferred() ranking.
  // If thread_kind were called twice, threads 1001..1005 would flip to kLibrary on the second pass
  // and shrink ranked below 32. Single-pass classification keeps 32 valid entries.
  for (int i = 0; i < 33; ++i) fake.threads.push_back(1000 + i);
  auto seams = test_seams();
  seams.thread_kind = [](int32_t tid) {
    ++calls;
    if (calls > 33 && tid >= 1001 && tid <= 1005) return FrameHint::ThreadKind::kLibrary;
    return FrameHint::ThreadKind::kHost;
  };
  FrameHint hint(seam_say, seams, &fake);
  second(hint);
  check(calls == 33, "thread_kind is queried once per thread per scan");
  check(fake.asked.size() == 1 && fake.asked[0] == 32 && fake.made[0].size() == 32,
        "ADPF session count matches ranked threads with no out-of-bounds read");
}

}  // namespace

// A HAL with no sessions is asked for none over iOS's threads either.
void test_no_hal_no_guest_session() {
  Fake fake;
  g = &fake;
  fake.rate = -1;
  fake.refuse_above = 0;
  fake.threads = {101};
  fake.guests = {{500, "SpringBoard"}};
  FrameHint hint(seam_say, test_seams(), &fake);
  hint.add_guest(500);
  second(hint);
  second(hint);
  check(fake.asked == std::vector<size_t>({1}) && logged("iOS's") == 0,
        "without a HAL, no session of iOS's threads is asked for");
}

void test_shell_and_refresh() {
  Fake fake;
  g = &fake;
  fake.threads = {101};
  FrameHint hint(seam_say, test_seams(), &fake);
  for (int tid = 500; tid < 550; ++tid) {
    fake.guests[tid] = tid == 500 ? "SpringBoard" : tid == 501 ? "backboardd" : "app";
    hint.add_guest(tid);
  }
  hint.report(4000000, 8000000);
  const auto& ids = fake.made.back();
  check(ids.size() == 32 && ids[0] == 500 && ids[1] == 501 && ids[2] == 520 && ids.back() == 549,
        "shell and compositor keep one slot each beside the latest 30 apps");
  hint.report(40000000, 16000000);
  check(fake.targets.size() == 2, "slow frame holds both ADPF targets on refresh drop");
  hint.report(9000000, 16000000);
  check(fake.targets.size() == 4 && fake.targets.back() == 12000000, "recovery relaxes both targets");
  hint.report(40000000, 8000000);
  hint.report(40000000, 16000000);
  fake.now += 150000000;
  hint.report(40000000, 16000000);
  fake.now += 150000000;
  hint.report(40000000, 16000000);
  check(fake.targets.size() == 8 && fake.targets.back() == 12000000, "sustained spike boost expires");
}

void test_worker_cpu_delta_and_client_tier() {
  check(FrameHint::classify_comm("gpu-client-1") == FrameHint::ThreadKind::kVgpuWorker,
        "gpu-client-* is classified as kVgpuWorker, not kHost");
  check(FrameHint::classify_comm("rvg-control") == FrameHint::ThreadKind::kVgpuCore,
        "rvg-control is classified as kVgpuCore");
  check(FrameHint::classify_comm("rvg-queue-0") == FrameHint::ThreadKind::kVgpuWorker,
        "rvg-queue-0 is classified as kVgpuWorker");
  static std::unordered_map<int32_t, uint64_t> cpu;
  cpu.clear();
  Fake fake;
  g = &fake;
  fake.self = 1;
  fake.frame = {2};
  fake.vgpu = {3};
  // 1 self + 1 frame + 1 core + 30 idle queues (4..33) = 33 (> 32 cap).
  fake.threads.push_back(1);
  fake.threads.push_back(2);
  fake.threads.push_back(3);
  for (int32_t t = 4; t <= 33; ++t) {
    fake.threads.push_back(t);
    cpu[t] = 1000;
  }
  FrameHint::Seams s = test_seams();
  s.thread_kind = [](int32_t tid) {
    if (tid == 1) return FrameHint::ThreadKind::kWindow;
    if (tid == 2) return FrameHint::ThreadKind::kFrame;
    if (tid == 3) return FrameHint::ThreadKind::kVgpuCore;
    return FrameHint::ThreadKind::kVgpuWorker;
  };
  s.thread_cpu_ns = [](int32_t tid) { return cpu[tid]; };
  FrameHint hint(seam_say, s, &fake);
  hint.report(4000000, 16000000);
  // Add an active client/queue thread (tid 40) with a large CPU delta and rescan.
  fake.threads.push_back(40);
  cpu[40] = 50000000;
  fake.now += 3000000000LL;
  hint.report(4000000, 16000000);
  cpu[40] += 50000000;
  fake.threads.push_back(41);
  cpu[41] = 1000;
  fake.now += 3000000000LL;
  hint.report(4000000, 16000000);
  // Tiny sub-0.5 ms jitter on an unheld worker must not evict a held idle worker.
  size_t set_count = fake.set_to.size();
  fake.threads.push_back(42);
  cpu[42] = 100000;
  fake.now += 3000000000LL;
  hint.report(4000000, 16000000);
  check(fake.set_to.size() == set_count, "sub-0.5ms jitter does not churn setThreads");
  const auto& last = fake.set_to.empty() ? fake.made.back() : fake.set_to.back();
  check(std::find(last.begin(), last.end(), 3) != last.end(),
        "kVgpuCore singleton stays in ADPF session");
  check(std::find(last.begin(), last.end(), 40) != last.end(),
        "high-CPU-delta worker evicts idle held boot queues");
}

void test_workload_reset_and_report2() {
  static int reset_calls = 0;
  static int inc_calls = 0;
  static int report2_calls = 0;
  static int report1_calls = 0;
  static int report2_rc = 0;
  static int64_t wd_start = 0, wd_total = 0, wd_cpu = 0;
  struct FakeWd {};
  static FakeWd wd;
  reset_calls = inc_calls = report2_calls = report1_calls = 0;
  report2_rc = 0;
  wd_start = wd_total = wd_cpu = 0;
  Fake fake;
  g = &fake;
  fake.self = 1;
  fake.threads = {1, 2};
  fake.now = 1000000000LL;
  FrameHint::Seams s = test_seams();
  s.notify_workload_reset = [](void*, bool cpu, bool gpu, const char*) {
    if (cpu && !gpu) ++reset_calls;
    return 0;
  };
  s.notify_workload_increase = [](void*, bool cpu, bool gpu, const char*) {
    if (cpu && gpu) ++inc_calls;
    return 0;
  };
  s.work_duration_create = []() -> void* { return &wd; };
  s.work_duration_release = [](void*) {};
  s.work_duration_set_start = [](void*, int64_t ns) { wd_start = ns; };
  s.work_duration_set_total = [](void*, int64_t ns) { wd_total = ns; };
  s.work_duration_set_cpu = [](void*, int64_t ns) { wd_cpu = ns; };
  s.report2 = [](void*, void*) {
    ++report2_calls;
    return report2_rc;
  };
  s.report = [](void*, int64_t) {
    ++report1_calls;
    return 0;
  };
  FrameHint hint(seam_say, s, &fake);
  hint.report(4000000, 16000000);
  check(reset_calls == 0, "first frame does not fire workload reset");
  check(report2_calls == 1 && report1_calls == 0, "report2 used when available");
  check(wd_start == 1000000000LL - 4000000 && wd_total == 4000000 && wd_cpu == 4000000,
        "report2 receives start, total, and cpu durations");
  // Continuous 16 ms frame: no reset.
  fake.now += 16000000LL;
  hint.report(4000000, 16000000);
  check(reset_calls == 0, "continuous frames do not fire workload reset");
  // 120 ms pause (>100 ms, <=250 ms): fires notifyWorkloadReset.
  fake.now += 120000000LL;
  hint.report(5000000, 16000000);
  check(reset_calls == 1, "pause >100ms fires notifyWorkloadReset");
  // Falling back when report2 returns non-zero.
  report2_rc = -1;
  fake.now += 16000000LL;
  hint.report(5000000, 16000000);
  check(report1_calls == 1, "report2 failure falls back to reportActualWorkDuration");
}

void test_compile_spike_hint() {
  static int spike_calls = 0;
  static bool spike_cpu = false, spike_gpu = true;
  static std::string spike_name;
  spike_calls = 0;
  spike_cpu = false;
  spike_gpu = true;
  spike_name.clear();
  Fake fake;
  g = &fake;
  fake.self = 1;
  fake.threads = {1, 2};
  fake.now = 1000000000LL;
  FrameHint::Seams s = test_seams();
  s.notify_workload_spike = [](void*, bool cpu, bool gpu, const char* name) {
    ++spike_calls;
    spike_cpu = cpu;
    spike_gpu = gpu;
    spike_name = name ? name : "";
    return 0;
  };
  FrameHint hint(seam_say, s, &fake);
  // Before session creation: no-op.
  hint.notify_compile_spike();
  check(spike_calls == 0, "compile spike is a no-op before session exists");
  // Create session.
  hint.report(4000000, 16000000);
  hint.notify_compile_spike();
  check(spike_calls == 1 && spike_cpu && !spike_gpu && spike_name == "idroid-shader-compile",
        "compile spike fires CPU-only hint with debug name");
  // Coalesced within 100 ms.
  fake.now += 50000000LL;
  hint.notify_compile_spike();
  check(spike_calls == 1, "compile spike coalesces within 100 ms");
  // Fires again after 100 ms.
  fake.now += 60000000LL;
  hint.notify_compile_spike("idroid-custom-compile");
  check(spike_calls == 2 && spike_name == "idroid-custom-compile",
        "compile spike fires again after 100 ms");
}

void test_guest_burst_coalescing() {
  Fake fake;
  g = &fake;
  fake.threads = {101};
  fake.guests = {{500, "SpringBoard"}};
  FrameHint hint(seam_say, test_seams(), &fake);
  hint.add_guest(500);
  hint.report(5000000, 8000000);
  check(fake.made.size() == 2, "burst test creates initial guest session");
  const int initial_sets = fake.sets;
  fake.now += 300000000;  // past kGuestBurstNs

  // First non-compositor guest after cooldown joins immediately; the next 9 coalesce.
  for (int i = 0; i < 10; ++i) {
    const int32_t tid = 600 + i;
    fake.guests[tid] = "app" + std::to_string(i);
    hint.add_guest(tid);
    fake.now += 10000000;
    hint.report(5000000, 8000000);
    if (i == 0) {
      check(fake.sets == initial_sets + 1 &&
                fake.set_to.back() == std::vector<int32_t>({500, 600}),
            "first guest after cooldown joins immediately");
    }
  }
  check(fake.sets == initial_sets + 1,
        "rapid non-compositor guest burst coalesces inside 250 ms window");

  // Advance past cooldown and verify all 9 pending guests apply in one setThreads call.
  fake.now += 260000000;
  hint.report(5000000, 8000000);
  check(fake.sets == initial_sets + 2 && fake.set_to.back().size() == 11,
        "pending burst guests apply together after cooldown");

  // A compositor promotion arriving 10 ms into a burst bypasses cooldown immediately.
  fake.guests[700] = "appX";
  hint.add_guest(700);
  fake.now += 10000000;
  hint.report(5000000, 8000000);
  check(fake.sets == initial_sets + 2,
        "non-compositor guest waits inside fresh cooldown");
  fake.guests[701] = "backboardd";
  hint.add_guest(701);
  fake.now += 10000000;
  hint.report(5000000, 8000000);
  check(fake.sets == initial_sets + 3 &&
            std::find(fake.set_to.back().begin(), fake.set_to.back().end(), 701) !=
                fake.set_to.back().end(),
        "compositor promotion bypasses guest burst cooldown");

  // When guest sessions are refused, rapid non-compositor additions coalesce instead of
  // retrying create on every report.
  {
    Fake ref;
    g = &ref;
    ref.threads = {101};
    ref.guests = {{800, "AppA"}};
    auto seams = test_seams();
    seams.create = [](void*, const int32_t* tids, size_t size, int64_t) -> void* {
      static int host_tok;
      if (size == 1 && tids[0] == 101) return &host_tok;
      ++g->creates;
      return nullptr;
    };
    FrameHint refused(seam_say, seams, &ref);
    refused.add_guest(800);
    refused.report(5000000, 8000000);
    const int after_first = ref.creates;
    check(after_first == 1, "initial refused guest session attempts create once");
    for (int i = 1; i <= 5; ++i) {
      ref.guests[800 + i] = "App" + std::to_string(i);
      refused.add_guest(800 + i);
      ref.now += 10000000;
      refused.report(5000000, 8000000);
    }
    check(ref.creates == after_first,
          "refused guest session coalesces rapid non-compositor bursts");
    ref.now += 260000000;
    refused.report(5000000, 8000000);
    check(ref.creates == after_first + 4,
          "refused guest session retries once (halving 6->3->2->1) after burst cooldown");
  }
}

int main() {
  check(frame_hint_period(8333333, 60) == 16666666, "60 Hz guest on 120 Hz panel");
  check(frame_hint_period(16666666, 30) == 33333333, "30 Hz guest on 60 Hz panel");
  check(frame_hint_period(25000000, 60) == 25000000, "slower physical refresh wins");
  check(frame_hint_period(8333333, 0) == 8333333, "auto retains physical refresh");
  check(frame_hint_period(0, 60) == 0, "missing timing stays missing");
  test_shell_and_refresh();
  test_frame_policy();
  test_timeout_samples();
  test_thread_cap();
  test_cap_after_refusal();
  test_refused_then_smaller();
  test_no_retry_while_threads_stand();
  test_all_refused_is_not_retried();
  test_no_hal_is_not_retried();
  test_no_rate_but_session_taken();
  test_growth_after_a_session();
  test_recreate_without_set_threads();
  test_frame_threads_prioritized();
  test_workload_increase_on_idle_resume();
  test_vgpu_threads_above_host_and_workers();
  test_decoder_name();
  test_reporter_moves();
  test_reporter_after_worker_rename();
  test_guest_session();
  test_guest_resume_and_refusal();
  test_no_hal_no_guest_session();
  test_library_threads_excluded_at_all_counts();
  test_live_tid_retry_on_transient_exit();
  test_concurrent_rename_during_adpf_selection();
  test_worker_cpu_delta_and_client_tier();
  test_workload_reset_and_report2();
  test_compile_spike_hint();
  test_guest_burst_coalescing();
  if (failures) {
    fprintf(stderr, "%d failed\n", failures);
    return 1;
  }
  printf("all passed\n");
  return 0;
}
