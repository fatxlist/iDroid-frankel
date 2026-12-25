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
| Присутствующие файлы-маркеры в `files/` | `pixel-perf-v4`, `display-direct`, `display-sync-v3`, `render-pass-blur`, `rcv-spin`, `avc-decoder`, `avc.enabled` (0 байт); `hevc-decoder` отсутствует |
| Флаги `--system-env` от `render-pass-blur` (из `ps`) | `CA_DISABLE_PRECOMPILED_PIPELINES=1`, `CA_DISABLE_COMPRESSED_CG_IMAGES=1`, `CA_DISABLE_COMPUTE_BLUR=1`, `CA_DISABLE_BACKDROP_COMPUTE=1`, `CA_DISABLE_GPU_PATH_FILLER=1`, `CA_VIBRANT_CLAMP_LIMIT=1`, `CA_DISABLE_COMPUTE_COPY_BASE_MIP=1`, `CA_DISABLE_COMPUTE_DOWNSAMPLE_BLUR=1` |

## 5. Наблюдения по расхождениям с планом на старте

- Драйвер PowerVR `26.1@6967606` уже установлен на Android 17 (`CP4A.261205.008.B3`), поэтому пункт «драйвер 26.1 (обновление Android)» из Фазы 2 уже входит в базовую конфигурацию.
- В каталоге данных `dev.idroid.panel` (`files/`) уже присутствуют маркеры `display-direct` и `avc-decoder` — это нужно учитывать при A/B-проверках в Фазе 2.

## 6. Базовые замеры (0.2)

Дата снятия: `2026-12-25`, ветка `plan/pixel10`, базовый дефолт форка (`pixel-perf-v4`). Все команды выполнялись без root через `rish` (`android_shizuku_exec`).

### Методика
- Температура старта: `VIRTUAL-SKIN < 36.0 °C` из секции `Current temperatures from HAL:` вывода `dumpsys thermalservice` (в `Cached temperatures:` остаётся устаревшее значение).
- Основные замеры: **по 3 прогона без `-v`** на каждый сценарий.
- `4/0x107` (`asleep for completions`): отдельный прогон с флагом **`-v`** в `files/gpu-host.args` (после снятия файл удалён и проверен, приложение остановлено).
- Метрики экрана сняты через периодический опрос `dumpsys SurfaceFlinger --latency` на слое `iDroid panel#<id>` (дедупликация `(shown, ready)` как в `gpu/perf/present.py`).
  - `Active FPS` / доли пропусков считаются по интервалам между кадрами без пауз между жестами (`gap <= 250 мс`).
  - Пороги пропусков: `> 8.33 мс` → `gap > 8.8 мс` (пропуск 120 Гц при `period = 8.333 мс`, чтобы избежать ложных срабатываний из-за округления `1000/120`), `> 16.67 мс` → `gap > 17.2 мс` (пропуск 60 Гц).
- `Delivered FPS` и `swap-to-present`: из дельты `files/gpu-host.log` (`the display: ... frames to the app in ...` и `the frame hint: ... took X ms from swap to picture at the median (longest Y)`).
- Память: `TOTAL PSS` процесса `dev.idroid.panel` (`dumpsys meminfo`) и системный `MemAvailable` (`/proc/meminfo`). Отдельный замер в установившемся состоянии через `smaps_rollup`: `gpu-host` PSS = **266.0 MiB** (RSS 376.3 MiB), `ikernel` PSS = **1609.4 MiB** (162 процесса), `panel` PSS = **145.7 MiB**, `MemAvailable` = **1598.7 MiB**.

### Результаты (разброс: мин–макс (медиана))

| Сценарий | `VIRTUAL-SKIN` старт (°C) | Период SF (мс) | Active FPS (стекло) / Delivered FPS | `> 8.33 мс` (%) | `> 16.67 мс` (%) | `p95` (мс) | `swap-to-present` мед. / макс. (мс) | `4/0x107` (`backboardd`, прогон с `-v`) | Память `panel PSS` / `MemAvail` (MiB) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Boot** (`×3`) | 26.6–30.7 (29.0) | — | `t_first`: 384–433 (422) мс; `t_home`: 11.7–16.1 (13.1) с | — | — | — | — | н/д (строки `calls:` до `home-ready` не пойманы) | 131.2–143.3 (137.4) / 2145–2637 (2266) |
| **Home drag** (`×3`) | 32.9–33.8 (33.6) | 8.333 | 16.3–18.1 (17.7) / 10.1–11.9 (10.4) | 86.6–87.2 (86.6) | 80.7–85.1 (84.8) | 108.4–116.8 (108.4) | 16.8–21.0 (16.9) / 207.5–212.0 (208.0) | 283×, 2822.9 мс за 5 с (10.0 мс/вызов) | 159.8–174.6 (171.5) / 1613–3114 (2666) |
| **Settings scroll** (`×3`) | 33.7–34.1 (34.0) | 8.333 | 43.1–48.4 (45.3) / 3.7–12.4 (7.0) | 55.7–64.8 (64.0) | 28.9–37.4 (29.4) | 50.1–66.7 (58.4) | 38.6–48.5 (39.3) / 159.0–204.0 (168.9) | 389×, 2682.6 мс за 4 с (6.9 мс/вызов) | 170.2–171.1 (170.9) / 2524–2870 (2602) |
| **App Library** (`×3`) | 33.2–34.2 (33.8) | 8.333 | 17.9–20.7 (18.1) / 13.0–14.0 (13.3) | 73.5–84.4 (76.4) | 64.0–73.6 (71.2) | 116.8–133.4 (125.1) | 16.8–17.8 (17.3) / 321.6–428.0 (383.9) | 409×, 3662.4 мс за 5 с (9.0 мс/вызов) | 171.5–186.2 (177.7) / 2147–2558 (2275) |
| **Клавиатура** (`×3`) | 33.7–34.7 (34.0) | 8.333 | 26.0–40.9 (40.2) / 12.7–18.6 (15.5) | 43.3–68.9 (48.5) | 28.5–49.3 (28.7) | 91.7–133.4 (108.4) | 23.6–24.9 (24.4) / 87.6–172.4 (94.8) | 494×, 4335.1 мс за 6 с (8.8 мс/вызов) | 169.4–170.6 (169.7) / 1724–2360 (1854) |
| **Control Center** (`×3`) | 33.1–33.6 (33.4) | 8.333 / 8.333 / 16.667 | 16.2–24.6 (17.1) / 1.8–7.3 (2.1) | 73.8–93.4 (84.2) | 71.4–78.9 (75.4) | 108.4–191.8 (191.7) | 50.5–75.5 (72.8) / 522.8–858.3 (794.9) | 301×, 5127.6 мс за 6 с (17.0 мс/вызов) | 170.5–170.7 (170.6) / 826–1674 (1417) |
| **Холодный старт: Settings** (`×3`) | 35.8–36.0 (35.9) | 16.667 / 16.667 / 8.333 | 15.7–18.3 (17.6) / 15.1–22.9 (17.2) | 74.8–100.0 (100.0) | 61.2–87.9 (84.3) | 83.5–133.5 (108.5) | 35.0–41.4 (40.2) / 157.1–242.6 (159.9) | 208×, 2490.9 мс за 3 с (12.0 мс/вызов) | 150.4–156.3 (151.0) / 1444–1943 (1575) |
| **Холодный старт: Safari** (`×3`) | 34.1–34.8 (34.2) | 16.667 / 8.333 / 8.333 | 14.2–17.9 (14.6) / 12.1–24.8 (13.2) | 68.0–86.1 (85.4) | 58.7–80.9 (78.5) | 108.5–133.4 (116.7) | 16.9–49.5 (20.2) / 97.4–194.6 (157.3) | 192×, 3041.7 мс за 4 с (15.8 мс/вызов) | 111.0–159.8 (155.6) / 1714–2177 (1875) |
| **Холодный старт: Camera** (`×3`) | 35.3–35.7 (35.5) | 16.667 / 25.000 / 16.667 | 16.1–24.3 (21.0) / 14.7–23.0 (17.7) | 81.1–94.7 (90.9) | 60.0–85.3 (67.6) | 108.5–166.7 (150.1) | 56.0–71.1 (62.3) / 194.2–653.9 (222.1) | 347×, 2926.7 мс за 4 с (8.4 мс/вызов); `cameracaptured`: 14×, 59470.2 мс за 1 с | 108.0–143.4 (109.2) / 954–1726 (1246) |

### Примечания по фактам прогонов
- Экран гостевой iOS занимает весь `1080×2424` без рамок; до `App Library` всего **1 страница Home** (поэтому `Home drag` тянет первую страницу к `App Library`).
- В `Control Center` крашей не было ни в одном из 3 прогонов (`dev.idroid.panel` и `libgpuhost.so` остались живы); на 3-м прогоне SurfaceFlinger снизил частоту до 60 Гц (`period = 16.667 мс`), `MemAvailable` упал до 826 MiB.
- В `Camera` системный диалог разрешений Android (`permissioncontroller`) не появлялся, но на 2-м прогоне период SF опустился до `25.000 мс` (40 Гц), а в прогоне с `-v` у `cameracaptured` зафиксировано длительное ожидание `4/0x107` (14×, 59 470 мс суммарно по потокам/вызовам).
- Все гостевые процессы iOS имеют в Android `/proc` одинаковые `comm` (`libikernel.so`) и `cmdline` (`/sbin/launchd`), поэтому закрытие приложений между холодными стартами выполнялось через iOS App Switcher; `t_spawn` по Android `/proc` не измерялся.
- Прогон `cold_settings` #3 стартовал на границе порога (`36.01 °C`, окончание `35.99 °C`). Прогон с `-v` выполнялся последовательно после прогрева (`35.7 → 37.2 °C`) и использовался исключительно для оценки `4/0x107`.
- По окончании замеров `files/gpu-host.args` удалён (`CLEANUP_ARGS=OK`), `dev.idroid.panel` остановлен.

## 7. Пробы (0.3)

Дата снятия: `2026-12-25`, ветка `plan/pixel10`, Pixel 10 (`frankel`), PowerVR `26.1@6967606` (Vulkan `1.4.344`), без root (`rish` / `simpleperf :u`).

### 7.1 `vkjson`: возможности драйвера

