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
# nothing of the last build may be taken for this one's, should it stop halfway
rm -f "$OUT/Hivegrind FM1 Emulator.html" "$OUT/Hivegrind FM1 Guide.html" "$OUT/Hivegrind FM1 Installer.html" \
    "$OUT/Hivegrind-FM1.mcpb" "$OUT/hivegrind-fm1.fwsc" app/build/hivegrind-fm1.fwsc app/build/emu/app.wasm
python3 base/tools/build.py app --host >build/host.log 2>&1 || { tail -20 build/host.log; exit 1; }
app/build/host/hivegrind-fm1_host app/tests/screens.txt build/shots >/dev/null
cp build/shots/screen-*.png docs/img/
command -v emcc >/dev/null 2>&1 || PATH="$PWD/tools/wasi:$PATH"
web=1
python3 base/tools/build.py app --web >build/web.log 2>&1 || { web=0; rm -f app/build/emu/app.wasm; }
echo "build.sh: the tests"
sh tests/run_tests.sh
# X.Y or X.Y.Z in app/app.h is a release, with an identity of its own (FM-1_488XXYYZZ) that an installer can tell from
# another; with -dev after it, a development build, which all share FM-1_48800
VERSION=$(sed -n 's/^#define APP_VERSION "\(.*\)"/\1/p' app/app.h)
case "$VERSION" in
*-*) python3 base/tools/build.py app 2>&1 | tee build/fm1.log ;;
*)  python3 base/tools/build.py app --release "$VERSION" 2>&1 | tee build/fm1.log
    mv "app/build/hivegrind-fm1-$VERSION.fwsc" app/build/hivegrind-fm1.fwsc ;;
esac
[ -f app/build/hivegrind-fm1.fwsc ] || { echo "build.sh: no package was made"; exit 1; }
if grep "64-bit multiplies inlined beside loads" build/fm1.log; then
    echo "build.sh: that can crash an FM-1 (base/bsp/docs/CPU.md): put them in functions of their own, as div12 is. Stopped."
    exit 1
fi
python3 tools/make_guide.py docs/guide.html "$OUT/Hivegrind FM1 Guide.html"
python3 tools/make_installer.py app/build/hivegrind-fm1.fwsc "$OUT"
# the Controls page in a real Chrome, where there is one (tests/page_test.mjs)
if command -v node >/dev/null 2>&1 && [ -f app/build/emu/app.wasm ]; then
    node tests/page_test.mjs "$OUT/Hivegrind FM1 Installer.html" || { echo "The Controls page failed its test: stopped."; exit 1; }
fi
cp app/build/hivegrind-fm1.fwsc "$OUT/"

if [ "$web" = 1 ]; then
    python3 tools/make_emulator.py app/build/emu/app.wasm "$OUT/Hivegrind FM1 Emulator.html"
    if command -v node >/dev/null 2>&1; then
        node tests/emulator_test.mjs "$OUT/Hivegrind FM1 Emulator.html" || { echo "The emulator page failed its test: stopped."; exit 1; }
    fi
    if command -v npm >/dev/null 2>&1; then          # the Claude desktop extension
        node tools/hivegrind-mcp/make_mcpb.mjs build/mcpb docs/img/screen-home.png
        (cd build/mcpb && npm install --omit=dev --no-audit --no-fund --silent && python3 -m zipfile -c "../Hivegrind-FM1.mcpb" ./*) && mv build/Hivegrind-FM1.mcpb "$OUT/"
    fi
else
    echo "build.sh: the emulator was not rebuilt (build/web.log says why). It needs Emscripten: brew install emscripten"
    echo "  Everything else is in $OUT. site/ still has the last emulator."
fi
