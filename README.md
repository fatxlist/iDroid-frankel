<p align="center">
  <img src="assets/idroid-logo.svg" alt="iDroid-frankel" width="112" height="112">
</p>

<h1 align="center">iDroid-frankel</h1>

<p align="center">
  Run iOS on the <strong>Google Pixel 10</strong> inside an Android app.<br>
  No root or flashing required.
</p>

<p align="center">
  <strong><a href="https://github.com/fatxlist/iDroid-frankel/releases/download/beta/iDroid-beta.apk">Download beta APK</a></strong> ·
  <a href="https://github.com/fatxlist/iDroid-frankel/releases/download/beta/iDroid-beta.apk.sha256">SHA-256</a> ·
  <a href="https://github.com/fatxlist/iDroid-frankel/actions/workflows/apk.yml?query=branch%3Amain">Builds from main</a> ·
  <a href="KNOWN-ISSUES.md">Known issues</a>
</p>

**iDroid-frankel** is an experimental, independent fork of [iDroid](https://github.com/tiann/iDroid)
for the base Pixel 10 (`frankel`). It runs ARM64 code directly on Tensor G5 and translates
Metal graphics to Vulkan for the PowerVR GPU. For other devices, check the upstream project.

[Install](#install-on-pixel-10) · [First boot](#first-boot) · [Using iDroid](#using-idroid) · [Troubleshooting](#troubleshooting) · [Build from source](#build-from-source)

## Target device

Before you start, free up **50 GB** on your phone. Setup downloads about **11 GB** over
the network unless you supply the matching IPSW file.

| Component | Target |
| --- | --- |
| Phone | Google Pixel 10 (`frankel`), Tensor G5, 12 GB RAM |
| Android | Android 17 (SDK 37), 4 KiB memory pages |
| Graphics | PowerVR DXT-48-1536, system Vulkan 1.4 driver |
| Guest firmware | iOS 27.2.1 (`24B156`) for iPhone 14 (`iPhone14,7`) |

The APK contains no Apple firmware. Setup downloads it directly from Apple.
You are responsible for complying with Apple's license.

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

1. Run the device checks for the CPU, kernel, memory, storage and GPU.
2. Follow the prompts in Android Developer options to lift the child process limit.
   Allow iDroid to run in the background so Android can keep the iOS processes alive.
3. Download the firmware or select a local IPSW matching the build above.
   You can resume an interrupted download.
4. Let iDroid unpack the firmware and start iOS. The first boot can take several minutes.
   If startup stalls, [save the logs](#troubleshooting) before retrying.

## Using iDroid

| Task | How to do it |
| --- | --- |
| Return to the iOS Home Screen | Press Android Back or swipe inward from the right edge. |
| Check connectivity | Open a page in Safari. iOS shares Android's connection even when the guest shows no service. |
| Adjust sound | Use the Pixel's volume keys to control speaker playback. |
| Install an app from Android | Open an unencrypted `.ipa` or IPA-format `.tipa` with **Install in iOS**. Encrypted App Store downloads cannot run. |
| Install from iOS Files | Enable **iDroid Assistant** in settings, share the file from Files and confirm installation. |
| Share a folder (experimental) | Select **Shared Android folder** in settings, grant read access to one folder and connect it in the assistant. |

The Pixel display supports up to 120 Hz. Actual frame rates vary with the app, GPU load
and temperature. See [Pixel 10 performance checks](docs/gpu/frankel.md) for measurement details.

## How it works

Each iOS process runs as a Linux process inside the Android app sandbox.
`ikernel` handles guest system calls, Mach IPC and IOKit, with shared memory
keeping kernel state accessible across processes.

[reims-vgpu](https://github.com/steelbrain/reims-vgpu) and `metal2vulkan` translate
Metal commands to Vulkan. This fork includes [PowerVR patches](gpu/patches/),
a graphics pipeline cache and dedicated workers for display swaps.
The Android app supplies touch input, audio and motion sensor data.

## Build from source

For a local build with hardware rendering, use macOS with Xcode and the iOS SDK.
Set `ANDROID_HOME` and `ANDROID_NDK` for Android SDK Platform 37 and NDK 29.
Install the [build tools](docs/building.md) and [GPU prerequisites](gpu/README.md),
including Go 1.26 or later and the Rust toolchain for `aarch64-linux-android`.

See the [APK workflow](.github/workflows/apk.yml) for the build order and the
guest components used by CI. For local packaging, run `scripts/build-apk.sh` after
building or staging all components. Check its output for missing features before
installing with `adb install -r build/apk/idroid.apk`.

## Troubleshooting

**Startup stalled or the app crashed?** Before starting iOS again, long-press the
iDroid icon and choose **Settings → Share logs**. Each boot overwrites the previous
log. Review the ZIP for private information before attaching it to a
[bug report](https://github.com/fatxlist/iDroid-frankel/issues/new). Include the APK
version or commit, your Android build and steps to reproduce the problem.

Check [known issues](KNOWN-ISSUES.md) for current limitations and workarounds.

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

The Android robot in the boot animation is reproduced or modified from work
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
