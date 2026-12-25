// SPDX-License-Identifier: GPL-3.0-or-later

// The host's part of each frame, timed against the panel's refresh for Android's performance
// hints (APerformanceHint, API 33).
//
// A frame of the compositor's crosses this process in stages: its command buffers, which the
// library takes from the guest, turns into Vulkan work and submits; their completion, which
// the guest's swap waits for; and the swap's present, whose surface the window draws. Each stage
// is short, and each runs on a thread of this process that wakes for it, on a CPU the kernel's
// governor keeps slow while each thread's load looks light. The compositor draws into two
// surfaces, and starts a frame only once the frame two before is off its surface: where the
// stages add up to more than a refresh, the next frame starts a refresh late.
//
// So this process keeps one hint session of its threads, the way a game's renderer does, and
// reports each present to it: for a frame the window drew, how long it took from the compositor's
// swap (ikernel's SwapEnd) to the window's picture of it; for a present whose wait timed out, the
// elapsed time until that timeout, which still tells ADPF that the frame stalled. Only confirmed
// draws enter the logged swap-to-picture times. The target is three quarters of the
// refresh period. After an idle gap the first report requests extra headroom (and notifies API
// 36+ PowerHAL of both CPU and GPU workload increases via APerformanceHint_notifyWorkloadIncrease),
// while the log keeps the measured time. A Pixel 11 Pro (PowerVR CXTP-48-1536) dragging its Home Screen
// at 120 Hz showed 83 to 93 frames a second
// with no session (--no-frame-hint) and 100 to 109 with one over this process's threads
// (**measured** 2026-12-11, docs/gpu/powervr.md); one over a single stage's threads did little,
// one of no thread of this process's (the GPU's headroom alone) nothing, and one over the
// compositor's threads in the guest no more than this one.
//
// This is an ordinary session. Try every thread first, even on devices that advertise a
// smaller limit for graphics pipeline sessions. Some devices refuse the full set (47 threads
// on a OnePlus CPH2651) but accept the advertised count (5). After a refusal, try that count if
// smaller, then halve down to one. Prefer the thread reporting the frame, then the window and
// core translation/display threads (`reims-vgpu.wind`, `m2v-submit`, `m2v-complete`,
// `gpu-service`, `display-link`), then frame-critical vGPU control/queue/lane/helper/surface
// threads (`rvg-control`, `rvg-refresh`, `rvg-ring0-*`, `rvg-queue-*`, `rvg-lane-*`,
// `rvg-helper`, `rvg-surfaces-*`),
// then the host's own threads, then the library's background workers (its shader compile pool and
// age timers): under a cap of five neither early-TID vGPU threads nor workers displace core frame
// threads.
//
// iOS's own threads carry the frame too, and on a phone's slower cores they are most of its time:
// the compositor's render thread, and the main thread of the app the screen shows (SpringBoard
// drawing Home), whose layout of a page as it begins to move took 60 to 130 ms on a Pixel 9
// (Tensor G4), mostly on its middle cores at 0.6 to 2 GHz. ikernel names those threads
// (kernel/gpu_link.h's kFrameThread): the thread that gives the compositor's swaps, and the main
// thread of each process iOS spawned as an app, which XNU runs at user-interactive QoS. They go
// in a second session, so that they displace none of this process's, with the same target and
// reports: Android then holds SpringBoard's main thread at uclamp_min 722 and the render thread at
// 480 while frames run long, where both had 0. Swipes across the Home Screen, App Library and
// Control Center on the Pixel 9's 60 Hz panel missed 17.0% of refreshes against 17.7% before.
// For the guest session only, the CPU time of the busiest participating app main thread
// between reports bounds the reported work from below (guest_work.hpp).
//
// Never hand over more than 32 ids, however many threads there are: a refusal is recoverable,
// but one vendor's powerhal copies the ids into a 128-byte field (32 ids) without checking the
// count first, and a session of 45 overflowed it into a host kernel panic (#983). Over 32 the
// preferred order is tried truncated, and a refusal still falls back as below.
//
// Guest processes come and go with their threads. Scan at most once every two seconds and
// retry only when the full set changes, including after a refusal. API 34 can update a live
// session with setThreads. API 33 needs a new session.
//
// Some phones' power HALs have no hint sessions at all. Their service reports a preferred
// update rate of -1 and refuses every session from every process, the foreground app's
// included (a Galaxy S21 Ultra, SM-G998B, Android 15: `dumpsys performance_hint` shows
// `HAL Support: false`; **measured** 2026-12-14). When a session is refused and that rate is
// negative, log the reason once and stop. The check runs only after even a single thread is
// refused. Do not scan threads again or ask for another session.
#pragma once
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

// A 120 Hz panel can still be presenting a 30 or 60 Hz guest. Bound
// only the ADPF workload rate, leaving physical display timing intact.
inline int64_t frame_hint_period(int64_t panel_ns, int limit_hz) {
  if (panel_ns <= 0 || (limit_hz != 30 && limit_hz != 60)) return panel_ns;
  return std::max<int64_t>(panel_ns, 1000000000LL / limit_hz);
}

#include "guest_work.hpp"

