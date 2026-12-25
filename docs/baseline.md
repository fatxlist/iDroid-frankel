# База измерений: Pixel 10 (`frankel`)

Зафиксировано в рамках задачи 0.1 (`docs/PLAN_idroid_pixel10.md`), дата снятия: `2026-12-25`.

## 1. Репозиторий и апстрим

| Параметр | Значение |
| :--- | :--- |
| Ветка | `plan/pixel10` (от `origin/main`) |
| `origin` | `https://github.com/fatxlist/iFrankel.git` |
| Базовый коммит (`plan/pixel10`) | `30d5e5c4db3947e7ba46ff16ee0652e6febdf7ac` (`2026-12-24 01:47:50 +0400`) |
| Сообщение базового коммита | `ci(apk): build iOS guest assets on macos-15 (arm64); macos-15-intel runners are unavailable` |
| `upstream` | `https://github.com/tiann/iDroid.git` |
| `upstream/main` (на 2026-12-25) | `d37121824d18a1b57fde56c80975c00b564b2f5e` (`2026-12-25 14:04:15 +0800`, `kernel: give each guest thread a CPU number of its own (#4921)`) |
| Общий предок (`merge-base`) | `60710777dd401b5d7846961d7ba6aebc6b7b0851` (`2026-12-19 22:56:31 -0800`, `abi: check that re-adding one socket filter leaves the other quiet (#3897)`) |
| Отставание / расхождение с `upstream/main` | позади на **399** коммитов, впереди на **1115** коммитов (`git rev-list --left-right --count upstream/main...plan/pixel10`) |
| `gpu/sources.lock` (`reims-vgpu`) | `e343e4c18365b9e0fcd17b6f6b4bdc8f9fa9fbf1` |
| `gpu/sources.lock` (`metal2vulkan`) | `e57bd01c3643bb89bf70814d7563ec0b1d899fa2` |

## 2. Устройство, ОС и драйвер

| Параметр | Значение |
| :--- | :--- |
| Устройство | `Pixel 10` (`ro.product.device=frankel`, `ro.hardware=frankel`) |
| SoC | `Tensor G5` (`ro.soc.model=Tensor G5`) |
| Android | `17` (SDK `37`), сборка `CP4A.261205.008.B3` |
| Build fingerprint | `google/frankel/frankel:17/CP4A.261205.008.B3/16940461:user/release-keys` |
| Security patch | `2026-12-05` |
| Ядро Linux | `6.12.81-android16-6-ge0dafbce8d5c-ab16588451-4k #1 SMP PREEMPT Tue Oct 13 08:02:15 UTC 2026 aarch64` |
| ОЗУ (`MemTotal`) | `11 821 616 kB` (~11.27 GiB / 12 GB) |
| GPU | `PowerVR D-Series DXT-48-1536 MC1` (`vendorID: 0x1010`, `deviceID: 0x71061212`) |
| Драйвер OpenGL ES | `OpenGL ES 3.2 build 26.1@6967606` (`Imagination Technologies, PowerVR D-Series DXT-48-1536`) |
| Драйвер Vulkan | `PowerVR D-Series Vulkan Driver`, `driverInfo: 26.1@6967606` (`driverVersion: 6967606`), device `apiVersion: 1.4.344` (`4211032`), instance `apiVersion: 1.4.0` (`4210688`) |

## 3. Накопитель

| Параметр | Значение |
| :--- | :--- |
| UFS | `256GB,Samsung` (`ro.boot.hardware.ufs=256GB,Samsung`) |
| Шифрование | File-based Encryption: `true` |
| `/data` (`/dev/block/dm-66`) | Всего `228G` (`239 543 380 K`), занято `175G` (77%), свободно `53G` (`55 579 736 K`, 23%) |
| `dumpsys diskstats` | `Latency: 1ms [512B Data Write]`, `Recent Disk Write Speed: 30 725 kB/s` |

## 4. Конфигурация iDroid / iFrankel на устройстве

| Параметр | Значение |
| :--- | :--- |
| APK | `dev.idroid.panel`, `versionName=0.9-916-g30d5e5c4`, `versionCode=1623` (`minSdk=26`, `targetSdk=37`, `DEBUGGABLE`), установлен `2026-12-24 14:39:24` |
| Гостевая iOS | `iPhone OS 27.2.1` (build `24B156`), `DeviceTree.d27ap.im4p` |
| Виртуальный диск | `files/disks/disk0s1` (`137 438 953 472` байт / 128 GiB sparse) |
| Дисплей (`files/display-mode`, `phone-display.xml`) | `1170x2628@3` (390×876 pt @ 3x) |
| Присутствующие файлы-маркеры в `files/` | `display-direct`, `display-sync-v3`, `avc-decoder`, `avc.enabled` (0 байт); `hevc-decoder` отсутствует |

## 5. Наблюдения по расхождениям с планом на старте

- Драйвер PowerVR `26.1@6967606` уже установлен на Android 17 (`CP4A.261205.008.B3`), поэтому пункт «драйвер 26.1 (обновление Android)» из Фазы 2 уже входит в базовую конфигурацию.
- В каталоге данных `dev.idroid.panel` (`files/`) уже присутствуют маркеры `display-direct` и `avc-decoder` — это нужно учитывать при A/B-проверках в Фазе 2.
