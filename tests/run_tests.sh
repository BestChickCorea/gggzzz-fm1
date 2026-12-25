#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Every test that runs without an FM-1. Exit 0 = all passed.
set -e
cd "$(dirname "$0")/.."
mkdir -p build app/build/host/basic
F="-O2 -ffp-contract=off -std=gnu99 -Wall -Wextra -Iapp/dsp -Ibase/include app/dsp/drone_engine.c"
cc $F tests/handoff_test.c -lpthread -o build/handoff && build/handoff
cc $F tests/engine_test.c -lm -o build/engine && build/engine
python3 base/tools/build.py app --host >build/host.log 2>&1 || { grep -E '^ *FAIL|error' build/host.log; echo "the host build or its panel tests failed: build/host.log"; exit 1; }
out=$(app/build/host/hivegrind-fm1_host app/tests/basic.txt app/build/host/basic 2>&1 || true; app/build/host/hivegrind-fm1_host app/tests/quiet.txt app/build/host/basic 2>&1 || true; app/build/host/hivegrind-fm1_host app/tests/looks.txt app/build/host/basic 2>&1 || true; app/build/host/hivegrind-fm1_host app/tests/timers.txt app/build/host/basic 2>&1 || true)
echo "$out" | grep "^FAIL" && exit 1
# the controls over USB and the MCP server, against the emulator's build of the firmware (./build.sh makes it)
if command -v node >/dev/null 2>&1 && [ -f app/build/emu/app.wasm ]; then
    node tests/control_test.mjs && node tools/hivegrind-mcp/test_mcp.mjs || exit 1
fi
echo "host simulator: $(echo "$out" | grep -c '^  ok') checks passed"