class FrameHint {
  using GetManager = void* (*)();
  using CreateSession = void* (*)(void* manager, const int32_t* tids, size_t size, int64_t target_ns);
  using UpdateTarget = int (*)(void* session, int64_t target_ns);
  using ReportActual = int (*)(void* session, int64_t actual_ns);
  using CloseSession = void (*)(void* session);
  using SetThreads = int (*)(void* session, const pid_t* tids, size_t size);
  using MaxThreads = int (*)(void* manager);
  using NotifyWorkloadIncrease = int (*)(void* session, bool cpu, bool gpu, const char* debug_name);
  using NotifyWorkloadReset = int (*)(void* session, bool cpu, bool gpu, const char* debug_name);
  using NotifyWorkloadSpike = int (*)(void* session, bool cpu, bool gpu, const char* debug_name);
  using ReportActual2 = int (*)(void* session, void* work_duration);
  using WorkDurationCreate = void* (*)();
  using WorkDurationRelease = void (*)(void* work_duration);
  using WorkDurationSetInt64 = void (*)(void* work_duration, int64_t nanos);
  using PreferredRate = int64_t (*)(void* manager);
  static constexpr int64_t kWorkloadResetGapNs = 100'000'000;  // 100 ms pause resets PowerHAL model
  static constexpr int64_t kCompileSpikeCooldownNs = 100'000'000;  // coalesce compile spike hints

 public:
  // What a thread is, for the fallback ranking: the window that draws the frame, a core
  // translation/display thread, singleton core vGPU control/surface threads, per-queue/lane/client
  // workers (ranked by CPU delta), the host's other threads, and the library's background workers.
  enum class ThreadKind { kWindow, kFrame, kVgpuCore, kVgpuWorker, kHost, kLibrary };

  // Accept numbered workers and the unnumbered names proposed in #1802.
  static ThreadKind classify_comm(const char* comm) {
    const auto matches_worker = [comm](const char* prefix, size_t length) {
      return strncmp(comm, prefix, length) == 0 &&
             (comm[length] == '-' || comm[length] == '\n' || comm[length] == '\0');
    };
    const auto matches_indexed = [comm](const char* prefix, size_t length) {
      if (strncmp(comm, prefix, length) != 0) return false;
      const char* p = comm + length;
      if (*p < '0' || *p > '9') return false;
      while (*p >= '0' && *p <= '9') ++p;
      return *p == '\0' || *p == '\n';
    };
    if (strncmp(comm, "reims-vgpu.wind", 15) == 0) return ThreadKind::kWindow;
    if (strncmp(comm, "m2v-submit", 10) == 0 || strncmp(comm, "m2v-complete", 12) == 0 ||
        strncmp(comm, "gpu-service", 11) == 0 || strncmp(comm, "display-link", 12) == 0)
      return ThreadKind::kFrame;
    if (strncmp(comm, "rvg-control", 11) == 0 || strncmp(comm, "rvg-refresh", 11) == 0 ||
        strncmp(comm, "rvg-ring0-", 10) == 0 || matches_worker("rvg-helper", 10) ||
        strncmp(comm, "rvg-surfaces-", 13) == 0 || strncmp(comm, "rvg-into-pages", 14) == 0 ||
        strncmp(comm, "reims-vgpu.rt-h", 15) == 0 || strncmp(comm, "reims-vgpu.page", 15) == 0 ||
        matches_indexed("rvg-views-", 10))
      return ThreadKind::kVgpuCore;
    if (matches_worker("rvg-queue", 9) || matches_worker("rvg-lane", 8) ||
        strncmp(comm, "gpu-client-", 11) == 0)
      return ThreadKind::kVgpuWorker;
    if (strncmp(comm, "reims-vgpu", 10) == 0 || strncmp(comm, "rvg-", 4) == 0)
      return ThreadKind::kLibrary;
    return ThreadKind::kHost;
  }

  // Whether `tid` is currently a live thread in this process (avoids VFS /proc access and
  // rejects TIDs recycled into another process).
  static bool proc_thread_alive(int32_t tid) {
    return tid > 0 && syscall(SYS_tgkill, getpid(), static_cast<pid_t>(tid), 0) == 0;
  }

  // The hint service's functions, this process's threads and clock, and what each of those
  // threads is: the platform's below, a test's where it gives them.
  struct Seams {
    std::vector<int32_t> (*threads)() = nullptr;
    int64_t (*now)() = nullptr;
    int32_t (*self)() = nullptr;
    ThreadKind (*thread_kind)(int32_t tid) = nullptr;
    // Cumulative CPU time in ns for `tid` (schedstat field 1); 0 on read error.
    uint64_t (*thread_cpu_ns)(int32_t tid) = nullptr;
    // Whether a thread of this process still exists before handing a cached snapshot to ADPF.
    bool (*thread_alive)(int32_t tid) = nullptr;
    // A guest thread's name, false where the thread is gone: one that is gone or now another's
    // leaves the guest's session.
    bool (*guest_comm)(int32_t tid, char (&comm)[64]) = nullptr;
    GuestWork::Read guest_runtime = nullptr;  // empty for swap-to-picture reports alone
    CreateSession create = nullptr;
    UpdateTarget update_target = nullptr;
    ReportActual report = nullptr;
    CloseSession close = nullptr;
    SetThreads set_threads = nullptr;
    MaxThreads max_threads = nullptr;
    NotifyWorkloadIncrease notify_workload_increase = nullptr;
    NotifyWorkloadReset notify_workload_reset = nullptr;
    NotifyWorkloadSpike notify_workload_spike = nullptr;
    ReportActual2 report2 = nullptr;
    WorkDurationCreate work_duration_create = nullptr;
    WorkDurationRelease work_duration_release = nullptr;
    WorkDurationSetInt64 work_duration_set_start = nullptr;
    WorkDurationSetInt64 work_duration_set_total = nullptr;
    WorkDurationSetInt64 work_duration_set_cpu = nullptr;
    // Never load/call AWorkDuration_setActualGpuDurationNanos (Pixel PowerHAL drops hints when gpu_ns > cpu_ns).
    PreferredRate preferred_rate = nullptr;  // negative where the power HAL has no sessions
  };

