#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# The compiler that builds this firmware, for the release's compiler.txt: the open pi32v2 LLVM when fm1.toml says
# toolchain = "open" (its pin and the clang that ran), else JieLi's (base/tools/toolchain.lock's pin).
set -eu
cd "$(dirname "$0")/.."
if grep -q '^toolchain *= *"open"' app/fm1.toml; then
    tools/setup_open_tc.sh --version
    tc=${FM1B_OPEN_TC:-$HOME/.pi32v2-llvm/current/bin}
    [ -x "$tc/clang" ] && echo "clang: $("$tc/clang" --version | head -1)"
else
    grep '^jieli ' base/tools/toolchain.lock | awk '{print "compiler: JieLi " $3 ", SHA-256 " $4}'
fi
