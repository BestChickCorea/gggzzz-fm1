#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Buzz Box, all of it, into build/site/: the firmware package, the emulator, the installer and the guide.
#   FM1B_OPEN_TC  pi32v2-llvm's bin/ (default ~/.pi32v2-llvm/current/bin)
#   AC79_SDK      the three SDK files a package carries (or run base/tools/setup_toolchain.sh --only ac79-sdk)
set -e
cd "$(dirname "$0")"
OUT="${OUT:-build/site}"
mkdir -p "$OUT" build/shots docs/img
python3 base/tools/build.py app --host >/dev/null 2>&1
app/build/host/buzz-box_host app/tests/screens.txt build/shots >/dev/null
cp build/shots/screen-*.png docs/img/
python3 base/tools/build.py app
command -v emcc >/dev/null 2>&1 || PATH="$PWD/tools/wasi:$PATH"
python3 base/tools/build.py app --web
python3 tools/make_emulator.py app/build/emu/app.wasm "$OUT/Buzz Box Emulator.html"
python3 tools/make_guide.py docs/guide.html "$OUT/Buzz Box Guide.html"
python3 tools/make_installer.py app/build/buzz-box.fwsc "$OUT"
cp app/build/buzz-box.fwsc "$OUT/"