  ~FrameHint() {
    if (work_duration_ && seams_.work_duration_release) {
      seams_.work_duration_release(work_duration_);
      work_duration_ = nullptr;
    }
  }

  // `say` writes a line of the host's log.
  explicit FrameHint(void (*say)(const char* fmt, ...), bool guest_work = true) : say_(say) {
    defaults();
    if (guest_work) seams_.guest_runtime = &GuestWork::runtime;
  }

  // A test's: the service and the process as `seams` gives them, with `manager` its own.
  FrameHint(void (*say)(const char* fmt, ...), const Seams& seams, void* manager)
      : say_(say), seams_(seams), manager_(manager) {
    defaults();
    loaded_ = true;
  }

  // A present against a refresh of `period_ns`: `actual_ns` after the compositor's swap for a
  // frame the window drew (`drawn`), or the elapsed time until the present wait timed out. Both
  // durations reach the hint service; only confirmed draws are logged as swap-to-picture times.
  // Nothing for a time of none, or one a second or more (a guest that stood still, not a frame).
  void report(int64_t actual_ns, int64_t period_ns, bool drawn = true) {
    if (actual_ns <= 0 || period_ns <= 0 || actual_ns >= kSecondNs) return;
    std::lock_guard<std::mutex> hold(lock_);
    if (unsupported_ || !load()) return;
    const int64_t now = seams_.now();
    const int64_t effective_target = (period_ns * 3) / 4;
    // Start ADPF sessions at the real panel refresh target (e.g. 6.25 ms at 120 Hz)
    // instead of anchoring PowerHAL to 16.67 ms on createSession.
    initial_target_ns_ = effective_target;
    const bool rescan = threads_at_ < 0 || now - threads_at_ >= kThreadRefreshNs;
    if (rescan) update_threads(now);
    if (unsupported_) return;
    const bool new_guest = !guest_session_;
    // Coalesce bursts of non-compositor guest additions to at most one /proc scan and Binder
    // setThreads per kGuestBurstNs, while still applying initial creation, compositor promotions,
    // and isolated app launches immediately.
    const bool guest_urgent =
        guest_compositor_changed_ || (!guest_session_ && !guest_refused_ && guests_changed_) ||
        (guests_changed_ &&
         (last_guest_change_at_ < 0 || now - last_guest_change_at_ >= kGuestBurstNs));
    if (rescan || guest_urgent) {
      const bool by_change = guests_changed_;
      update_guests();
      if (by_change) last_guest_change_at_ = now;
      if (seams_.guest_runtime) {
        std::vector<int32_t> apps;
        for (const auto& g : guests_)
          if (g.comm != "backboardd" && g.comm != "backboardd\n" &&
              g.comm != "SpringBoard" && g.comm != "SpringBoard\n" &&
              std::binary_search(guest_tids_.begin(), guest_tids_.end(), g.tid))
            apps.push_back(g.tid);
        guest_work_.members(apps);
      }
    }
    if (!session_ && !guest_session_) return;
    // Avoid relaxing ADPF in the middle of a refresh-rate drop and a slow
    // frame. Bound the boost so a sustained overload cannot pin it forever.
    const bool spike = actual_ns > period_ns && last_report_at_ >= 0 && now - last_report_at_ <= kIdleGapNs;
    if (!spike || effective_target <= target_ns_) hold_since_ = -1;
    else if (hold_since_ < 0) hold_since_ = now;
    const bool hold_target = hold_since_ >= 0 && now - hold_since_ < kIdleGapNs;
    if (session_ && !hold_target && effective_target != target_ns_ &&
        seams_.update_target(session_, effective_target) == 0)
      target_ns_ = effective_target;
    if (guest_session_ && (new_guest || !hold_target || effective_target < guest_target_ns_) &&
        effective_target != guest_target_ns_ &&
        seams_.update_target(guest_session_, effective_target) == 0)
      guest_target_ns_ = effective_target;
    int64_t reported_ns = actual_ns;
    const int64_t gap_ns = last_report_at_ >= 0 ? now - last_report_at_ : -1;
    const bool resume = gap_ns > kIdleGapNs;
    const bool reset_gap = gap_ns > kWorkloadResetGapNs;
    if (resume) reported_ns = std::max(actual_ns, effective_target * 2);
    last_report_at_ = now;
    const bool refresh_drop_spike = spike && effective_target > target_ns_;
    const int64_t start_ns = now > actual_ns ? now - actual_ns : 1;
    const bool use_report2 = seams_.report2 && seams_.work_duration_create &&
                             seams_.work_duration_release && seams_.work_duration_set_start &&
                             seams_.work_duration_set_total && seams_.work_duration_set_cpu;
    if (use_report2 && !work_duration_) work_duration_ = seams_.work_duration_create();
    int64_t guest_ns = reported_ns;
    if (guest_session_ && seams_.guest_runtime) {
      const int64_t cpu = guest_work_.sample(now, period_ns, seams_.guest_runtime);
      if (drawn && !resume && cpu > 0) {
        guest_ns = std::max(guest_ns, cpu);
        ++guest_samples_;
        guest_cpu_ns_ += cpu;
        if (cpu > reported_ns) ++guest_bounds_;
      }
    }
    auto send = [&](void* session, int64_t duration) {
      if (!session) return 0;
      if (reset_gap && seams_.notify_workload_reset) {
        seams_.notify_workload_reset(session, true, /*gpu=*/false, resume ? "idroid-resume" : "idroid-pause");
      } else if (resume && seams_.notify_workload_increase) {
        seams_.notify_workload_increase(session, true, true, "idroid-resume");
      } else if (refresh_drop_spike && seams_.notify_workload_increase) {
        seams_.notify_workload_increase(session, true, true, "idroid-refresh-drop");
      }
      if (use_report2 && work_duration_) {
        seams_.work_duration_set_start(work_duration_, start_ns);
        seams_.work_duration_set_total(work_duration_, duration);
        seams_.work_duration_set_cpu(work_duration_, duration);
        if (seams_.report2(session, work_duration_) == 0) return 0;
      }
      return seams_.report(session, duration);
    };
    send(session_, reported_ns);
    if (send(guest_session_, guest_ns) && seams_.guest_runtime) ++guest_errors_;
    note(now, actual_ns, drawn);
  }

