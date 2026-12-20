#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
cd "$(dirname "$0")/.."
out=build/store/AnisetteClient.dylib
mkdir -p build/store
xcrun --sdk iphoneos clang -arch arm64e -miphoneos-version-min=16.0 -O2 \
    -dynamiclib -Wl,-not_for_dyld_shared_cache -fobjc-arc -fno-objc-msgsend-selector-stubs \
    -framework Foundation -framework Security \
    -Wl,-install_name,/usr/libexec/AnisetteClient.dylib \
    guest/store/anisette_client.m -o "$out"
codesign -fs - "$out"