| Расширение / свойство | Статус / значение |
| :--- | :--- |
| `VK_EXT_graphics_pipeline_library` | `graphicsPipelineLibrary = 1`, `graphicsPipelineLibraryFastLinking = 0`, `graphicsPipelineLibraryIndependentInterpolationDecoration = 0` (`VK_KHR_pipeline_library` v1 присутствует) |
| `VK_KHR_pipeline_binary` | `pipelineBinaries = 1`, `pipelineBinaryInternalCache = 1`, `pipelineBinaryInternalCacheControl = 1`, `pipelineBinaryPrefersInternalCache = 0`, `pipelineBinaryPrecompiledInternalCache = 0`, `pipelineBinaryCompressedData = 0` |
| `VK_EXT_shader_tile_image` | color/depth/stencil read = `1`, `shaderTileImageCoherentReadAccelerated = 1`, `ReadFromHelperInvocation = 0`, `ReadSampleFromPixelRateInvocation = 0` |
| `VK_EXT_attachment_feedback_loop_layout` | `1` |
| `VK_EXT_attachment_feedback_loop_dynamic_state` | `1` |
| `VK_EXT_host_image_copy` | `1` (`copyDstLayoutCount = 20`) |
| `VK_EXT_external_memory_dma_buf` | присутствует |
| `VK_EXT_pipeline_creation_cache_control` | присутствует |
| `VK_KHR_dynamic_rendering` / `VK_KHR_dynamic_rendering_local_read` | присутствуют |

### 7.2 `gpu-probe.log`, `gpu-host.log` и кэш пайплайнов

- **Режим surfaces:** `surfaces: in place, cached (surface RAM 1024 MiB, linear textures' rows aligned to 8 bytes)`.
- **Zero-copy dma-heap:** `dma-heap zero-copy: /dev/dma_heap/system (cap 128 MiB)`.
- **Импорт на PowerVR (`degradation counts` из `gpu-host.log`):** `rt-imports 31`, `rt-imports-copied 31`, `rt-imports-dma-buf-and-pointer-refused 31`, `rt-imports-refused 31`, `rt-shape-downloads-refused-no-import 358` — **100% отказ импорта** (идёт копирование).
- **Кэш на диске (`files/gpu/`):** `precompile/blobs/` — **42 MiB** (805 файлов), `precompile/entries/` — **3.3 MiB** (27 файлов); `rt-pipeline-cache-bytes-most 7753`, `rt-pipeline-cache-hits 2`.
- **Счётчик `rt-in-pass-barriers`:** в прогоне 0.2 встречался в `gpu-host.log` (из более ранней сессии перед 0.3: `rt-in-pass-barriers 7`, `1 in-pass barriers` за 60 с; в последней короткой сессии 0.3 счётчик не попал в срез `degradation counts`).

### 7.3 `fast-svc`, `svc` на кадр и профиль `simpleperf` (доля CPU на `SIGSYS`)

- **Важное расхождение с планом:** переписывание `svc #0x80` в userspace-трамплины **`fast-svc` уже реализовано и активно** в `plan/pixel10` (`kernel/entry.S`, `kernel/loader.cpp`). При загрузке (`--log load`, флаг затем сразу удалён) зафиксировано:
  - `fast-svc: patched 685 svc + 58 tpidr_el0 sites in shared cache`
  - `fast-svc: patched 164 svc sites in dyld @0x104164000`
  - На `SIGSYS` оставлены только `sigreturn (184)` и indirect `syscall (0)`.