  // Proactive CPU-only spike hint before a synchronous shader/pipeline compilation burst
  // (API 36+). Coalesced to avoid hitting ADPF's per-app rate limiter.
  void notify_compile_spike(const char* debug_name = "idroid-shader-compile") {
    std::lock_guard<std::mutex> hold(lock_);
    if (unsupported_ || !session_ || !seams_.notify_workload_spike) return;
    const int64_t now = seams_.now();
    if (last_compile_spike_at_ >= 0 && now - last_compile_spike_at_ < kCompileSpikeCooldownNs) return;
    last_compile_spike_at_ = now;
    seams_.notify_workload_spike(session_, true, /*gpu=*/false, debug_name);
  }

  // A thread of iOS's that carries the frame (kFrameThread): it joins the guest's session at the
  // next frame reported. Keep up to kMaxSessionThreads, including the shell and compositor.
  void add_guest(int32_t tid) {
    char comm[64] = {};
    std::lock_guard<std::mutex> hold(lock_);
    if (!seams_.guest_comm(tid, comm)) return;
    for (auto it = guests_.begin(); it != guests_.end(); ++it) {
      if (it->tid != tid) continue;
      if (seams_.guest_runtime) guest_work_.forget(tid);
      guests_.erase(it);
      break;
    }
    guests_.push_back({tid, comm});
    if (guests_.size() > kMaxSessionThreads) {
      // Preserve one live thread each for the compositor and Home while apps churn.
      int32_t shell = -1, compositor = -1;
      for (auto it = guests_.rbegin(); it != guests_.rend(); ++it) {
        if (shell < 0 && (it->comm == "SpringBoard" || it->comm == "SpringBoard\n")) shell = it->tid;
        if (compositor < 0 && (it->comm == "backboardd" || it->comm == "backboardd\n")) compositor = it->tid;
      }
      guests_.erase(std::find_if(guests_.begin(), guests_.end(), [&](const Guest& thread) {
        return thread.tid != shell && thread.tid != compositor;
      }));
    }
    guests_changed_ = true;
    if (strncmp(comm, "backboardd", 10) == 0 && (comm[10] == '\0' || comm[10] == '\n'))
      guest_compositor_changed_ = true;
  }

 private:
  static constexpr int64_t kSecondNs = 1000000000;
  static constexpr int64_t kThreadRefreshNs = 2 * kSecondNs;
  static constexpr int64_t kGuestBurstNs = 250000000;
  static constexpr int64_t kIdleGapNs = 250000000;
  static constexpr size_t kTimes = 256;  // the frames of a second the summary's median is of
  // The most ids a session is ever handed (see the header): a vendor field of 128 bytes.
  static constexpr size_t kMaxSessionThreads = 32;

  // What a test leaves out: the platform's own.
  void defaults() {
    if (!seams_.threads) seams_.threads = &FrameHint::process_threads;
    if (!seams_.now) seams_.now = &FrameHint::now_ns;
    if (!seams_.self) seams_.self = &FrameHint::self_tid;
    if (!seams_.thread_kind) seams_.thread_kind = &FrameHint::thread_kind;
    if (!seams_.thread_cpu_ns) seams_.thread_cpu_ns = &FrameHint::proc_thread_cpu_ns;
    if (!seams_.thread_alive && !seams_.threads) seams_.thread_alive = &FrameHint::proc_thread_alive;
    if (!seams_.guest_comm) seams_.guest_comm = &FrameHint::any_thread_comm;
  }

