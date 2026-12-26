#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# plugin/generated, from plugin/firmware/app.wasm (the emulator's build of the firmware): the firmware as C that any
# number of copies can run of in one program (wasm2c), and the table of its controls. On Linux, with Node.
set -e
cd "$(dirname "$0")/.."
W=deps/wabt
mkdir -p generated
"$W/bin/wasm2c" -n hive --num-outputs=4 -o generated/hive.c firmware/app.wasm
cp "$W/include/wasm-rt.h" "$W/share/wabt/wasm2c/wasm-rt-impl.c" "$W/share/wabt/wasm2c/wasm-rt-impl.h" \
   "$W/share/wabt/wasm2c/wasm-rt-impl-tableops.inc" "$W/share/wabt/wasm2c/wasm-rt-mem-impl.c" \
   "$W/share/wabt/wasm2c/wasm-rt-mem-impl-helper.inc" generated/
node tools/make_params.mjs generated/params.inc
