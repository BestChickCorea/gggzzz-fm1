#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Hivegrind FM1, all of it, into build/site/: the firmware package, the emulator, the installer and the guide.
#   FM1B_OPEN_TC  pi32v2-llvm's bin/ (default ~/.pi32v2-llvm/current/bin)
#   AC79_SDK      the three SDK files a package carries (default: base/.toolchain/ac79-sdk, fetched if missing)
#   emcc          Emscripten, for the emulator; without it (or clang with a WASI library) the rest is still built
set -e
cd "$(dirname "$0")"
OUT="${OUT:-build/site}"
SDK=cpu/wl82/tools/uboot.boot
TC="${FM1B_OPEN_TC:-$HOME/.pi32v2-llvm/current/bin}"

# what it needs, before anything is built
if [ ! -x "$TC/clang" ]; then
    echo "build.sh: no pi32v2-llvm in $TC"
    echo "  Download it for this computer: https://github.com/jvitkauskas/pi32v2-llvm/releases (tested with pi32v2-23.1.8-4)"
    echo "  Unpack it, then: FM1B_OPEN_TC=/where/you/unpacked/it/bin ./build.sh"
    exit 1
fi
if ! python3 -c "import PIL" 2>/dev/null; then
    echo "build.sh: Python needs Pillow, for the fonts: python3 -m pip install pillow (or use a virtual environment)"
    exit 1
fi
if [ ! -f base/bsp/chip/fm1_cpu1.h ]; then
    git submodule update --init --recursive
fi
if [ ! -f "${AC79_SDK:-/none}/$SDK" ] && [ ! -f "base/.toolchain/ac79-sdk/$SDK" ] && [ ! -f "$HOME/fw-AC79_AIoT_SDK/$SDK" ]; then
    echo "build.sh: fetching the three JieLi SDK files"
    base/tools/setup_toolchain.sh --only ac79-sdk
fi

mkdir -p "$OUT" build/shots docs/img
python3 base/tools/build.py app --host >build/host.log 2>&1 || { tail -20 build/host.log; exit 1; }
app/build/host/hivegrind-fm1_host app/tests/screens.txt build/shots >/dev/null
cp build/shots/screen-*.png docs/img/
python3 base/tools/build.py app
python3 tools/make_guide.py docs/guide.html "$OUT/Hivegrind FM1 Guide.html"
python3 tools/make_installer.py app/build/hivegrind-fm1.fwsc "$OUT"
cp app/build/hivegrind-fm1.fwsc "$OUT/"

command -v emcc >/dev/null 2>&1 || PATH="$PWD/tools/wasi:$PATH"
if python3 base/tools/build.py app --web >build/web.log 2>&1; then
    python3 tools/make_emulator.py app/build/emu/app.wasm "$OUT/Hivegrind FM1 Emulator.html"
    if command -v npm >/dev/null 2>&1; then          # the Claude desktop extension
        node tools/hivegrind-mcp/make_mcpb.mjs build/mcpb docs/img/screen-home.png
        (cd build/mcpb && npm install --omit=dev --no-audit --no-fund --silent && python3 -m zipfile -c "../Hivegrind-FM1.mcpb" ./*) && mv build/Hivegrind-FM1.mcpb "$OUT/"
    fi
else
    echo "build.sh: the emulator was not rebuilt (build/web.log says why). It needs Emscripten: brew install emscripten"
    echo "  Everything else is in $OUT. site/ still has the last emulator."
fi