  static int64_t now_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * kSecondNs + ts.tv_nsec;
  }

  static int32_t self_tid() { return static_cast<int32_t>(syscall(SYS_gettid)); }

  static uint64_t proc_thread_cpu_ns(int32_t tid) {
    char path[64], buf[128];
    snprintf(path, sizeof path, "/proc/self/task/%d/schedstat", tid);
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    const ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return 0;
    buf[n] = '\0';
    return strtoull(buf, nullptr, 10);
  }

  static bool thread_comm(int32_t tid, char (&comm)[64]) {
    char path[48];
    snprintf(path, sizeof path, "/proc/self/task/%d/comm", tid);
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const ssize_t n = read(fd, comm, sizeof comm - 1);
    close(fd);
    return n > 0;
  }

  // Any thread's name, by its id alone.
  static bool any_thread_comm(int32_t tid, char (&comm)[64]) {
    char path[48];
    snprintf(path, sizeof path, "/proc/%d/comm", tid);
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const ssize_t n = read(fd, comm, sizeof comm - 1);
    close(fd);
    return n > 0;
  }

  // What `tid` is, from one comm read: `reims-vgpu.wind` draws the window; the translator's
  // submit and completion threads and this host's service and display threads carry the frame;
  // `reims-vgpu.graphics-*` control, refresh, ring0, queue, lane, and surface threads (shortened
  // on Linux to `rvg-*` inside `thread_times.rs`) form their own tier below core frame threads so
  // early TIDs cannot evict them on capped devices; the rest of the library's `rvg-*` /
  // `reims-vgpu*` threads are background workers.
  static ThreadKind thread_kind(int32_t tid) {
    char comm[64] = {};
    if (!thread_comm(tid, comm)) return ThreadKind::kHost;
    return classify_comm(comm);
  }

  // Whether the hint service's functions and manager are here: looked up once.
  bool load() {
    if (loaded_) return manager_ != nullptr;
    loaded_ = true;
    void* lib = dlopen("libandroid.so", RTLD_NOW);
    if (!lib) return false;
    auto get_manager = reinterpret_cast<GetManager>(dlsym(lib, "APerformanceHint_getManager"));
    seams_.create = reinterpret_cast<CreateSession>(dlsym(lib, "APerformanceHint_createSession"));
    seams_.update_target = reinterpret_cast<UpdateTarget>(dlsym(lib, "APerformanceHint_updateTargetWorkDuration"));
    seams_.report = reinterpret_cast<ReportActual>(dlsym(lib, "APerformanceHint_reportActualWorkDuration"));
    seams_.close = reinterpret_cast<CloseSession>(dlsym(lib, "APerformanceHint_closeSession"));
    seams_.set_threads = reinterpret_cast<SetThreads>(dlsym(lib, "APerformanceHint_setThreads"));
    seams_.preferred_rate =
        reinterpret_cast<PreferredRate>(dlsym(lib, "APerformanceHint_getPreferredUpdateRateNanos"));
    // Introduced in API 35 (reportActualWorkDuration2 / AWorkDuration).
    seams_.report2 = reinterpret_cast<ReportActual2>(dlsym(lib, "APerformanceHint_reportActualWorkDuration2"));
    seams_.work_duration_create = reinterpret_cast<WorkDurationCreate>(dlsym(lib, "AWorkDuration_create"));
    seams_.work_duration_release = reinterpret_cast<WorkDurationRelease>(dlsym(lib, "AWorkDuration_release"));
    seams_.work_duration_set_start =
        reinterpret_cast<WorkDurationSetInt64>(dlsym(lib, "AWorkDuration_setWorkPeriodStartTimestampNanos"));
    seams_.work_duration_set_total =
        reinterpret_cast<WorkDurationSetInt64>(dlsym(lib, "AWorkDuration_setActualTotalDurationNanos"));
    seams_.work_duration_set_cpu =
        reinterpret_cast<WorkDurationSetInt64>(dlsym(lib, "AWorkDuration_setActualCpuDurationNanos"));
    // Introduced in API 36.
    seams_.max_threads =
        reinterpret_cast<MaxThreads>(dlsym(lib, "APerformanceHint_getMaxGraphicsPipelineThreadsCount"));
    seams_.notify_workload_increase = reinterpret_cast<NotifyWorkloadIncrease>(
        dlsym(lib, "APerformanceHint_notifyWorkloadIncrease"));
    seams_.notify_workload_reset =
        reinterpret_cast<NotifyWorkloadReset>(dlsym(lib, "APerformanceHint_notifyWorkloadReset"));
    seams_.notify_workload_spike =
        reinterpret_cast<NotifyWorkloadSpike>(dlsym(lib, "APerformanceHint_notifyWorkloadSpike"));
    if (!get_manager || !seams_.create || !seams_.update_target || !seams_.report || !seams_.close) {
      say_("the frame hint: this Android has no performance hints");
      return false;
    }
    manager_ = get_manager();
    if (!manager_) {
      say_("the frame hint: no performance hint manager");
      return false;
    }
    return true;
  }

  // An optional fallback size for a refused session.
  size_t platform_limit() {
    if (!seams_.max_threads || !manager_) return 0;
    const int max = seams_.max_threads(manager_);
    return max > 0 ? static_cast<size_t>(max) : 0;
  }

  // This process's threads, in order.
  static std::vector<int32_t> process_threads() {
    std::vector<int32_t> tids;
    DIR* dir = opendir("/proc/self/task");
    if (!dir) return tids;
    while (dirent* e = readdir(dir))
      if (e->d_name[0] >= '0' && e->d_name[0] <= '9') tids.push_back(atoi(e->d_name));
    closedir(dir);
    std::sort(tids.begin(), tids.end());
    return tids;
  }

  struct ClassifiedThread {
    int32_t tid;
    ThreadKind kind;
    bool is_self;
    uint64_t cpu_delta = 0;
  };

  // Eligible threads for an ADPF session: classifies each TID once per scan and excludes
  // ThreadKind::kLibrary background workers (shader compile pool, age timers).
  std::vector<ClassifiedThread> classify_eligible(const std::vector<int32_t>& source) {
    std::vector<ClassifiedThread> eligible;
    eligible.reserve(source.size());
    std::unordered_map<int32_t, uint64_t> next_cpu;
    next_cpu.reserve(source.size());
    const int32_t self = seams_.self();
    for (int32_t tid : source) {
      if (tid == self) {
        eligible.push_back({tid, ThreadKind::kWindow, true, 0});
        continue;
      }
      if (seams_.thread_alive && !seams_.thread_alive(tid)) continue;
      const ThreadKind kind = seams_.thread_kind(tid);
      if (kind == ThreadKind::kLibrary) continue;
      uint64_t delta = 0;
      if (kind == ThreadKind::kVgpuWorker && seams_.thread_cpu_ns) {
        const uint64_t now_cpu = seams_.thread_cpu_ns(tid);
        next_cpu[tid] = now_cpu;
        auto it = prev_cpu_ns_.find(tid);
        if (it != prev_cpu_ns_.end() && now_cpu >= it->second) delta = now_cpu - it->second;
      }
      eligible.push_back({tid, kind, false, delta});
    }
    prev_cpu_ns_ = std::move(next_cpu);
    return eligible;
  }

  static std::vector<int32_t> extract_tids(const std::vector<ClassifiedThread>& classified) {
    std::vector<int32_t> tids;
    tids.reserve(classified.size());
    for (const ClassifiedThread& entry : classified) tids.push_back(entry.tid);
    return tids;
  }

  // Rank eligible threads (excluding kLibrary): reporter, window, frame, core vGPU singletons,
  // per-queue/lane/client workers (sorted by descending CPU delta so active threads evict idle
  // early-boot queues), then other host threads.
  std::vector<int32_t> preferred(const std::vector<ClassifiedThread>& classified) const {
    std::vector<int32_t> held_window, fresh_window, held_frame, fresh_frame, held_core,
        fresh_core, held_host, fresh_host;
    std::vector<ClassifiedThread> workers;
    std::vector<int32_t> chosen;
    for (const ClassifiedThread& entry : classified) {
      if (entry.is_self) {
        chosen.push_back(entry.tid);
        continue;
      }
      const bool held = std::binary_search(tids_.begin(), tids_.end(), entry.tid);
      std::vector<int32_t>* list = nullptr;
      switch (entry.kind) {
        case ThreadKind::kWindow:
          list = held ? &held_window : &fresh_window;
          break;
        case ThreadKind::kFrame:
          list = held ? &held_frame : &fresh_frame;
          break;
        case ThreadKind::kVgpuCore:
          list = held ? &held_core : &fresh_core;
          break;
        case ThreadKind::kVgpuWorker:
          workers.push_back(entry);
          continue;
        case ThreadKind::kLibrary:
          continue;
        case ThreadKind::kHost:
          list = held ? &held_host : &fresh_host;
          break;
      }
      list->push_back(entry.tid);
    }
    // Hysteresis keeps held active workers ahead of peers unless an unheld worker has >=2x CPU
    // delta (and >=2 ms), and gives held idle workers a 2 ms floor so background daemon wakeups
    // do not churn Binder setThreads every 2 seconds.
    auto effective_delta = [&](const ClassifiedThread& w) -> uint64_t {
      const bool held = std::binary_search(tids_.begin(), tids_.end(), w.tid);
      if (!held) return w.cpu_delta;
      if (w.cpu_delta == 0) return 2000000ULL;
      const uint64_t doubled = w.cpu_delta > (UINT64_MAX / 2) ? UINT64_MAX : w.cpu_delta * 2;
      return std::max<uint64_t>(doubled, 2000000ULL);
    };
    std::sort(workers.begin(), workers.end(), [&](const ClassifiedThread& a, const ClassifiedThread& b) {
      const uint64_t ea = effective_delta(a);
      const uint64_t eb = effective_delta(b);
      if (ea != eb) return ea > eb;
      const bool ah = std::binary_search(tids_.begin(), tids_.end(), a.tid);
      const bool bh = std::binary_search(tids_.begin(), tids_.end(), b.tid);
      if (ah != bh) return ah;
      return a.tid < b.tid;
    });
    for (const auto* list : {&held_window, &fresh_window, &held_frame, &fresh_frame, &held_core,
                             &fresh_core})
      chosen.insert(chosen.end(), list->begin(), list->end());
    for (const ClassifiedThread& w : workers) chosen.push_back(w.tid);
    for (const auto* list : {&held_host, &fresh_host})
      chosen.insert(chosen.end(), list->begin(), list->end());
    return chosen;
  }

  // A refused setThreads leaves the previous session in place.
  bool try_threads(const std::vector<int32_t>& want, size_t count) {
    count = std::min(count, want.size());
    if (count == 0) return false;
    if (session_) {
      // Only the ranked prefix reaches Android. Worker churn outside that
      // prefix must not trigger a binder call on the frame reporter.
      if (count == tids_.size() &&
          std::all_of(want.begin(), want.begin() + count, [&](int32_t tid) {
            return std::binary_search(tids_.begin(), tids_.end(), tid);
          })) return true;
      if (seams_.set_threads(session_, want.data(), count) != 0) return false;
    } else {
      const int64_t create_target =
          target_ns_ ? target_ns_ : (initial_target_ns_ ? initial_target_ns_ : kSecondNs / 60);
      session_ = seams_.create(manager_, want.data(), count, create_target);
      if (!session_) return false;
    }
    tids_.assign(want.begin(), want.begin() + count);
    std::sort(tids_.begin(), tids_.end());
    refused_ = false;
    if (count < want.size()) say_("the frame hint: the session takes %zu of the %zu threads", count, want.size());
    return true;
  }

  bool matches_current_session(const std::vector<int32_t>& eligible) const {
    if (!session_) return false;
    std::vector<int32_t> sorted = eligible;
    std::sort(sorted.begin(), sorted.end());
    return sorted == tids_;
  }

  void update_threads(int64_t now) {
    threads_at_ = now;
    auto all = seams_.threads();
    if (all.empty()) return;
    const int32_t self = seams_.self();
    const bool new_reporter = self != reporter_;
    reporter_ = self;
    if (all == all_) {
      // A different connection can report frames without changing the roster.
      // Keep the accepted size and the existing session if the update fails.
      if (!session_ || !new_reporter || !seams_.set_threads ||
          std::binary_search(tids_.begin(), tids_.end(), self) ||
          !std::binary_search(all.begin(), all.end(), self)) return;
      auto classified = classify_eligible(all);
      if (tids_.size() <= classified.size()) try_threads(preferred(classified), tids_.size());
      return;
    }
    all_ = std::move(all);
    std::vector<ClassifiedThread> classified = classify_eligible(all_);
    if (classified.empty()) return;
    std::vector<int32_t> eligible = extract_tids(classified);
    if (matches_current_session(eligible)) return;
    if (session_ && !seams_.set_threads) {
      seams_.close(session_);
      session_ = nullptr;
    }

    auto try_initial = [&](const std::vector<ClassifiedThread>& src_classified,
                           const std::vector<int32_t>& src, std::vector<int32_t>& ranked,
                           size_t& n) -> bool {
      ranked.clear();
      if (src.size() > kMaxSessionThreads) {
        ranked = preferred(src_classified);
        n = std::min(ranked.size(), kMaxSessionThreads);
        return try_threads(ranked, n);
      }
      n = src.size();
      return try_threads(src, n);
    };

    size_t n = 0;
    std::vector<int32_t> ranked;
    if (try_initial(classified, eligible, ranked, n)) return;

    // A transient thread exit between /proc/self/task scan and create/setThreads can cause
    // EINVAL. Re-read live TIDs once and retry the filtered set before shrinking the session.
    auto fresh = seams_.threads();
    if (!fresh.empty() && fresh != all_) {
      all_ = std::move(fresh);
      classified = classify_eligible(all_);
      if (classified.empty()) return;
      eligible = extract_tids(classified);
      if (matches_current_session(eligible)) return;
      if (try_initial(classified, eligible, ranked, n)) return;
    }

    const size_t first = n;  // the largest count actually handed over, for the refusal line
    if (n > 1) {
      if (ranked.empty()) ranked = preferred(classified);
      if (!ranked.empty()) {
        n = std::min(n, ranked.size());
        const size_t cap = platform_limit();
        while (n > 1) {
          n = cap && cap < n ? cap : (n + 1) / 2;
          if (try_threads(ranked, std::min(n, ranked.size()))) return;
        }
      }
    }
    if (!session_) tids_.clear();
    if (!session_ && hal_unsupported()) return;
    refused(first);
  }

  // Whether the refusal is the service's for every session (its HAL has none): then say so
  // once, and the frame hint is over for this process.
  bool hal_unsupported() {
    if (!seams_.preferred_rate || !manager_) return false;
    const int64_t rate = seams_.preferred_rate(manager_);
    if (rate >= 0) return false;
    unsupported_ = true;
    tids_.clear();
    say_("the frame hint: the power HAL has no hint sessions (preferred rate %lld); none is asked for again",
         static_cast<long long>(rate));
    return true;
  }

  // The guest's session over the threads iOS named that still stand (add_guest): one whose name
  // changed is gone, its id perhaps another thread's. A refused change leaves the session as it
  // was; a refused first session is tried with the latest named half, down to one.
  void update_guests() {
    guests_changed_ = false;
    guest_compositor_changed_ = false;
    std::vector<int32_t> named;  // oldest first
    for (auto it = guests_.begin(); it != guests_.end();) {
      char comm[64] = {};
      if (!seams_.guest_comm(it->tid, comm) || it->comm != comm) {
        it = guests_.erase(it);
        continue;
      }
      named.push_back(it->tid);
      ++it;
    }
    std::vector<int32_t> want = named;
    std::sort(want.begin(), want.end());
    if (want == guest_tids_) return;
    if (want.empty()) {
      if (guest_session_) seams_.close(guest_session_);
      guest_session_ = nullptr;
      guest_tids_.clear();
      return;
    }
    if (guest_session_ && seams_.set_threads) {
      if (seams_.set_threads(guest_session_, want.data(), want.size()) != 0) {
        // Re-prune once in case a guest thread exited between the scan and setThreads.
        std::vector<int32_t> retry;
        for (auto it = guests_.begin(); it != guests_.end();) {
          char comm[64] = {};
          if (!seams_.guest_comm(it->tid, comm) || it->comm != comm) {
            it = guests_.erase(it);
            continue;
          }
          retry.push_back(it->tid);
          ++it;
        }
        std::sort(retry.begin(), retry.end());
        if (retry.empty()) {
          seams_.close(guest_session_);
          guest_session_ = nullptr;
          guest_tids_.clear();
          guest_refused_ = false;
          return;
        }
        if (retry != want && seams_.set_threads(guest_session_, retry.data(), retry.size()) == 0) {
          guest_tids_ = std::move(retry);
          guest_refused_ = false;
          say_("the frame hint: a session of iOS's %zu threads", guest_tids_.size());
          return;
        }
        if (!guest_refused_) say_("the frame hint: iOS's %zu threads were refused", retry.size());
        guest_refused_ = true;
        return;
      }
      guest_tids_ = want;
      guest_refused_ = false;
      say_("the frame hint: a session of iOS's %zu threads", want.size());
      return;
    }
    if (guest_session_) {
      seams_.close(guest_session_);
      guest_session_ = nullptr;
      guest_target_ns_ = 0;
      guest_tids_.clear();
    }
    const int64_t target = guest_target_ns_     ? guest_target_ns_
                           : target_ns_         ? target_ns_
                           : initial_target_ns_ ? initial_target_ns_
                                                : kSecondNs / 60;
    for (size_t n = named.size(); n > 0; n = n > 1 ? (n + 1) / 2 : 0) {
      std::vector<int32_t> take(named.end() - static_cast<std::ptrdiff_t>(n), named.end());
      guest_session_ = seams_.create(manager_, take.data(), take.size(), target);
      if (!guest_session_) {
        if (n == 1) break;
        continue;
      }
      std::sort(take.begin(), take.end());
      guest_tids_ = take;
      guest_target_ns_ = guest_target_ns_ ? guest_target_ns_ : target_ns_;
      guest_refused_ = false;
      say_("the frame hint: a session of iOS's %zu threads", take.size());
      return;
    }
    if (!guest_refused_) say_("the frame hint: iOS's %zu threads were refused", named.size());
    guest_refused_ = true;
  }

  // The log's one line for a refused session, for as long as none is taken.
  void refused(size_t asked) {
    if (refused_) return;
    refused_ = true;
    say_("the frame hint: the session of %zu threads was refused", asked);
  }

  // Once a second while presents are reported: the confirmed draws' median and longest time from
  // swap to picture, the target, and how many presents timed out without a draw.
  void note(int64_t now, int64_t actual_ns, bool drawn) {
    if (drawn) {
      if (times_.size() < kTimes) times_.push_back(actual_ns);
    } else {
      ++timed_out_;
    }
    if (!since_) since_ = now;
    if (now - since_ < kSecondNs) return;
    const double seconds = (now - since_) / 1e9;
    if (!times_.empty()) {
      std::sort(times_.begin(), times_.end());
      say_("the frame hint: %zu frames in %.2f s took %.1f ms from swap to picture at the median (longest %.1f) "
           "against %.2f ms; %zu threads",
           times_.size(), seconds, times_[times_.size() / 2] / 1e6, times_.back() / 1e6,
           target_ns_ / 1e6, tids_.size() + guest_tids_.size());
    } else {
      say_("the frame hint: 0 frames drawn in %.2f s against %.2f ms; %zu threads", seconds,
           target_ns_ / 1e6, tids_.size() + guest_tids_.size());
    }
    if (timed_out_)
      say_("the frame hint: %zu presents timed out waiting for the window's draw in %.2f s",
           timed_out_, seconds);
    if (guest_samples_ || guest_errors_) {
      say_("guest work: %u samples, %u above copy, %lld us mean CPU, %u errors",
           guest_samples_, guest_bounds_,
           static_cast<long long>(guest_samples_ ? guest_cpu_ns_ / guest_samples_ / 1000 : 0), guest_errors_);
      guest_cpu_ns_ = guest_samples_ = guest_bounds_ = guest_errors_ = 0;
    }
    times_.clear();
    timed_out_ = 0;
    since_ = now;
  }

  void (*say_)(const char* fmt, ...);
  std::mutex lock_;  // all below
  Seams seams_;
  bool loaded_ = false, refused_ = false;
  bool unsupported_ = false;  // the power HAL has no hint sessions: nothing more is tried
  void* manager_ = nullptr;
  void* session_ = nullptr;
  void* work_duration_ = nullptr;
  std::vector<int32_t> tids_;  // the session's, sorted
  struct Guest {
    int32_t tid;
    std::string comm;  // as named: another name is another thread
  };
  std::vector<Guest> guests_;        // iOS's threads that carry the frame, oldest named first
  bool guests_changed_ = false;      // named since the guest's session was last brought up to date
  bool guest_compositor_changed_ = false;  // a compositor thread changed since last update
  int64_t last_guest_change_at_ = -1;      // when a change-triggered guest update last ran
  void* guest_session_ = nullptr;    // the session over them
  std::vector<int32_t> guest_tids_;  // its threads, sorted
  int64_t guest_target_ns_ = 0;
  bool guest_refused_ = false;
  GuestWork guest_work_;
  int64_t guest_cpu_ns_ = 0;
  unsigned guest_samples_ = 0, guest_bounds_ = 0, guest_errors_ = 0;
  std::vector<int32_t> all_;   // this process's, as last read
  std::unordered_map<int32_t, uint64_t> prev_cpu_ns_;
  int32_t reporter_ = 0;
  int64_t threads_at_ = -1;     // when they were last read
  int64_t last_report_at_ = -1;
  int64_t last_compile_spike_at_ = -1;
  int64_t hold_since_ = -1;
  int64_t initial_target_ns_ = 0;
  int64_t target_ns_ = 0;
  int64_t since_ = 0;
  std::vector<int64_t> times_;
  size_t timed_out_ = 0;
};
