<p align="center">
  <img src="assets/idroid-logo.svg" alt="iDroid-frankel" width="96" height="96">
</p>

<h1 align="center">iDroid-frankel</h1>

<p align="center">
  Run iOS on the Google Pixel 10, inside an ordinary app.<br>
  No root, no flashing, no CPU emulation.
</p>

<p align="center">
  <a href="https://github.com/fatxlist/iDroid-frankel/releases/tag/beta">Download beta APK</a> ·
  <a href="KNOWN-ISSUES.md">Known Issues</a> ·
  <a href="https://github.com/fatxlist/iDroid-frankel/issues">Issues</a> ·
  <a href="https://github.com/tiann/iDroid">Upstream iDroid</a>
</p>

---

**iDroid-frankel** is a fork based on [iDroid](https://github.com/tiann/iDroid), tuned for and
tested on a single device: the **Google Pixel 10 (`frankel`)**. Other phones are not supported
here; for other devices, use [upstream iDroid](https://github.com/tiann/iDroid). This fork is
not affiliated with or endorsed by the upstream iDroid project.

> **Work in progress.** Expect rough edges and missing features. This repository contains no
> Apple software: the app downloads the firmware directly from Apple's servers onto your device.

## Target device

Only the following configuration is supported:

| Component | Specification |
| --- | --- |
| **Device** | Google Pixel 10 (`frankel`) |
| **SoC** | Tensor G5 (ARMv9.2) |
| **RAM** | 12 GB |
| **Host pages** | 4 KiB |
| **OS** | Android 17 (SDK 37) |
| **GPU** | Imagination PowerVR DXT-48-1536 (Vulkan 1.4, system driver) |
| **Free storage** | 50 GB for setup |
| **Firmware** | iOS 27.2.1 (`24B156`) for iPhone 14 (`iPhone14,7`), ~11 GB, downloaded from Apple's servers during setup (Apple's software, under Apple's license; complying with that license is up to you) |

## Install on Pixel 10

> [!WARNING]
> This fork and upstream both use `dev.idroid.panel`. Android can update an existing
> installation only with a compatible signing key and version. If you need to uninstall
> first, save anything you want to keep. Uninstalling deletes the app's local iOS data.

1. Download **[iDroid-beta.apk](https://github.com/fatxlist/iDroid-frankel/releases/download/beta/iDroid-beta.apk)**
   and its [checksum](https://github.com/fatxlist/iDroid-frankel/releases/download/beta/iDroid-beta.apk.sha256) from the [beta release](https://github.com/fatxlist/iDroid-frankel/releases/tag/beta).
2. Open the APK on your Pixel 10 and approve installation, or install it from a computer
   with USB debugging enabled. For ADB, run these commands in the download directory
   with only the Pixel connected. Check for a matching checksum and a device status of
   `device` before running the install command.

```sh
shasum -a 256 -c iDroid-beta.apk.sha256
adb devices
adb install -r iDroid-beta.apk
```

For a specific commit, open a successful [APK workflow run](https://github.com/fatxlist/iDroid-frankel/actions/workflows/apk.yml)
while its artifacts are available. Sign in to GitHub and download the `iDroid-<short SHA>`
artifact. The ZIP contains the APK and its checksum. The beta release may lag behind `main`.

## First boot

Open iDroid and follow the setup guide.

1. **Check device:** verifies processor, kernel, memory, storage, and GPU.
2. **Allow processes:** lifts Android's child-process ("phantom process") limit in Developer
   options and allows background running.
3. **Get firmware:** downloads the required iOS 27.2.1 firmware (~11 GB, resumable) from
   Apple's servers, or lets you pick a local IPSW file on your phone.
4. **Prepare & boot:** unpacks and prepares the firmware on the phone (about two minutes), then
   boots iOS. Allow a few minutes for the first boot.
   If the Apple logo stays on screen for several minutes, [collect logs](#troubleshooting)
   before starting another boot.

To return to the iOS Home Screen, use Android's Back button or swipe inward from the
right edge. If iOS shows Wi-Fi off, try loading a page in Safari. The guest uses
Android's network connection even when the iOS status bar shows no service.

## What's different from upstream

- **Single target (`frankel`).** Built, tuned and tested only for Google Pixel 10 on Android 17;
  other devices the upstream code still knows about are unsupported here.
- **PowerVR DXT GPU path.** Tuned for PowerVR DXT-48-1536 with a pipeline cache,
  `BGRA8Unorm` storage routed through an RGBA8 view, and `metal2vulkan` performance patches in
  [`gpu/patches/`](gpu/patches/).
- **Host & display tuning.** Runs command buffer decoders at render priority, uses dedicated
  display swap workers, and includes kernel/GPU-host optimizations for Pixel 10 (reduced
  staging allocations and lock contention).

## What works

- **Ordinary app, no flashing or root.** Your Android system and data stay untouched. Switching
  away keeps iOS running in the background; force-stopping or uninstalling the app shuts it
  down cleanly.
- **Native execution.** iOS code runs directly on Pixel 10's ARMv9.2 CPU with no instruction
  translation. After initial setup, iOS boots to the Home Screen in under a minute.
- **Hardware-accelerated graphics (up to 120 Hz).** Metal runs on Pixel 10's PowerVR
  DXT-48-1536 GPU via Vulkan at up to the screen's refresh rate.
- **Full-screen touch, gestures, keys, and sound.** Displays edge-to-edge around camera
  cutouts, supports iOS edge swipes (Home, Control Center) and Android volume keys, and plays
  iOS audio through the speaker.
- **Internet access.** iOS apps share your Android device's outbound network connection, while
  internal listening services stay confined to loopback.
- **Install `.ipa` apps.** Share an `.ipa` or IPA-format `.tipa` file to the app or open it
  with *"Install in iOS"* to install unencrypted builds onto the Home Screen. (App Store
  downloads are encrypted and will not run.) For downloads inside iOS, install **iDroid
  Assistant** in the app's settings, then share a file from Files and confirm in iOS.
- **Browse an Android folder in Files (experimental).** Choose *Shared Android folder* in
  settings, grant read access to one folder, and connect it from the iOS assistant.

## How it works

Android and iPhone both use arm64, so iDroid-frankel replaces only the kernel:

- **`ikernel` plays XNU.** Guest system calls are intercepted via `seccomp` and answered by
  `ikernel` (BSD calls, Mach IPC, IOKit, and more).
- **Real processes.** Each iOS process runs as a Linux process inside the app's sandbox,
  sharing kernel state through shared memory.
- **Metal on Vulkan.** Metal is translated to Vulkan through
  [reims-vgpu](https://github.com/steelbrain/reims-vgpu) and `metal2vulkan` with
  PowerVR-specific patches.
- **Hardware described, not emulated.** Display, touch, volume keys, speaker, and motion
  sensors are exposed directly to iOS as its own devices.

For technical details, see [docs/architecture.md](docs/architecture.md) and
[gpu/README.md](gpu/README.md).

## Build from source

For a local build with hardware rendering, use macOS with Xcode and the iOS SDK.
Set `ANDROID_HOME` and `ANDROID_NDK` for Android SDK Platform 37 and NDK 29.
Install the [build tools](docs/building.md) and [GPU prerequisites](gpu/README.md),
including Go 1.26 or later and the Rust toolchain for `aarch64-linux-android`.

Run from the repository root. Build the components before packaging because
`build-apk.sh` can produce an APK with missing features if their outputs are absent.

```sh
scripts/gpu-sources.sh
scripts/build-gpu.sh
scripts/build.sh
scripts/build-camera.sh
scripts/build-audio.sh
scripts/build-dns.sh
scripts/build-installer.sh
scripts/build-location.sh
scripts/build-store.sh
scripts/build-apk.sh
```

Check the packaging output for missing components. With the Pixel connected,
run `adb install -r build/apk/idroid.apk`. If multiple devices are connected,
set `ANDROID_SERIAL` to the Pixel's serial from `adb devices`.

## Troubleshooting

Read [KNOWN-ISSUES.md](KNOWN-ISSUES.md) before opening an issue. To share logs for a bug report,
long-press the app's icon → **Settings** → **Share logs** right after the problem (before
reopening the app, as each boot overwrites the log) and attach the ZIP to a
[bug report](https://github.com/fatxlist/iDroid-frankel/issues/new).

If an app stalls the first time you open it, the PowerVR driver may be compiling
graphics pipelines. To measure this, bring the iOS Home Screen to the foreground
and run [`gpu/perf/first-open.sh X Y`](gpu/perf/first-open.sh) with the app icon’s
Android screen coordinates. The script taps the icon via ADB and reads the GPU log.

## Documentation

| Document | Contents |
| --- | --- |
| [docs/building.md](docs/building.md) | Building from source, deploying from a computer, and host-side firmware setup |
| [docs/development.md](docs/development.md) | Running tests, `ikernel` options, remote panel/audio tools, and debugging |
| [docs/architecture.md](docs/architecture.md) | System internals, Android app details, host links, and repository layout |
| [gpu/README.md](gpu/README.md) | Hardware rendering, GPU build, tests, and frame-rate benchmarks |
| [Pixel 10 performance checks](docs/gpu/frankel.md) | Backport decisions and independent frame timing experiments |
| [docs/gpu/README.md](docs/gpu/README.md) | GPU engineering notes and driver workarounds |
| [KNOWN-ISSUES.md](KNOWN-ISSUES.md) | Known issues and Pixel 10 GPU status |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Licensing rules, DCO sign-off, and clean-room policy |

## Legal

iDroid-frankel, a fork of iDroid, is an independent project, not affiliated with or endorsed by
Apple, Google, or the upstream iDroid project. iOS and iPhone are trademarks of Apple Inc.;
Android is a trademark of Google LLC.

This repository contains no firmware and no code of Apple's. `kernel/gen/` holds names of
system calls and MIG routines taken from the tables in Apple's open-source XNU;
`gpu/bundle/compat/` declares a few calls and records as those sources give them, and names
one class of the firmware's IOGPU framework, for the link.

The Android robot in the app's icon and boot picture is reproduced or modified from work
created and shared by Google and used according to terms described in the
[Creative Commons 3.0 Attribution License](https://creativecommons.org/licenses/by/3.0/).
The apple is the project's own drawing.

## License

Copyright (C) 2026 the iDroid authors (each commit's author, in the git history).

iDroid-frankel is free software: you can redistribute it and/or modify it under the terms of
the GNU General Public License as published by the Free Software Foundation, either version 3
of the License, or (at your option) any later version ([LICENSE](LICENSE)). It is
distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the
implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. Each source file
names its license on its first line (`SPDX-License-Identifier`).

As section 7(e) of the GPL allows, the license grants no rights under trademark law to the
name "iDroid" or to the project's picture: see [TRADEMARKS.md](TRADEMARKS.md).

Other people's work in the repository and in the app stays under its own license:

- `gpu/patches/` holds changes to `reims-vgpu` and `metal2vulkan`, which are their authors'
  under the GNU GPL (version 2 or later) or LGPL (version 3 or later); the patches, and
  `gpu/bundle/compat/` that the bundle's build uses, carry those licenses
  (`GPL-2.0-or-later OR LGPL-3.0-or-later`). The app carries the two built from their
  sources at the commits `gpu/sources.lock` pins, with these patches.
- `tools/fwprep/aea/` is blacktop's, under the MIT license
  ([its LICENSE](tools/fwprep/aea/LICENSE)).

Contributions are under the license of the files they change, signed off under the
Developer Certificate of Origin: [CONTRIBUTING.md](CONTRIBUTING.md).