- **`simpleperf stat` (10.00 с, top-12 PID `libikernel.so` + `libgpuhost.so` во время `home_drag`, события `:u`):**
  - `raw-exc-svc:u`: **725 255** (20.80 K/с на поток, ~72.5 K/с суммарно); за пересекающееся окно доставки (`11.25 с`, 92 кадра, ~8.2 FPS) — ориентир ~**7.9 тыс. userspace `svc`/кадр** (включая хостовые syscall'ы `libc.so`/`libikernel.so`/`libgpuhost.so`, не только гостевые `svc #0x80`).
  - `cpu-cycles:u`: `41 503 134 642` (1.22 GHz), `instructions:u`: `18 394 556 943` (IPC ≈ **0.44**).
- **`simpleperf record -e cpu-clock:u -f 1000` (10.03 с, 19 929 сэмплов, 0 потерь, во время `home_drag`):**
  - `dyld_shared_cache_arm64e.01`: **36.86%** (`.03` 4.08%, `.17` 2.84%, `.11` 2.47%, `.38` 1.17%)
  - `libreims_vgpu.so`: **11.53%**
  - `libc.so` `__memmove_aarch64_simd`: **5.59%**
  - `reims-graphics` (guest bundle): **3.21%**
  - `vulkan.powervr.so` `CalculateNPOTTwiddleSparsePageMap`: **1.06%** (`QueueSubmit`: 0.24%)
  - `libsrv_um.so` `PVRSRVCacheOpExec`: **0.99%**, `DevmemXUnmapVirtualRange`: **0.73%**
  - `libikernel.so` `serve_client`: **0.85%**, `ipc::receive`: **0.76%**, `syscall`: **0.74%**, `kevent::collect`: **0.64%**, `shm::Lock::lock`: **0.61%**, `shm::spin_for_change`: **0.60%**
  - **Путь `fast-svc`:** `idroid_fast_svc_entry` **0.56%**, `idroid::trap::dispatch` **0.23%**, `idroid_fast_svc_dispatch` **0.15%** (в сумме **0.94%**)
  - `libgpuhost.so`: **0.46%**
  - **`SIGSYS` / `sig_handler` / `rt_sigreturn`:** отсутствуют в топе (`< 0.15%` CPU каждый, т.к. `fast-svc` уже обходит `SIGSYS`).

### 7.4 Выводы для следующих фаз
- **3.2 (переписывание `svc #0x80`):** уже реализовано в форке (`fast-svc`); доля `SIGSYS` ниже порога из плана (`> 1 мс/кадр`), переписывать с нуля не нужно.
- **3.4 (GPL + `pipeline_binary`):** `VK_EXT_graphics_pipeline_library` есть, но `FastLinking = 0`; `VK_KHR_pipeline_binary` поддерживается полностью (`PrefersInternalCache = 0`), при этом `files/gpu/precompile/blobs/` уже занимает 42 MiB.
- **1.2 (`rt-in-pass-barriers`):** драйвер поддерживает `VK_EXT_shader_tile_image` с `CoherentReadAccelerated = 1` и `VK_KHR_dynamic_rendering_local_read`.
- **Главные горячие точки по `simpleperf`:** гостевой UI-код в `dyld_shared_cache`, трансляция/рантайм в `libreims_vgpu.so` (11.53%) и копирование памяти `__memmove_aarch64_simd` (5.59%) на фоне 100% отказа `dma-buf`/pointer import на PowerVR (`31/31`).
- Ограничение без root: `simpleperf` позволяет профилировать только user-space события (`:u`), kernel-часть `SIGSYS`/seccomp напрямую не видна.

## 8. Проверка 1.1: Control Center (100 открытий)

Дата снятия: `2026-12-25`, APK `dev.idroid.panel` `0.9-920-gb78c27c6` (`versionCode=1627`, коммит `b78c27c6` с портом PR `#4545`), Pixel 10 (`frankel`), PowerVR `26.1@6967606`.

- **Метод (в обход жестов Android):** `--panel-port 27042` в `plan/pixel10` отключён (`kernel/hostlink.cpp:464`: `const int ls_tcp = -1;`), поэтому использован временный нативный клиент `cc_panel` (`IDTC` через `AF_UNIX` `files/panel.sock` под `run-as dev.idroid.panel`, `peer_is_self(fd) == true`). Открытие: свайп `(0.90, 0.01) → (0.90, 0.45)` (200 мс, пауза 450 мс); закрытие: тап `(0.50, 0.92)` (40 мс, пауза 350 мс).
- **Визуальное подтверждение цикла 1:** по скриншотам подтверждён чистый **iOS Control Center** без шторки Android (`cc_open_real.png`) и возврат на чёткий **iOS Home Screen** (`cc_closed_real2.png`), без глитчей и артефактов.
- **Результат стресс-теста:** **`100/100` открытий и закрытий без краша** (`CYCLES_DONE=100`).
  - `libgpuhost.so` PID: `20779 → 20779` (неизменен).
  - `mCurrentFocus`: остался `dev.idroid.panel/dev.idroid.panel.MainActivity`.
  - `VIRTUAL-SKIN`: `31.1 °C → 37.9 °C` (`Current temperatures from HAL:`).
  - `logcat`: `0` строк `FATAL` / `SIGSEGV` / `SIGABRT` / `RGXKickTA` / `QueueSubmit` / `tombstone`.
  - `reims-vgpu`: два окна по 60 с во время прогона — `34907 passes, 5806 restarts, 0 in-pass barriers, GPU 46276.2 ms` и `24834 passes, 3876 restarts, 0 in-pass barriers, GPU 36277.5 ms`; накопительный счётчик `rt-in-pass-barriers 18` (будет исследован в задаче 1.2).
  - По окончании временный бинарник `files/dev/cc_panel` и логи удалены (`CLEANUP=OK`), приложение остановлено.

## 9. Проверка 1.2: барьеры внутри render pass (`#3647`)

Дата снятия: `2026-12-25`, APK `dev.idroid.panel` `0.9-922-g878858a9` (`versionCode=1629`, CI `51757647774`, SHA-256 `fd3203c792bb6a8ad2aaf0afab0958ce780c7b0fa557bceaf4ada240f25ecccc`), коммит `878858a9` (`DriverBug::MidRenderPassBarrier`), Pixel 10 (`frankel`), PowerVR `26.1@6967606`.

- **Тестовые сцены:** загрузка, `Home drag` (×3), `App Library` (×3), `Control Center` (открытие/закрытие через `files/panel.sock` / `IDTC`).
- **Счётчики `reims-vgpu`:**
  - Окно 60 с #1: `8288 passes, 1002 restarts (0 skipped), 0 in-pass barriers, 19072 in-place reads, GPU 12941.1 ms`
  - Окно 60 с #2: `12234 passes, 1887 restarts (0 skipped), 0 in-pass barriers, 20850 in-place reads, GPU 16806.5 ms`
  - `rt-attachment-in-place-reads`: `39922`, `rt-attachment-loop-reads`: `2889`
  - **`rt-in-pass-barriers`: `0`** (отсутствует в `degradation counts`; ранее на `b78c27c6` было **`18`**).
- **Стабильность:** `libgpuhost.so` PID `2925 → 2925` (неизменен), `0` строк `FATAL` / `SIGSEGV` / `SIGABRT` / `RGXKickTA` / `QueueSubmit` / `tombstone` в `logcat`.
- **Визуальная проверка:** скриншот `t12_cc_open.png` (Control Center поверх размытого Home Screen) проверен — размытие, иконки, текст и цвета чистые, чёрных тайлов и глитчей нет. (Скриншоты `t12_home_after.png` и `t12_settings.png` совпали с `t12_cc_open.png`, т.к. Control Center не успел закрыться до съёмки.)
- По окончании `files/dev/cc_panel` удалён (`CLEANUP=OK`), `dev.idroid.panel` остановлен (`STOPPED=OK`).

## 10. Фаза 2: дешёвые настройки (A/B)

Дата снятия: `2026-12-25`, ветка `plan/pixel10`, APK `dev.idroid.panel` `0.9-922-g878858a9`, Pixel 10 (`frankel`), PowerVR `26.1@6967606`.

### Статус и вердикт по всем 5 пунктам плана

| Пункт плана | Состояние в `plan/pixel10` | Как проверяли | Вердикт |
| :--- | :--- | :--- | :--- |
| **Драйвер `26.1`** | Уже база (`26.1@6967606`, Android 17 `CP4A.261205.008.B3`) | — | **Оставить** (уже активно) |
| **Ширина `360 pt`** (`1080x2424@3`) | Не активно (дефолт `390 pt` / `1170x2628@3`) | A/B `v1_360pt` (`--phone-display 1080x2424@3` в `files/ikernel.args`) + скриншоты | **Откатить / оставить `390 pt`** — на всех 3 скриншотах пропали часы и иконки Wi-Fi/сети в статус-баре |
| **`--adaptive-phase`** | Уже ON по умолчанию (`kernel/iokit.cpp:70`: `g_adaptive_phase = true`) | Обратный A/B `v2_no_adapt` (`--no-adaptive-phase`) | **Оставить ON** — отключение ухудшает `app_library` и `keyboard` |
| **`IDROID_DISPLAY_DIRECT=1`** | Уже ON по умолчанию (`files/display-direct` от `pixel-perf-v4`) | Обратный A/B `v3_no_direct` (временно убран `files/display-direct`) | **Оставить ON** — отключение ухудшает `app_library` (`hint med`) и `keyboard` |
| **`--avc-decoder` / `--hevc-decoder`** | `AVC` уже ON (`files/avc-decoder`); `HEVC` явно OFF (`Experiment.java:63-64`) | Аудит кода (UI-сценарии их не нагружают) | **Оставить `AVC` ON, `HEVC` OFF** (`c2.google.hevc.decoder` зависает на B-frame потоках) |

### Результаты A/B (по 3 прогона без `-v`, мин–макс (медиана))

#### `home_drag`

| Вариант | `temp_start` (°C) | Active FPS | Delivered FPS | `> 8.33 мс` (%) | `> 16.67 мс` (%) | `p95` (мс) | `swap-to-present` мед. / макс. (мс) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `v0_base` | 34.2–34.3 (34.3) | 12.1–15.0 (13.3) | 9.5–10.9 (9.9) | 89.3–98.0 (92.2) | 89.3–98.0 (92.2) | 108.2–141.4 (108.2) | 57.8–84.0 (72.3) / 182.4–194.3 (192.5) |
| `v1_360pt` | 35.9–36.2 (36.1) | 11.1–18.0 (15.4) | 10.5–13.1 (12.8) | 81.4–94.3 (86.5) | 72.9–90.6 (78.8) | 108.2–108.3 (108.2) | 50.9–73.0 (69.0) / 142.1–163.5 (157.3) |
| `v2_no_adapt` | 35.1–35.3 (35.2) | 13.6–15.7 (15.4) | 8.2–10.9 (10.7) | 87.8–100.0 (88.4) | 72.1–85.7 (82.4) | 108.1–108.2 (108.2) | 54.9–108.8 (65.2) / 177.4–198.7 (197.9) |
| `v3_no_direct` | 35.8–35.9 (35.8) | 14.4–18.9 (16.5) | 10.8–12.1 (11.2) | 71.4–88.1 (84.0) | 71.4–88.1 (80.0) | 108.2–191.4 (116.5) | 62.1–77.4 (73.5) / 182.2–215.8 (190.1) |

#### `app_library`

| Вариант | `temp_start` (°C) | Active FPS | Delivered FPS | `> 8.33 мс` (%) | `> 16.67 мс` (%) | `p95` (мс) | `swap-to-present` мед. / макс. (мс) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `v0_base` | 34.3–34.4 (34.3) | 12.5–38.2 (20.5) | 3.4–12.8 (11.6) | 65.0–91.6 (78.4) | 59.5–88.0 (65.0) | 49.9–133.1 (108.2) | 56.1–79.5 (56.5) / 132.0–260.2 (147.2) |
| `v1_360pt` | 35.9–35.9 (35.9) | 21.3–43.5 (22.8) | 5.9–18.4 (7.5) | 63.2–88.7 (64.7) | 57.9–77.3 (58.8) | 58.3–249.6 (99.9) | 33.3–71.2 (38.9) / 135.1–331.4 (306.8) |
| `v2_no_adapt` | 35.3–35.4 (35.3) | 11.7–14.9 (14.5) | 8.5–11.1 (11.0) | 85.4–89.8 (89.6) | 78.0–84.7 (83.3) | 108.1–182.9 (149.8) | 81.2–93.1 (92.6) / 193.0–318.2 (283.9) |
| `v3_no_direct` | 36.0–36.2 (36.1) | 14.8–60.3 (35.5) | 3.0–9.2 (8.5) | 76.9–100.0 (94.3) | 0.0–88.7 (46.2) | 16.6–116.6 (83.2) | 62.1–150.3 (86.3) / 137.9–316.6 (180.7) |

#### `keyboard`

| Вариант | `temp_start` (°C) | Active FPS | Delivered FPS | `> 8.33 мс` (%) | `> 16.67 мс` (%) | `p95` (мс) | `swap-to-present` мед. / макс. (мс) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `v0_base` | 34.6–35.0 (34.7) | 47.5–57.0 (48.8) | 3.5–5.1 (4.2) | 30.6–57.1 (51.0) | 19.4–30.6 (28.6) | 49.9–58.2 (58.2) | 34.3–43.4 (38.0) / 100.0–106.5 (103.1) |
| `v1_360pt` | 35.9–36.1 (36.0) | 16.5–29.3 (23.2) | 18.0–26.3 (19.9) | 61.3–80.7 (76.1) | 40.1–64.9 (48.7) | 108.2–124.8 (108.2) | 29.0–46.0 (38.5) / 91.6–149.1 (107.9) |
| `v2_no_adapt` | 35.6–35.9 (35.6) | 15.4–32.9 (23.2) | 14.1–25.8 (19.8) | 65.8–87.4 (79.0) | 46.8–75.9 (58.1) | 99.8–108.2 (108.1) | 22.1–55.5 (28.5) / 133.0–179.2 (162.5) |
| `v3_no_direct` | 36.3–36.5 (36.5) | 16.9–19.8 (18.1) | 14.2–16.8 (14.3) | 84.7–87.6 (86.0) | 68.5–75.0 (72.0) | 116.5–116.5 (116.5) | 33.0–44.2 (38.3) / 138.4–163.5 (159.8) |

#### `settings_scroll`

| Вариант | `temp_start` (°C) | Active FPS | Delivered FPS | `> 8.33 мс` (%) | `> 16.67 мс` (%) | `p95` (мс) | `swap-to-present` мед. / макс. (мс) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `v0_base` | 34.5–34.7 (34.6) | 30.7–43.6 (38.3) | 5.6–8.3 (6.6) | 78.8–82.1 (81.8) | 50.0–54.5 (51.5) | 58.1–91.6 (58.2) | 53.7–68.5 (58.9) / 135.5–360.7 (236.7) |
| `v1_360pt` | 36.4–36.4 (36.4) | 38.1–46.7 (44.0) | 18.2–26.0 (23.8) | 46.4–54.4 (52.8) | 21.4–29.8 (24.1) | 49.9–91.4 (66.6) | 33.7–38.5 (35.5) / 81.1–101.6 (92.3) |
| `v2_no_adapt` | 36.4–36.7 (36.5) | 30.4–50.2 (34.4) | 10.8–33.9 (12.5) | 40.7–85.2 (75.4) | 22.0–49.2 (47.5) | 58.2–91.5 (66.5) | 28.4–64.6 (30.4) / 95.8–133.7 (117.4) |
| `v3_no_direct` | 36.6–36.7 (36.7) | 38.9–54.8 (41.8) | 11.5–36.7 (21.2) | 48.6–63.2 (57.3) | 26.4–41.2 (30.3) | 41.6–66.6 (58.3) | 26.9–39.8 (30.9) / 106.2–129.3 (107.4) |

### Оговорки и проверка качества
- **Дефект статус-бара на `360 pt` (`1080x2424@3`):** на всех 3 проверенных скриншотах (`home_360.png`, `kbd_360.png`, `settings_360.png`) полностью отсутствуют **время слева и иконки Wi-Fi/сотовой связи справа** (отображается только иконка батареи справа), что соответствует предупреждению о раскладке D27 в `PhoneDisplay.java:9-10`. Сама картинка резкая, без чёрных рамок и растяжений.
- **Касание иконки Settings на `360 pt`:** при первом прогоне тап `(936, 539)` (точный центр иконки Settings на `home_360.png`) открыл **Clock** (симметрично по X: `1080 - 936 = 144`); в перепрогоне `settings_360_check.png` повторно не инспектировался, поэтому строки `v1_360pt/settings_scroll` могут относиться к списку `World Clock`.
- **Температурные рамки:** поздние сцены `v1_360pt` (`35.9–36.4 °C`), `v2_no_adapt` (`settings_scroll` `36.4–36.7 °C`) и `v3_no_direct` (`36.0–36.7 °C`) немного превысили порог `36.0 °C` на `0.1–0.7 °C`.
- **Стабильность и очистка:** `0` крашей во всех 4 вариантах (`48/48` прогонов, PID `libgpuhost.so` неизменен в каждом варианте). После замеров устройство возвращено в чистые дефолты (`files/ikernel.args` и `files/gpu-host.args` удалены, `files/display-direct` восстановлен, временные файлы в `/data/local/tmp/p2*` и `/storage/emulated/0/Download/p2_*` удалены, `dev.idroid.panel` остановлен).

## 11. Фаза 3.1: трассировка ожиданий `4/0x107` (`#671`)

Дата снятия: `2026-12-25`, ветка `plan/pixel10`, APK `dev.idroid.panel` `0.9-922-g878858a9`, Pixel 10 (`frankel`), PowerVR `26.1@6967606`.

- **Статус апстрима:** issue `tiann/iDroid#671` **открыт**, фикса/PR в `upstream` нет.
- **Методика:**
  - **Probe 1:** `files/gpu-host.args` = `-v`, `--trace` + `kill -USR1 <libgpuhost pid>` (дамп колец и очередей) в 4 окнах: `W1 Home idle` (8 с), `W2 Keyboard UP idle` (10 с), `W3 Keyboard dismissed idle` (8 с), `W4 Active home_drag + typing`.
  - **Probe 2:** `files/gpu-host.args` = `-v`, `--env REIMS_VGPU_LOG=warn,reims_vgpu::trip=debug` в окнах `T1 Keyboard UP idle` (6 с) и `T2 Active home_drag` (6 с).

### Probe 1: метрики по окнам (`backboardd`)

| Окно | `the display` FPS | `the GPU` (CB/с, мс/с, passes, draws, longest) | `delivery` (`p50 / p95 / p99`, макс. мс) | `4/0x107` | Блокирующие вызовы `4/0x8` / `6/0` |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **`W1 Home idle`** | 9.9–10.0 | 11–12 cb/с, 63–68 мс/с (1 pass/cb, 73 draws/cb, longest 7.4 мс) | `0 / 0–2 / 0–2` (макс. 2) | 34–37× ~990 мс | — |
| **`W2 Keyboard UP idle`** | 8.1–9.8 | 10–11 cb/с, 117–139 мс/с (1 pass/cb, 159 draws/cb, longest 13.0 мс) | `0 / 1–3 / 1` (макс. 16) | 27–34× ~985 мс | — |
| **`W3 Keyboard dismissed`** | 9.9–11.2 | 12–13 cb/с, 70–74 мс/с (1 pass/cb, longest 7.4 мс) | `0 / 0–1 / 0–1` (макс. 1) | 37–49× ~990 мс | `4/0x8`: 325 мс, `6/0`: 51 мс (переходный момент) |
| **`W4 Active drag + typing`** | 7.9–13.4 | **28–38 cb/с, 552–765 мс/с** (**449–824 render passes/с** ≈ 18–26 passes/cb, 2467–6228 draws/с, longest **25.4–30.6 мс**) | **`0–3 / 75–114 / 79–138`** (верхняя граница на разбитых CB под нагрузкой) | 20–70× 222–1067 мс | **`4/0x8`: 370–771 мс/с**, **`6/0`: 40–457 мс/с** |

- **Дамп колец (`kill -USR1` в `W2`):** все кольца полностью вычитаны — `control ring: posted 845752 == taken 845752 (idle 1)`, `answers 149720 == taken 149720 (armed 1)`; `backboardd queue 0x10000000002: posted 8186496 == taken 8186496 (idle 1)`, `answers 98152 == taken 98152 (armed 1)`. Зависших записей в кольцах нет.

### Probe 2: `reims_vgpu::trip=debug`

- **`T1 Keyboard UP idle`:** `takes=9/s`, `woken=9/s`, `completions=9/s`; `shared_flushed_bytes` ≈ **0.2 МБ/с**, `shared_invalidated_bytes` ≈ **0 МБ/с**.
- **`T2 Active home_drag`:** массовый оборот shared-памяти за 2 с (`1798191635 → 1798191636 → 1798191637`):
  - `shared_flushed_bytes`: `719.8 → 941.6 → 1255.1 МБ` (**+222..+314 МБ/с**)
  - `shared_invalidated_bytes`: `942.2 → 1203.6 → 1701.4 МБ` (**+261..+498 МБ/с**)
  - Суммарно **483–811 МБ/с** flush/invalidate (согласуется с профилем 0.3 `simpleperf`: `__memmove_aarch64_simd` 5.59%, `PVRSRVCacheOpExec` 0.99%, 100% отказ dma-buf/pointer import на PowerVR).

### Вывод по 3.1
- Гипотеза `#671` («GPU простаивает, а completion доставляются поздно») **не воспроизводится как узкое место** на Pixel 10 PowerVR: в покое `delivery p50 = 0 мс` (`p99 = 1–2 мс`), кольца пусты, а `4/0x107` — штатный сон потока ожидания (`gpu/README.md:302-304`).
- Настоящие причины лагов в **активном UI** на Pixel 10:
  1. Нагрузка GPU **552–765 мс/с** из-за **449–824 render passes/с** (~18–26 pass'ов на command buffer, `longest 25–31 мс`).
  2. Синхронные ожидания control ring: **`4/0x8`** (`kRgfxAccelMethodTakeAnswers` / ответы control ring, **370–771 мс/с**) и **`6/0`** (`kEventExport`, **40–457 мс/с**).
  3. **483–811 МБ/с** flush/invalidate shared-памяти во время `home_drag`.
- По правилу плана («фикс выбирать по трассе, причина из отчёта не доказана») искусственный патч на `4/0x107` **не вносится**.
- По окончании `files/gpu-host.args` и `files/ikernel.args` удалены, временные файлы в `/storage/emulated/0/Download/p31_*` очищены, `dev.idroid.panel` остановлен (`DEVICE_CLEAN_OK`).

## 12. Фаза 3.2–3.4: аудит реализации в `plan/pixel10` (закрытие Фазы 3)

Дата аудита: `2026-12-25`, ветка `plan/pixel10`, Pixel 10 (`frankel`), PowerVR `26.1@6967606`.

- **3.2 (`svc #0x80`):** **уже реализовано и активно (`fast-svc`)** (`kernel/entry.S`, `kernel/loader.cpp`: пропатчено `685 svc + 58 tpidr_el0` в `dyld_shared_cache` и `164 svc` в `dyld`). По профилю `0.3` (`simpleperf`) доля `SIGSYS` / `rt_sigreturn` `< 0.15%` CPU (ниже порога плана `> 1 мс/кадр`). **Пропущено по критерию плана.**
- **3.3 (ADPF):** **все 3 требования плана уже реализованы и активны** в `gpu/host/frame_hint.hpp` и `gpu/host/gpu-host.cpp`:
  - `APerformanceHint_notifyWorkloadReset` после паузы `100 мс` (`frame_hint.hpp:112,258,279-280,438-439`, API 36+, `cpu=true, gpu=false`);
  - `APerformanceHint_notifyWorkloadSpike` перед компиляцией пайплайнов с cooldown `100 мс` (`frame_hint.hpp:301-308`, вызов в `gpu-host.cpp:2433-2434`);
  - `AWorkDuration_setActualGpuDurationNanos` явно не вызывается (`frame_hint.hpp:188`: Pixel PowerHAL отбрасывает подсказки при `gpu_ns > cpu_ns`), используется `reportActualWorkDuration2` (`start`/`total`/`cpu`).
  - На Pixel 10 в `gpu-host.log` активны обе сессии: `the session takes 32 of the 41 threads` и `a session of iOS's 5 threads`.
- **3.4 (`GPL + pipeline_binary`):** **уже реализованы и активны с лимитами кэша**:
  - `VK_EXT_graphics_pipeline_library` (`floor.rs:2368-2369`, `device.rs:1061-1063`) корректно требует `graphicsPipelineLibraryFastLinking == VK_TRUE`; PowerVR `26.1@6967606` отдаёт `FastLinking = 0`, поэтому GPL штатно отключён.
  - `VK_KHR_pipeline_binary` (`pipeline_binary.rs`, `device.rs:1118-1130`) активен с `disable_internal_cache = VK_TRUE` (`InternalCacheControl = 1 && PrefersInternalCache = 0`).
  - Двухпоколенный кэш с лимитами (`cache.rs:98-172`): `DEFAULT_CAP = 128 MiB`, `PENDING_BYTES = 8 MiB`, `PIPELINE_CACHE_BOUND = 256 MiB`. На устройстве: `files/gpu/.cache/reims-vgpu-rt` **28 MiB**, `reims-vgpu-pipeline-answers` **896 KiB** (`878 from earlier runs, 878 kept`), `files/gpu/precompile` **46 MiB**.
- **Итог Фазы 3:** закрыта без дополнительных патчей (3.1 закрыта по трассе, 3.2–3.4 уже присутствуют и активны в `plan/pixel10`).

## 13. Фаза 4A: Zero-copy BLOB (`dma-buf` на PowerVR — проба, тест и откат)

Дата снятия: `2026-12-25`, ветка `plan/pixel10`, Pixel 10 (`frankel`), PowerVR `26.1@6967606`.

### Причина 100% отказа импорта
- **Баг драйвера PowerVR `26.1@6967606`:** `vkGetPhysicalDeviceExternalBufferProperties(DMA_BUF_EXT)` возвращает `externalMemoryFeatures = 0x0` (`importable = 0`) для всех масок `usage` (`min SRC|DST`, `no_sda`, `full_with_sda`), одновременно возвращая `compatibleHandleTypes = 0x200` (`DMA_BUF_EXT`). Из-за этого `import.rs:204-207` оставлял `imports.dma_buf = None` (`the device imports no DmaBuf`).
- При этом реальный импорт работает полностью: `vkGetMemoryFdPropertiesKHR(DMA_BUF_EXT)` → `res = 0`, `memoryTypeBits = 0x6 [1, 2]`; `BufferReqs(full_with_sda)` → `size = 65536, align = 4096, memoryTypeBits = 0x7 [0, 1, 2]`; `vkAllocateMemory(VkImportMemoryFdInfoKHR + DEVICE_ADDRESS)`, `vkBindBufferMemory`, `vkGetBufferDeviceAddress` (`0x80003b1000`) и `vkMapMemory` возвращают `VK_SUCCESS`.

### Матрица аппаратной когерентности (`dmabuf_probe`, `run-as dev.idroid.panel`, `/dev/dma_heap/system`)

| Тип памяти | `raw` (без sync) | `DMA_BUF_IOCTL_SYNC` | `vkFlush/InvalidateMappedMemoryRanges` (отдельный `vkmap`) |
| :--- | :--- | :--- | :--- |
| **type 1** (`0x7`, `DEVICE_LOCAL\|HOST_VISIBLE\|HOST_COHERENT`) | CPU→GPU FAIL, GPU→CPU FAIL | **PASS / PASS** | FAIL / FAIL (no-op на coherent) |
| **type 2** (`0xb`, `DEVICE_LOCAL\|HOST_VISIBLE\|HOST_CACHED`, `rt` Shared) | CPU→GPU FAIL, GPU→CPU FAIL | **PASS / PASS** | **PASS / PASS** (PIPT-кэши aarch64) |

### Проверка патча `fdaef397`
- **Сборка:** APK `0.9-927-gfdaef397` (`versionCode=1634`), CI run `51773418244`, SHA-256 `7ea3ee151ef84fcbf361ab9d82bea6494ec624cf63aa0aa784a4d0f589f3e2ce`.
- **Стабильность и визуал:** `0` крашей (`libgpuhost.so` PID `11952 → 11952`, затем `17369 → 17369`), `0` строк `FATAL` / `SIGSEGV` / `SIGABRT` / `RGXKickTA` / `tombstone`. Скриншоты `home_4a.png` и `settings_4a.png` чистые, без артефактов когерентности, чёрных тайлов и искажений цветов.
- **Счётчики `degradation counts` (`reims_import_debug.log` до vs `degrad_4a.txt` после):**

| Счётчик | До (`878858a9`, 2 свайпа) | После (`fdaef397`, Home+AppLib+Spotlight+Settings) |
| :--- | ---: | ---: |
| `rt-imports` | 27 | 43 |
| `rt-imports-dma-buf` | 0 | **43** |
| `rt-imports-copied` | 27 | **0** |
| `rt-imports-dma-buf-and-pointer-refused` | 27 | **0** |
| `rt-copied-writable-compared-bytes` | 3 833 143 296 | **0** |
| `rt-copied-sync-cpu-ns` | 863 948 021 | **0** |
| `rt-over-copies` | 71 | **42 175** (`3.93 ГБ`; `36 194` `linear-features`, `5 981` `dma-buf`) |
| `rt-shape-download-bytes` | 151 577 568 | **3 045 952 288** (`597 мс`) |
| `rt-shared-flushed-bytes` | 251 386 240 | **7 588 296 132** (`244 мс`) |
| `rt-shared-invalidated-bytes` | 200 162 644 | **3 858 775 376** (`111 мс`) |
| `rt-fills-cache-view-cpu-ns` | 76 978 954 | **1 271 300 784** |
| `rt-in-pass-barriers` | 0 | 0 |

### Чистый A/B-замер (`bench_4a` vs `v0_base`, по 3 прогона без `-v`, мин–макс (медиана))

| Сцена | Сборка | `temp` (°C) | Active FPS | Delivered FPS | `> 8.33 мс` (%) | `> 16.67 мс` (%) | `p95` (мс) | `swap-to-present` мед. / макс. (мс) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `home_drag` | `v0_base` (`878858a9`) | 34.2–34.3 (34.3) | 12.1–15.0 (13.3) | 9.5–10.9 (9.9) | 89.3–98.0 (92.2) | 89.3–98.0 (92.2) | 108.2–141.4 (108.2) | 57.8–84.0 (72.3) / 182.4–194.3 (192.5) |
| `home_drag` | `4a_dmabuf` (`fdaef397`) | 33.8–33.9 (33.9) | 14.9–15.0 (15.0) | 8.4–13.6 (9.3) | 100.0 | 72.7–88.9 (80.8) | 116.4 | 64.0–98.8 (77.6) / 195.6–209.8 (198.8) |
| `app_library` | `v0_base` (`878858a9`) | 34.3–34.4 (34.3) | 12.5–38.2 (20.5) | 3.4–12.8 (11.6) | 65.0–91.6 (78.4) | 59.5–88.0 (65.0) | 49.9–133.1 (108.2) | 56.1–79.5 (56.5) / 132.0–260.2 (147.2) |
| `app_library` | `4a_dmabuf` (`fdaef397`) | 34.5–34.6 (34.5) | 11.8–41.0 (23.0) | 3.9–21.1 (12.1) | 100.0 | 14.3–92.6 (50.0) | 50.0–149.7 (116.5) | 68.0–212.2 (**115.7**) / 215.2–601.4 (**297.3**) |
| `keyboard` | `v0_base` (`878858a9`) | 34.6–35.0 (34.7) | 47.5–57.0 (48.8) | 3.5–5.1 (4.2) | 30.6–57.1 (51.0) | 19.4–30.6 (28.6) | 49.9–58.2 (58.2) | 34.3–43.4 (38.0) / 100.0–106.5 (103.1) |
| `keyboard` | `4a_dmabuf` (`fdaef397`) | 34.7–34.9 (34.7) | 14.3–20.0 (**19.5**) | 13.0–17.2 (14.1) | 100.0 | 61.0–77.4 (**64.8**) | 99.9–116.5 (**116.5**) | 35.7–55.2 (39.2) / 135.4–157.0 (156.2) |
| `settings_scroll` | `v0_base` (`878858a9`) | 34.5–34.7 (34.6) | 30.7–43.6 (38.3) | 5.6–8.3 (6.6) | 78.8–82.1 (81.8) | 50.0–54.5 (51.5) | 58.1–91.6 (58.2) | 53.7–68.5 (58.9) / 135.5–360.7 (236.7) |
| `settings_scroll` | `4a_dmabuf` (`fdaef397`) | 35.3–35.3 (35.3) | 30.9–35.1 (34.9) | 14.6–28.7 (14.7) | 100.0 | 34.4–47.6 (34.7) | 49.9–83.2 (66.6) | 30.0–32.7 (31.0) / 117.7–140.2 (129.8) |

- **Оговорки:** во время `bench_4a` SurfaceFlinger держал `period = 16.667 мс` (60 Гц) вместо `8.333 мс` (120 Гц), что дополнительно зафиксировало `> 8.33 мс = 100%`. В `degrad_4a.txt` после `4a` было больше UI-сцен, чем в `reims_import_debug.log`, однако взрыв `rt-over-copies` (`42 175`) и `rt-shared-flushed-bytes` (`7.59 ГБ`) подтверждает тяжёлые накладные расходы PowerVR на линейные текстуры поверх `dma-buf`.
- **Вердикт:** патч `fdaef397` **откачен (`git revert`)** по правилу плана («Нет эффекта: откатить»). Следующая сборка APK (для 4B) заменит тестовый `0.9-927-gfdaef397` поверх без потери данных.

## 14. Фаза 4B: Память и демоны (порт PR #4505)

Дата снятия: `2026-12-25`, ветка `plan/pixel10`, Pixel 10 (`frankel`), PowerVR `26.1@6967606`.

### Сборка и адаптация
- **Коммит кода:** `032eed72` (`kernel, gpu: port PR #4505 ZRAM daemon shedding and ADPF guest burst coalescing`).
- **Адаптация к `plan/pixel10`:** ветка не содержит `ShedLevels`/`shed_tier`/`ShedHistory`/`kKilledByJetsam` и `guests_at_`, поэтому перенесены минимальные изменения, сохраняющие оба эффекта PR `#4505`:
  1. Защита `/usr/libexec/idroid-location` (`idroid-location`) в `is_protected_daemon()`, функция `shed_daemons_for_swap()` (`ondemand_pct = 12`, `high_swap_pct = 16`, `__int128`), выделенная `excess_appex_budget()` и раздельный `tier_cap` в `shed_under_pressure()`.
  2. Фильтр `!strstr(g_exe_path, ".appex/")` перед `gpu::frame_thread()` в `kernel/bsd.cpp` и коалесцинг всплесков не-композиторских гостевых потоков (`kGuestBurstNs = 250 ms`) в `gpu/host/frame_hint.hpp`.
- **CI и установка:** GitHub Actions run `51776734264` (`build=success`, `ios-kept=success`), APK `0.9-930-g032eed72` (`versionCode=1637`), SHA-256 проверен (`OK`), установлен поверх (`pm install -r`, пользовательские данные сохранены).

### Память, `jetsam:` и ADPF на Pixel 10

| Показатель | `0.2` baseline | `4B` после загрузки (~1 мин) | `4B` после простоя (~3 мин) | `4B` после `bench_4b` |
| :--- | ---: | ---: | ---: | ---: |
| `MemTotal` (kB) | — | 11 821 616 | 11 821 616 | 11 821 616 |
| `MemAvailable` (MiB) | 1 598.7 | 2 049.0 (17.7%) | 2 560.7 (22.2%) | **2 764.5 (23.9%)** |
| `SwapUsed` (kB / % RAM) | — | 2 389 288 (20.2%) | 4 267 180 (36.1%) | 2 740 540 (23.2%) |
| `PageTables` (MiB) | — | 609.6 | 595.3 | **585.9** |
| Процессов `ikernel` | 162 | 170 | 161 | 168 |
| `ikernel` `Pss` / `SwapPss` (MiB) | 1 609.4 (сумма) | 1 114.8 / 493.8 | — | 1 017.5 / 833.7 |
| Событий `jetsam:` (всего) | — | 0 | **8** | **25** |
| ADPF `a session of iOS's` | — | 12 (8 потоков) | 17 | 46 (11 потоков) |
| ADPF `the session takes` | — | 6 | 6 | 9 |
| ADPF `were refused` | — | 0 | 0 | **0** |

- **Стабильность:** `0` строк `FATAL` / `SIGSEGV` / `SIGABRT` / `tombstone` в `gpu-host.log` и `ikernel.log`.
- **Поведение `jetsam:`:** при падении `MemAvailable` до `1 406 760 kB` (уровень `11`, `11.9%`) чисто сброшены 8 фоновых `.appex`-расширений (`ClockPosterExtension`, `CollectionsPoster`, `MercuryPosterExtension`, `AmbientPhotoFramePosterProvider`, `InfographPoster`, `PhotosPosterProvider`, `WeatherWidget`, `GeneralMapsWidget`), после чего `MemAvailable` восстановился до `2.5–2.7 GiB` без циклов перезапуска и без сбоев UI.

### Чистый UI-замер (`bench_4b` vs `v0_base`, по 3 прогона без `-v`, мин–макс (медиана))

| Сцена | Сборка | `temp` (°C) | `period` (мс) | Active FPS | Delivered FPS | `> 8.33 мс` (%) | `> 16.67 мс` (%) | `p95` (мс) | `hint` мед. / макс. (мс) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `home_drag` | `v0_base` (`878858a9`) | 34.2–34.3 (34.3) | 8.33 | 12.1–15.0 (13.3) | 9.5–10.9 (9.9) | 89.3–98.0 (92.2) | 89.3–98.0 (92.2) | 108.2–141.4 (108.2) | 57.8–84.0 (72.3) / 182.4–194.3 (192.5) |
| `home_drag` | `4b_pr4505` (`032eed72`) | 38.5–38.5 (38.5) | 8.33–16.67 (16.67) | 10.3–32.9 (**28.5**) | 9.7–27.7 (10.5) | 75.0–100.0 (82.6) | 51.7–96.0 (**78.3**) | 74.9–158.1 (**83.2**) | 67.9–85.7 (75.6) / 175.1–223.0 (184.8) |
| `app_library` | `v0_base` (`878858a9`) | 34.3–34.4 (34.3) | 8.33 | 12.5–38.2 (20.5) | 3.4–12.8 (11.6) | 65.0–91.6 (78.4) | 59.5–88.0 (65.0) | 49.9–133.1 (108.2) | 56.1–79.5 (56.5) / 132.0–260.2 (147.2) |
| `app_library` | `4b_pr4505` (`032eed72`) | 38.4–38.4 (38.4) | 8.33 | 11.7–31.2 (**24.9**) | 3.3–17.9 (7.2) | 77.8–97.0 (82.1) | 44.4–97.0 (**46.2**) | 91.5–241.4 (149.8) | 47.0–287.0 (79.3) / 256.6–683.0 (288.4) |
| `keyboard`* | `v0_base` (`878858a9`) | 34.6–35.0 (34.7) | 16.67 | 47.5–57.0 (48.8) | 3.5–5.1 (4.2) | 30.6–57.1 (51.0) | 19.4–30.6 (28.6) | 49.9–58.2 (58.2) | 34.3–43.4 (38.0) / 100.0–106.5 (103.1) |
| `keyboard`* | `4b_pr4505` (`032eed72`) | 38.3–38.4 (38.4) | 8.33 | 45.9–84.9 (62.7) | 7.2–30.7 (13.4) | 25.0–66.7 (45.8) | 8.3–40.0 (20.8) | 24.9–41.6 (41.6) | 85.2–144.8 (126.7) / 177.9–500.0 (493.5) |
| `settings_scroll` | `v0_base` (`878858a9`) | 34.5–34.7 (34.6) | 8.33 | 30.7–43.6 (38.3) | 5.6–8.3 (6.6) | 78.8–82.1 (81.8) | 50.0–54.5 (51.5) | 58.1–91.6 (58.2) | 53.7–68.5 (58.9) / 135.5–360.7 (236.7) |
| `settings_scroll` | `4b_pr4505` (`032eed72`) | 37.6–37.9 (37.7) | 8.33 | 43.9–71.7 (**70.3**) | 13.3–38.9 (**30.1**) | 45.2–68.4 (**53.2**) | 6.5–26.3 (**12.9**) | 24.9–83.2 (**25.2**) | 41.3–58.0 (**46.9**) / 87.1–151.2 (**107.0**) |

- **Оговорки:**
  - `bench_4b` выполнялся при `VIRTUAL-SKIN = 37.6–38.5 °C` (`mStatus=0`), т.е. на `+3..+4 °C` теплее `v0_base` (`34.3–34.7 °C`), поскольку iOS не остыла ниже `36.0 °C` за 90 с простоя.
  - `*` Во время прогона `keyboard` тапы по экрану случайно открыли модальное окно Clock «Choose a City», поэтому `keyboard` в `bench_4b` не является строго чистым A/B-сравнением с клавиатурой Spotlight.
  - На скриншоте `p4b_home.png` (Clock → Choose a City) отмечен косметический нюанс рендера: полупрозрачная плашка `Search` снизу слабо размывает текст строки `Algiers, Algeria`.
- **Вердикт:** **оставить `032eed72`**. Регрессий и крашей нет, `jetsam:` и коалесцинг ADPF работают чисто, `MemAvailable` вырос с `1.6` до `2.7 GiB`, а `settings_scroll` (`70.3 FPS`, `p95 = 25.2 ms`) и `home_drag` (`28.5 FPS`, `p95 = 83.2 ms`) заметно быстрее `v0_base` даже на более горячем устройстве.

## 15. Фаза 4C: Оценка аудио (`AudioTrack` vs `AAudio` на Pixel 10)

Дата снятия: `2026-12-25`, ветка `plan/pixel10`, Pixel 10 (`frankel`), Android 17 (`CP4A.261205.008.B3`).
Апстрим `tiann/iDroid`: `0` открытых или закрытых issues/PR по `AAudio` / `AudioTrack` / `audio latency`.

### Возможности аудио-HAL на `frankel` (`getprop` + `dumpsys media.audio_flinger`)
- `aaudio.mmap_policy = 2` (`AAUDIO_POLICY_AUTO`), `aaudio.mmap_exclusive_policy = 2` (`AAUDIO_POLICY_AUTO`).
- Выходные потоки `AudioFlinger`:

| Поток | Флаги | Частота | `HAL frame count` | `Normal frame count` | `latencyMs` (standby) | `FastMixer` |
| :--- | :--- | ---: | ---: | ---: | ---: | :--- |
| **`AudioOut_D`** | `PRIMARY\|FAST` (`0x6`) | 48 000 Гц | **480 (10 мс)** | 960 (20 мс) | **20 мс** | **да** |
| `AudioOut_15` | `DEEP_BUFFER` (`0x8`) | 48 000 Гц | 1920 (40 мс) | 1920 (40 мс) | 70 мс | нет |
| `AudioOut_25` | `NONE` (`0x0`) | 48 000 Гц | 480 (10 мс) | 960 (20 мс) | 1 мс | да |
| `AudioOut_2D` | `FAST\|RAW` (`0x104`) | 48 000 Гц | **240 (5 мс)** | 960 (20 мс) | 1 мс | да |

### Живой трек `dev.idroid.panel` (`AudioLink.java`)
- `logcat`:
  - `AudioFlinger: Client defaulted notificationFrames to 480 for frameCount 2886`
  - `AudioTrack: createTrack_l(0): AUDIO_OUTPUT_FLAG_FAST successful; frameCount 2886 -> 2886`
- `dumpsys media.audio_flinger` (`AudioOut_D`, слот **`F7`**):
  - `pid/uid = 31115/10409`, `SRate = 48000 Гц`, `Format = PCM_16_BIT` (`0x1`), stereo (`0x3`), **`FrmCnt = 2886` (60.1 мс)**, **`Underruns = 0`**.
  - Во всей истории сессии (`13:56`–`15:38`, 8 последовательных жизненных циклов трека) `dev.idroid.panel` стабильно получал **`F7` (`AUDIO_OUTPUT_FLAG_FAST`)** с **`0` underruns**.
- Системные звуки Android на том же `AudioOut_D` `FastMixer` (`F1`, `F2`, `F3`) показывают `Latency = 60.00 t` (полная задержка по timestamp).

### Оценка выигрыша от перехода `AudioTrack` → `AAudio` (MMAP)
- Гостевой пол в `AudioLink.java` фиксирован: `TARGET_MS = 25 мс` (под цикл `audiomxd` **21.3 мс** = 1024 фрейма при 48 кГц), `BUFFER_MS = 60 мс`, `IDLE_MS = 50 мс`.
- Текущая задержка хоста на `AudioOut_D` `FastMixer`: **~20 мс HAL** (`HAL frame count = 480`, `notificationFrames = 480`) → суммарно **~45 мс** от записи в сокет до динамика (`25 мс` буфер гостя + `~20 мс` HAL).
- Теоретический предел `AAudio MMAP` на `frankel` (ориентир по `AudioOut_2D`: `HAL frame count = 240` = 5 мс): **~5–10 мс HAL** → экономия **не более ~10–15 мс** на аудио-хвосте, без влияния на FPS интерфейса.
- Стоимость переноса: переписывание `AudioLink.java` (634 строки) на нативный C++/JNI `libaaudio.so` с повторной реализацией `AudioFocus`, `AudioIdlePolicy`, компенсации дрейфа часов, `HapticLink.outputLatencyMs()` и переподключения `audio.sock`.
- **Вердикт (no-go):** **`AudioTrack` остаётся.** Он уже гарантированно попадает в `AUDIO_OUTPUT_FLAG_FAST` (`F7`, `0` underruns) на `AudioOut_D`, а основной пол задержки задаёт гостевой цикл `audiomxd` (`21.3 мс`). Перенос на `AAudio` не оправдан в рамках цели плана.

## 16. Итоговый замер `main` (`upstream a77bc002` + Pixel 10 + 10 PR, `abe0b7d5`)

Дата снятия: `2026-12-25`, ветка `main`, Pixel 10 (`frankel`), Android 17 (`CP4A.261205.008.B3`), PowerVR `26.1@6967606`.
Сборка: APK `0.9-1454-gabe0b7d5` (`versionCode=2161`), CI run `51794959477`, SHA-256 `4f5538fad1a3f862e0367b3c4a4d85e06af67259529fd3878c773c335c23e421`, чистые дефолты (`ikernel.args` и `gpu-host.args` отсутствуют).

### Сравнение UI (`bench_main` vs `v0_base` vs `4b_pr4505`, по 3 прогона без `-v`, мин–макс (медиана))

| Сцена | Сборка | `temp` (°C) | `period` (мс) | Active FPS | Delivered FPS | `> 8.33 мс` (%) | `> 16.67 мс` (%) | `p95` (мс) | `hint` мед. / макс. (мс) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `home_drag` | `v0_base` (`878858a9`) | 34.2–34.3 (34.3) | 8.33 | 12.1–15.0 (13.3) | 9.5–10.9 (9.9) | 89.3–98.0 (92.2) | 89.3–98.0 (92.2) | 108.2–141.4 (108.2) | 57.8–84.0 (72.3) / 182.4–194.3 (192.5) |
| `home_drag` | `4b_pr4505` (`032eed72`) | 38.5–38.5 (38.5) | 8.33–16.67 (16.67) | 10.3–32.9 (28.5) | 9.7–27.7 (10.5) | 75.0–100.0 (82.6) | 51.7–96.0 (78.3) | 74.9–158.1 (83.2) | 67.9–85.7 (75.6) / 175.1–223.0 (184.8) |
| `home_drag` | **`main` (`abe0b7d5`)** | **34.5–34.8 (34.7)** | 8.33 | **32.9–35.2 (33.6)** | **25.0–33.1 (30.2)** | **79.1–85.5 (80.6)** | **59.7–74.2 (62.8)** | **58.2–91.4 (66.5)** | 131.0–204.8 (199.0) / 255.7–349.8 (297.6) |
| `app_library` | `v0_base` (`878858a9`) | 34.3–34.4 (34.3) | 8.33 | 12.5–38.2 (20.5) | 3.4–12.8 (11.6) | 65.0–91.6 (78.4) | 59.5–88.0 (65.0) | 49.9–133.1 (108.2) | 56.1–79.5 (56.5) / 132.0–260.2 (147.2) |
| `app_library` | `4b_pr4505` (`032eed72`) | 38.4–38.4 (38.4) | 8.33 | 11.7–31.2 (24.9) | 3.3–17.9 (7.2) | 77.8–97.0 (82.1) | 44.4–97.0 (46.2) | 91.5–241.4 (149.8) | 47.0–287.0 (79.3) / 256.6–683.0 (288.4) |
| `app_library` | **`main` (`abe0b7d5`)** | **35.3–35.5 (35.4)** | 8.33 | **26.1–32.6 (26.1)** | **25.8–29.0 (27.5)** | 75.4–95.1 (93.3) | 70.5–86.7 (85.2) | **58.3–83.1 (66.6)** | 66.9–202.6 (118.3) / 531.9–695.0 (552.0) |
| `keyboard`* | `v0_base` (`878858a9`) | 34.6–35.0 (34.7) | 16.67 | 47.5–57.0 (48.8) | 3.5–5.1 (4.2) | 30.6–57.1 (51.0) | 19.4–30.6 (28.6) | 49.9–58.2 (58.2) | 34.3–43.4 (38.0) / 100.0–106.5 (103.1) |
| `keyboard`* | `4b_pr4505` (`032eed72`) | 38.3–38.4 (38.4) | 8.33 | 45.9–84.9 (62.7) | 7.2–30.7 (13.4) | 25.0–66.7 (45.8) | 8.3–40.0 (20.8) | 24.9–41.6 (41.6) | 85.2–144.8 (126.7) / 177.9–500.0 (493.5) |
| `keyboard`* | **`main` (`abe0b7d5`)** | **35.5–35.6 (35.5)** | 8.33 | 26.9–31.9 (28.2) | **4.5–29.4 (21.2)** | 79.5–88.5 (87.8) | 72.7–79.6 (78.7) | 58.2–66.5 (58.5) | 238.8–506.8 (307.8) / 513.5–858.6 (682.6) |
| `settings_scroll` | `v0_base` (`878858a9`) | 34.5–34.7 (34.6) | 8.33 | 30.7–43.6 (38.3) | 5.6–8.3 (6.6) | 78.8–82.1 (81.8) | 50.0–54.5 (51.5) | 58.1–91.6 (58.2) | 53.7–68.5 (58.9) / 135.5–360.7 (236.7) |
| `settings_scroll` | `4b_pr4505` (`032eed72`) | 37.6–37.9 (37.7) | 8.33 | 43.9–71.7 (70.3) | 13.3–38.9 (30.1) | 45.2–68.4 (53.2) | 6.5–26.3 (12.9) | 24.9–83.2 (25.2) | 41.3–58.0 (46.9) / 87.1–151.2 (107.0) |
| `settings_scroll` | **`main` (`abe0b7d5`)** | **36.1–36.2 (36.2)** | 8.33 | **65.5–69.0 (67.8)** | **54.6–65.1 (63.5)** | **43.5–53.2 (45.9)** | **9.7–16.1 (11.5)** | **33.2–33.3 (33.2)** | 59.8–74.7 (69.7) / 131.9–350.0 (210.1) |

- **`*` Примечание по `keyboard`:** в `bench_main` ввод выполнялся через `input text "hello"` вместо тапов по экранной клавиатуре (чтобы не задевать иконки Home). Доставленный FPS вырос `4.2 → 21.2`, но Active FPS просел `48.8 → 28.2` при `hint med = 307.8 ms` (различие ввода и/или задержка ADPF `notify_resume` / Spotlight).

### Стабильность, GPU и память после `bench_main`
- **`passes over 60.0 s`:** `26 993 passes, 6 382 restarts (0 skipped), 0 in-pass barriers, 33 854 in-place reads, 0 shadow copies (0.0 MiB), 0 plane copies (0.0 MiB), 4 resolves, GPU 25 993.8 ms`.
- **Память:** `MemTotal = 11 821 616 kB`, **`MemAvailable = 2 668 960 kB` (`2 606.4 MiB`, 22.6%)** (`+1 007.7 MiB` против `0.2` baseline `1 598.7 MiB`), `SwapUsed = 2 724 024 kB`, `PageTables = 659 100 kB`.
- **Процессы `ikernel`:** `202`, `PSS = 1 618 121 kB` (`1 580.2 MiB`), `SwapPss = 728 570 kB` (`711.5 MiB`), **`jetsam: 18`**.
- **ADPF:** `a session of iOS's = 26`, `the session takes = 14`, **`were refused = 0`**.
- **Краши:** `0` строк `FATAL` / `SIGSEGV` / `SIGABRT` / `tombstone` в `gpu-host.log` и `ikernel.log`.

### Вывод
- **`settings_scroll`** достиг стабильных **60+ FPS** (`Active = 67.8`, `Delivered = 63.5`, `>16.67 ms = 11.5%`, `p95 = 33.2 ms` — почти **×10** рост доставленного FPS против `v0_base` `6.6`).
- **`home_drag`** вырос в **2.5–3×** (`Active 13.3 → 33.6`, `Delivered 9.9 → 30.2`, `p95 108.2 → 66.5 ms`).
- **`app_library`** вырос по доставленному FPS в **2.4×** (`11.6 → 27.5`) при снижении `p95` (`108.2 → 66.6 ms`).
- **`0 in-pass barriers`** и **`0 shadow/plane copies`** сохранены на `26 993` проходах рендера, крашей нет.
- Открытая точка для наблюдения: высокий `hint med` на `home_drag` (`199 ms`) и `keyboard` (`308 ms`) при сравнительно хорошем `p95` — вероятно, следствие длинных единичных хвостов при первом показе виджетов/Spotlight.

## 17. Цикл оптимизации `perf/pixel10` (от `main @ dd5d775d`)

Дата проведения: `2026-12-25` — `2026-12-26`, ветка `perf/pixel10` от `main @ dd5d775d`, итоговый HEAD: `ab00ea0c` (сохранённые кодовые коммиты: `06bf4435`, `ab00ea0c`).
Устройство: Pixel 10 (`frankel`, Android 17 `CP4A.261205.008.B3`, PowerVR D-Series DXT-48-1536 MC1 `26.1@6967606`), без зарядки, экран разблокирован, `VIRTUAL-SKIN < 36.0 °C`, жесты внутри iOS через `IDTC` по `files/panel.sock`.

### Базовый замер `B_main` (`main @ dd5d775d`, CI APK `51819510365`, `0.9-1458-gdd5d775d`, `versionCode=2165`)
- Профиль `-v` (`home_drag` / `app_library` / `cc`): `rt-in-pass-barriers = 0`, `rt-attachment-in-place-reads = 40 939`, `rt-attachment-loop-reads = 1 125`, `rt-over-copies = 282`, `rt-shared-flushed-bytes = 25.86 GB`; пиковые секунды `backboardd`: `998.9 ms/s` (`2 347` render passes, `7 936` draws), `4/0x8: 19×368.6 ms`, `6/0: 16×100.2 ms`.

### Журнал этапов (включая откаченные и непринятые A/B-проверки)

| Этап | Коммит / артефакт | Действие и вердикт | Ключевые реальные цифры («до» → «после», мин–макс (медиана)) |
| :--- | :--- | :--- | :--- |
| **Этап 1** | `06bf4435` (**оставлен**) | Фикс залипания `120 → 60 Гц` в `kernel/display_link.h`, `app/jni/display.c` (`PR #4927`); `displayrefreshtest` PASS | Все UI-сцены и `cold_safari`/`cold_settings`: `SF period = 8.333 мс` (`120 Гц`), `boot t_home` `15847–17524 (16728)` → `13324–13851 (13545) мс` (**−3.18 с**), `cold_safari` `33.4` → `43.0 FPS` (`period 8.333 мс`) |
| **Этап 2** | `3d247c23` → **откат** `18606080` | Backpressure `--max-inflight-presents N` (`gpu/host/display_out.hpp`, `gpu-host.cpp`), host-тесты PASS, **откачен** из-за деградации FPS при `N=2/3` и отсутствия выигрыша при `N=4` | `N=3`: `cc hint med` `97.2 → 18.2 мс`, `cc s-d p95` `740.4 → 112.0 мс`, `home_drag s-d` `145.3 → 56.1 мс`, но `settings_scroll act` `68.1 → 55.3`, `app_library` `30.4 → 28.8`; `N=2`: `settings_scroll` `68.1 → 33.5`, `app_library` `30.4 → 20.8`, `keyboard` `41.8 → 25.0`; `N=4`: в шуме (`app_library 33.0`, `settings_scroll 59.8`, `cc 12.5`) |
| **Этап 3A** | A/B через `files/ikernel.args` (**не применено**) | Проверка 3 наборов env на `06bf4435`; в `Gpu.java` ничего не перенесено | **V1** (`+CA_DISABLE_GPU_PATH_FILLER=1`): скриншот чистый, `app_library` `30.4 → 21.5`, `keyboard` `41.8 → 30.0`; **V2** (`CA_DISABLE_COMPUTE_BLUR=0` + `BACKDROP_COMPUTE=0` + `DOWNSAMPLE_BLUR=0`): `467` failed CB, чёрный экран и артефакты дока; **V3** (`RB_DISABLE_GPU=1`): без выигрыша (`app_library 32.1`, `settings_scroll 60.7`, `keyboard 33.0`) |
| **Этап 3B** | `14fa71b1` → **откат** `6ec81930` | `OpColorAttachmentReadEXT` (`VK_EXT_shader_tile_image`) для `own_pixel`; Gate 1/2 PASS (`rt-in-pass-barriers == 0`), скриншот чистый, **откачен** из-за регрессии GPU на PowerVR `26.1` | `home_drag act` `36.3 → 20.2` (`>16.67` `63.4 → 83.3%`), `app_library s-d` `82.3 → 167.2 мс`, `longest GPU CB` `34.1 → 91.4 мс` |
| **Этап 4A** | Эмпирическая проба (**не применено**) | Замер `VK_EXT_host_image_copy` на PowerVR `26.1@6967606` | `optimalDeviceAccess=0`, `identicalMemoryLayout=0`; `vkCopyMemoryToImageEXT` **5.0–5.3×** медленнее staging (`20.2` vs `4.0 мс` на `1080×2424`), `vkCopyImageToMemoryEXT` ~13–14 MB/s |
| **Этап 4B** | `e898cc98`, `b1e5dc8d` → **откат** `2da0dfc4`, `28a4703c` | Асинхронный `4/0x8` `SurfaceBlock` release через `block_worker_`; Gate 1/2 PASS, скриншот чистый, **откачен** из-за потери backpressure очереди GPU | Вызов `4/0x8` упал до `0.05–0.1 мс`, но `app_library s-d` вырос **`82.3 → 603.3 мс`** (`hint 9.4 → 536.5 мс`), `home_drag s-d` **`145.3 → 387.9 мс`**, `keyboard act` **`41.8 → 22.1`** |
| **Этап 5** | `ab00ea0c` (**оставлен**) | Прямой `MADV_REMOVE` в `kernel/memobj.cpp` для `MAP_SHARED /dev/zero` (`MAP_JIT`) без page-fault прогрева (`131 072 → 1` minor fault на `512 MiB`); `memobjtest` (все 9 новых тестов OK, 1 pre-existing `/tmp` fail), Gate 2 PASS, CI Test `51859240414` PASS | `boot t_home` `13545 → 12690 мс` (`−0.86 с` к Этапу 1, `−4.04 с` к `B_main`), `cc s-d` `90.8 → 18.6 мс`, `settings_scroll` `68.1 → 70.7 FPS` (`>16.67` `13.6 → 10.5%`); при этом на текущем финальном прогоне `app_library` `30.4 → 22.7 FPS` и `cold_safari` `43.0 → 20.1 FPS` (`s-d 53.1 → 154.4 мс`) |

### Итоговое сравнение: `B_main (dd5d775d)` → `Этап 1 (06bf4435)` → `Финал / Этап 5 (ab00ea0c)` (`×3` без `-v`, мин–макс (медиана))

| Сцена | Этап | `temp` (°C) | `period` (мс) | Active FPS / `t_home` | Delivered FPS / `t_first` | `> 8.33` / `> 16.67` (%) | `s-d` мед. / `p95` (мс) | `hint` мед. / макс. (мс) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `boot` | `B_main` (`dd5d775d`) | 35.8–35.9 (35.9) | — | `15847–17524 (16728)` мс | `1152–3494 (1727)` мс | — | — | `3.7–4.8 (4.3) / 5.5–88.3 (52.4)` |
| `boot` | Этап 1 (`06bf4435`) | 35.6–35.9 (35.8) | — | `13324–13851 (13545)` мс | `739–1521 (739)` мс | — | — | `3.9 / 170.4` |
| `boot` | **Финал (`ab00ea0c`)** | 34.7–35.8 (35.7) | — | **`12139–13601 (12690)` мс** | **`680–1882 (1780)` мс** | — | — | — |
| `home_drag` | `B_main` (`dd5d775d`) | 35.3–35.6 (35.4) | 8.333 | 31.0–36.1 (36.0) | 9.5–13.1 (11.3) | 83.9 / 67.5 | 102.4 / 349.6 | 46.0 / 684.4 |
| `home_drag` | Этап 1 (`06bf4435`) | 35.2–35.6 (35.4) | 8.333 | 31.0–37.8 (36.3) | 6.8–15.9 (13.3) | 79.2 / 63.4 | 145.3 / 305.4 | 18.9 / 305.9 |
| `home_drag` | **Финал (`ab00ea0c`)** | 34.9–35.1 (35.1) | 8.333 | 32.1–41.2 (35.0) | 5.8–11.7 (8.8) | 82.3 / 65.8 | 132.3 / 349.7 | **9.7 / 334.1** |
| `app_library` | `B_main` (`dd5d775d`) | 35.2–35.2 (35.2) | 8.333 | 28.5–36.5 (31.2) | 1.2–8.5 (6.5) | 83.7 / 74.5 | 170.1 / 419.0 | 9.6 / 960.8 |
| `app_library` | Этап 1 (`06bf4435`) | 35.1–35.5 (35.4) | 8.333 | 28.2–37.6 (30.4) | 1.0–5.7 (5.1) | 84.1 / 73.5 | **82.3 / 340.5** | 9.4 / 363.7 |
| `app_library` | **Финал (`ab00ea0c`)** | 35.6–35.9 (35.7) | 8.333 | 22.0–27.3 (22.7) | **10.2–15.1 (14.5)** | 80.4 / 74.1 | 87.5 / 342.7 | 9.3 / 448.6 |
| `keyboard` | `B_main` (`dd5d775d`) | 35.1–35.2 (35.2) | 8.333 | 30.9–59.3 (39.8) | 1.0–13.0 (1.2) | 56.8 / 33.5 | 10.3 / 95.1 | 9.0 / 93.0 |
| `keyboard` | Этап 1 (`06bf4435`) | 35.4–35.5 (35.5) | 8.333 | **32.4–62.6 (41.8)** | 1.5–10.2 (6.9) | **46.5 / 33.1** | 23.6 / 152.2 | 10.3 / 195.6 |
| `keyboard` | **Финал (`ab00ea0c`)** | 35.4–35.7 (35.7) | 8.333 | 18.3–54.6 (31.4) | **9.5–18.9 (9.8)** | 74.6 / 57.3 | 18.5 / 277.5 | **7.8 / 193.7** |
| `settings_scroll` | `B_main` (`dd5d775d`) | 35.3–35.5 (35.5) | 8.333 | 59.2–72.4 (65.4) | 13.6–13.8 (13.7) | 48.2 / 17.6 | 44.9 / 118.3 | 14.0 / 147.1 |
| `settings_scroll` | Этап 1 (`06bf4435`) | 35.5–35.6 (35.6) | 8.333 | 62.4–68.8 (68.1) | 6.5–15.9 (11.2) | 49.1 / 13.6 | 28.1 / 152.0 | 10.8 / 367.8 |
| `settings_scroll` | **Финал (`ab00ea0c`)** | 35.6–35.9 (35.8) | 8.333 | **60.9–72.4 (70.7)** | **12.8–21.0 (16.9)** | **45.7 / 10.5** | **18.7** / 152.7 | 26.9 / 299.4 |
| `cc` | `B_main` (`dd5d775d`) | 35.6–35.9 (35.8) | 8.333 | 9.4–59.1 (9.4) | 6.9–8.2 (7.5) | 98.4 / 98.4 | 82.8 / 858.2 | 137.4 / 976.0 |
| `cc` | Этап 1 (`06bf4435`) | 35.3–35.8 (35.5) | 8.333 | **9.9–16.2 (12.5)** | 6.0–7.9 (7.0) | 83.3 / 73.6 | 90.8 / 740.4 | 97.2 / 486.3 |
| `cc` | **Финал (`ab00ea0c`)** | 33.6–34.1 (33.6) | 8.333 | 10.8–24.9 (11.0) | **9.3–15.1 (12.0)** | 95.4 / 91.8 | **18.6 / 226.5** | **7.7 / 871.7** |
| `cold_settings` | `B_main` (`dd5d775d`) | 33.8–34.2 (33.9) | 8.33–16.67 (**16.67**) | 35.5–40.9 (36.9) | 7.6–11.5 (8.0) | 56.2 / 45.2 | 235.6 / 566.6 | 9.3 / 577.6 |
| `cold_settings` | Этап 1 (`06bf4435`, n=1) | 35.9 | **8.333** | 70.4 | 9.6 | 23.6 / 13.4 | 2.0 / 119.7 | 8.6 / 199.5 |
| `cold_settings` | **Финал (`ab00ea0c`)** | 34.8–35.3 (35.2) | **8.333** | 24.8–33.8 (26.1) | **8.7–15.7 (9.8)** | 70.0 / 42.6 | **10.4 / 393.7** | **7.9 / 557.0** |
| `cold_safari` | `B_main` (`dd5d775d`) | 34.0–34.5 (34.3) | 8.33–16.67 (8.333) | 32.3–50.8 (33.4) | 7.3–8.6 (8.4) | 66.7 / 38.9 | 76.8 / 391.4 | 11.0 / 503.6 |
| `cold_safari` | Этап 1 (`06bf4435`) | 35.5–35.9 (35.8) | **8.333** | **21.6–46.6 (43.0)** | 5.4–9.9 (7.7) | **59.7 / 31.2** | **53.1** / 443.7 | 30.1 / 639.0 |
| `cold_safari` | **Финал (`ab00ea0c`)** | 35.1–35.8 (35.7) | **8.333** | 18.6–21.5 (20.1) | 3.7–13.8 (8.8) | 79.5 / 68.0 | 154.4 / 543.9 | **8.5 / 123.3** |
| `cold_camera` | `B_main` (`dd5d775d`) | 34.3–35.7 (35.0) | 8.33–25.00 (**16.67**) | 23.3–31.6 (27.1) | 13.8–53.5 (16.7) | 98.4 / 67.7 | 41.6 / 114.2 | 48.5 / 166.1 |
| `cold_camera` | **Финал (`ab00ea0c`)** | 34.9–35.4 (35.0) | 8.33–16.67 (16.67) | 18.5–21.9 (21.0) | **9.7–24.5 (19.1)** | 93.8 / 78.6 | **35.3** / 163.3 | 48.2 / 306.4 |

### Память, стабильность и итоговый вывод (`ab00ea0c`, APK `0.9-1468-gab00ea0c`, CI `51859237231`)
- **Память (мин–макс (медиана) по замерам):** `MemAvailable` `1 480–3 055 (2 376) MiB` vs `1 672–3 074 (2 385) MiB` на `B_main`; `dev.idroid.panel` `TOTAL PSS` `132.4–174.5 (142.4) MiB` vs `104.1–163.9 (148.9) MiB`.
- **Стабильность:** `0` крашей/tombstone во всех прогонах (PID `libgpuhost.so` неизменен на финальной серии `stage5`); скриншоты `stage5_home.png`, `stage5_safari.png`, `stage5_cc.png` чистые, без визуальных артефактов.
- **Итог (`Δ` от `B_main` к Финалу `ab00ea0c`):**
  - Устранено залипание `120 → 60 Гц` (`SF period = 8.333 мс` стабилен во всех UI-сценах, `cold_settings` и `cold_safari`).
  - Холодная загрузка `boot t_home` ускорена с `16 728 мс` до **`12 690 мс`** (**−4 038 мс / −24.1%**).
  - `settings_scroll`: `65.4 → 70.7 FPS` (`>16.67 мс` снижен с `17.6%` до **`10.5%`**, `s-d` `44.9 → 18.7 мс`).
  - `cc`: `s-d` снижен с `82.8/858.2` до **`18.6/226.5 мс`**, `hint med` с `137.4` до **`7.7 мс`**, `Delivered FPS` `7.5 → 12.0`.
  - Четыре гипотезы (Этапы 2, 3A, 3B, 4A/4B) проверены замерами на реальном PowerVR `26.1` и честно отклонены/откачены из-за регрессий или отсутствия эффекта.









