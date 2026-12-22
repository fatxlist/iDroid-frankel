#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Measure first-open latency, shader/pipeline waits, feedback restarts, and CPU sync
# from an unrooted Android device after tapping an app icon inside iDroid.
set -euo pipefail
if [ "$#" -lt 2 ]; then
    echo "usage: $0 X Y [SETTLE_SECONDS]" >&2
    exit 2
fi
x=$1
y=$2
settle=${3:-5}
adb shell -T sh -s "$x" "$y" "$settle" <<'ANDROID'
set -e
x=$1
y=$2
settle=$3
dumpsys window | grep mCurrentFocus | grep -qE 'dev[.]idroid[.]panel/(dev[.]idroid[.]panel)?[.]MainActivity' || {
    echo "iDroid is not in foreground focus" >&2
    exit 1
}
log() { run-as dev.idroid.panel "$@" files/gpu-host.log; }
before=$(log stat -c %s)
dumpsys thermalservice 2>/dev/null | grep -E "VIRTUAL-SKIN|Current Status" | head -n 4 || true
input tap "$x" "$y"
sleep "$settle"
tmp=/data/local/tmp/idroid-first-open.$$
trap 'rm -f "$tmp"' EXIT
log tail -c +"$((before + 1))" > "$tmp"
echo "=== first-open delta (${settle}s after tap ${x},${y}) ==="
grep -E "the display: [0-9]+ frames to the app in|the frame hint: [0-9]+ frames in|reims-vgpu: passes over" "$tmp" || true
tail -n 5 "$tmp" | grep "degradation counts:" | awk '
{
    for (i = 1; i < NF; i++) {
        k = $i
        v = $(i + 1)
        if (k == "rt-first-use-unfinished-waits" ||
            k == "rt-first-use-unfinished-wait-ns" ||
            k == "rt-first-use-unfinished-wait-max-ns" ||
            k == "pipeline-create-replies" ||
            k == "pipeline-create-replies-over-16ms" ||
            k == "pipeline-create-reply-max-ns" ||
            k == "rt-feedback-pre-moved" ||
            k == "rt-loop-read-texture" ||
            k == "rt-imports-refused" ||
            k == "rt-copied-sync-cpu-ns" ||
            k == "rt-copied-writable-merge-ns") {
            printf "%s=%s\n", k, v
        }
    }
}' || true
dumpsys thermalservice 2>/dev/null | grep -E "VIRTUAL-SKIN|Current Status" | head -n 4 || true
ANDROID
