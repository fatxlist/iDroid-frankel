# Pixel 10 performance checks

The target is the iPhone guest on the base Pixel 10, using the system PowerVR
driver without root. The upstream references below refer to
[tiann/iDroid](https://github.com/tiann/iDroid/pulls). The comparison used
`10075dd9` upstream and `7716e8ff` in this fork.

## Pixel 10 stage 1

The next selective sync compares fork `0656d015` with tiann/iDroid through
`6ed308b6`. The iOS kernel, APK target and system PowerVR driver stay in
place. The patch series includes the clean shadow prerequisite from #2836,
the per-mip shadow limits and barrier batching from #3301 and the MSAA
copy-out and stand-in discard from #3216. Resolve images remain stored.
The host requests nice +4 for named `rvg-compile-*` workers (#3226). A
refusal leaves the worker running and the host retries on a later scan.

This is a backport. The fork retains its split IPC copy-in path (#3248
needs a separate port), QoS and workqueue policy (#3191 and #3069), and
cache layout (#3103). Shader changes that depend on the upstream render
encoder and small-floor patches were left out. Guest bundle source
updates only take effect when the packaged guest bundle includes them.
The APK workflow takes the guest bundle from prebuilt assets.

## Experiments on the phone

Open Settings → Experiments and change one option per full iOS boot. All switches
start off in a fresh installation. The direct link, variable blur and early
presentation switches replace the need for the manual steps below. Existing
argument files still apply. The switches leave those files intact.

The Mach IPC switch caps adaptive polling at 100 µs. Immediate frames disables
refresh pacing. The display copy and individual message switches are diagnostic
fallbacks with extra memory traffic or CPU cost. Frame timing writes to both
kernel and GPU logs. Disable it after a run. Native Dynamic Island uses the
closest iPhone display profile. Its idle fill switch only applies with the island
enabled. The AVC and HEVC switches start the Android decoder bridge at boot.

## Three independent frame timing experiments

Change one option at a time from the default configuration. Run the same guest build
at the same display refresh setting. Repeat after warming the pipeline cache.
Watch for stale frames when returning from the background and for colour or
ordering errors during video playback.

- [Direct display](https://github.com/tiann/iDroid/pull/3152) connects to
  the launching app after checking its PID and UID. Add two separate lines
  `--env` and `IDROID_DISPLAY_DIRECT=1` to `files/gpu-host.args` and restart
  the guest. Confirm `the display: direct app link` in the host log. Check
  background, resume and app restart. Remove the pair and restart to use
  the relay again.
- [Variable blur](../../gpu/README.md#pixel-10-variable-blur-comparison)
  controls the two additional Core Animation flags from #2559. They had
  been reverted locally in `505ccec`.
- [Earlier presentation](https://github.com/tiann/iDroid/pull/3186) was
  measured upstream on a Pixel 10 Pro. The base Pixel 10 needs its own
  measurements. Use a matching host and reims-vgpu library from the same
  build. Add the following two lines to the app's `files/gpu-host.args`,
  preserving any other lines, and restart the guest.

```text
--env
IDROID_PRESENT_AT_COMMIT=1
```

The device can queue a window copy after the surface writers enter the
same Vulkan queue. Video writers still wait for completion. When the GPU
declines a picture the panel waits for the producer event. Release follows
the actual copy. Remove the two lines and restart to restore normal pacing.
Compare `gpu/perf/app-drag.sh`, `gpu/perf/app-drag.sh widgets` and
`gpu/perf/app-drag.sh library` separately. Use the same logging flags in
both builds.

## Backport decisions

| Area | Decision |
| --- | --- |
| Memoryless attachments | Use #2820, which includes the work from #2673, with the fork's scissor bounds. Keep full coverage when interrupted. |
| GPU scheduling | #2648 and #3154 update affinity and ADPF membership. Keep the existing guest hint session (#2618) and immediate thread placement. |
| Frame delivery | #2674 removes default verbose logs. #2675 contributes adaptive drag pacing and the native panel guard. #3156 targets one waiter within the existing flat list. |
| Allocation | #2688 covers the GPU argument storage in #2900 and indexes IOSurfaces. #3104, #3111 and #3114 reduce allocation overhead and return unused units. |
| CPU and memory | #2667, #2669, #2670 and #2671 cover audio, input, locks and CPU placement. #2915 limits early extension eviction while preserving the 12% and 6% memory thresholds. |
| Remaining fixes | #2665, #2666, #2668 and #2719 cover IPC, local storage, idle GPU sockets and descriptor replacement. |
| Already present | #2397, #2400, #2447, #2448, #2449, #2486, #2716, #2717 and #2723. |

## Pixel 10 stage 2

Compare against `cd16a9ff` with the same iOS image and the three experiments
above disabled. Use the same display refresh and similar starting battery
temperature. Compare first launch and warmed caches separately.

- #3304 links prefixed jemalloc into the Android GPU library. The NDK build
  uses 16 KiB allocator pages and dynamic TLS. The APK carries the notices
  from Cargo's resolved packages. Compare gpu-host PSS after boot, repeated
  app launches and a return to idle. An allocator can retain more memory
  even if it reduces contention.
- #3225 scales the pool at startup with the available CPU count, up to six
  workers. With a known scanout owner, other contexts may hold up to three
  slots for pipeline and prepass work. With four or more queued jobs the
  owner may use up to five. Before first scanout any context can use this
  burst allowance. The last worker stays available for dependencies and
  library builds retain priority. The queue controls admission, without
  cancelling running work or monitoring phone temperature.
- #3172 tracks heap placement overlap when reusing clean shadow regions.
  #3173 limits flushes to dirty spans reached on non-coherent blocks with
  announced host writes. Other blocks retain conservative maintenance.
  Repeat App Library and widget drags, then play and seek video and resume
  from background. Check for stale frames and incorrect blur or colours.
- Selected #3232 changes skip broadcasts with no interested panel client,
  skip searches of empty control and Wi-Fi socket tables, move contended
  futex operations out of the fast path, precompute the commpage interval
  and replace the shared allocator's size-class scan. The shared memory
  layout, fast SVC and guest file caches are unchanged.

Record p95 frame gaps, GPU host PSS and battery temperature after a
sustained run. A shorter first launch alone does not establish a sustained
frame-rate improvement.

## Candidates requiring separate validation

- #3171 needs PowerVR transient memory support checks.
  #3106 overlaps the fork's surface and queue bookkeeping.
- #2856 changes thread startup, termination and socket accounting. The port keeps the fork's
  initial QoS. Check thread creation on hardware with fast SVC enabled. #3139 depends
  on a different app cache key and needs a cold-start comparison.
- OneiOS uses a different display stack. Its send-time acknowledgement
  would change the surface lifetime here. The iTensor YCbCr memo uses
  sampled data and a different texture layout. Neither a sample nor a
  previous frame establishes that both planes are unchanged.
- The reported sparse binding limit in asoft-ios-android concerns KGSL.
  Check PowerVR allocation failures and readback traces before changing
  bind sizes or adding a staging copy. The app does not manage unrelated
  Android processes through ADB.

## Stage 3 experiments

Compare with `d05a85ad` on the same phone. The GPU host now snapshots up to
four pending IOSurface writers inline while it drops the surface lock.
Longer lists still use a complete independent copy. Reinstalling an APK
retains compiled caches when the system fingerprint, host, GPU library,
compiler and guest graphics bundle match. The first boot after the old
single-line marker resets the caches once. Measure subsequent launches
separately.

### Thermal pacing

Guest pacing is enabled by default. At Android SEVERE or above the guest
refresh request is capped at 60 Hz. MODERATE retains the previous decision
and LIGHT or below releases the cap. A lower system rate still wins.
For comparison, create `files/no-thermal-pacing` with
`adb shell run-as dev.idroid.panel touch files/no-thermal-pacing` and restart
the activity. Remove that file and restart to restore the default. Android
thermal protection remains active in either case.

### Native builds

Rust release builds already use ThinLTO. Use `IDROID_THINLTO=ON scripts/build.sh`
for the kernel and `IDROID_THINLTO=ON scripts/build-gpu.sh host` for the
C++ GPU host. Each switch defaults to OFF. Compare the two separately.
Guest callbacks in avc.cpp stay outside LTO to retain their ABI flags.

### GPU host profile

Build the library first. Use the same Android NDK and source revision for
collection and use. Package the instrumented host in a test APK, exercise
Home, App Library, widgets and video, then stop the guest normally.
The SIGTERM waiter writes counters before exiting. Force-stop loses data.

```sh
IDROID_HOST_PGO=collect scripts/build-gpu.sh host
scripts/build-apk.sh
```

With the training APK installed and the workload complete, export just
the raw profiles from the app's private GPU directory into a fresh folder.

```sh
profiles=$(mktemp -d)
adb exec-out 'run-as dev.idroid.panel sh -c "cd files/gpu && tar cf - default_*.profraw"' | tar xf - -C "$profiles"
"$ANDROID_NDK"/toolchains/llvm/prebuilt/*/bin/llvm-profdata merge \
  "$profiles"/*.profraw -o "$profiles/host.profdata"
IDROID_HOST_PGO="$profiles/host.profdata" scripts/build-gpu.sh host
scripts/build-apk.sh
```

Keep training builds out of performance comparisons. Use an ordinary host
build without IDROID_HOST_PGO as the control.

## Pixel 10 integration through 60710777

The merge of [tiann/iDroid at 60710777](https://github.com/tiann/iDroid/commit/60710777dd401b5d7846961d7ba6aebc6b7b0851)
into the fork at f43f1e68 resolves the divergent trees selectively. The merge
point records the revision reviewed. Some parent features are intentionally
absent from this build.

- Keep Balanced camera backpressure and preview sizing. Integrate camera
  selection, native NV12 conversion, torch state, idle motion sensors and
  local socket handling (#2529, #3889, #3433, #3690, #3674).
- Keep direct PowerVR display and the fork's pacing and thermal policies.
  Retain compatible Vulkan blobs across APK updates (#3644). Cache permanent
  pipeline refusals (#3663) separately from the driver's abort cooldown.
  The patch series also includes the cold-start cache write limit, ordered
  shader input fallback, float3 mad and read-only chunk reuse.
- Integrate socket filter fixes through #3897, Mach port inspection and reply
  handling, stack layout, loader reuse and aligned file hole punching.
  Keep the fork's iOS process and VM architecture and guest protocols.
- Preserve Dynamic Island preferences when applying lock screen policy.
  Keep the iOS-only firmware, Android build workflow and system driver.
  Other guest platforms, alternative GPU drivers, privileged services,
  Bluetooth, site and sample changes are outside this integration.

When porting a previously omitted feature, include its dependencies from
the parent history before this merge point.
