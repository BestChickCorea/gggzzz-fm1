#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Fetches the pinned open compiler (tools/pi32v2.lock) into ~/.pi32v2-llvm/VERSION, checks its SHA-256, points
# ~/.pi32v2-llvm/current at it and prints FM1B_OPEN_TC=... (its bin/) for the build. Linux x64 (CI).
#   tools/setup_open_tc.sh            fetch and check; prints the FM1B_OPEN_TC line
#   tools/setup_open_tc.sh --version  the pinned version and hash (for compiler.txt)
set -eu
cd "$(dirname "$0")/.."
line=$(grep -v '^#' tools/pi32v2.lock | grep 'linux-x64' | head -1)
version=$(echo "$line" | awk '{print $1}')
want=$(echo "$line" | awk '{print $3}')
if [ "${1:-}" = --version ]; then
    echo "compiler: $version (github.com/jvitkauskas/pi32v2-llvm), linux-x64 package SHA-256 $want"
    exit 0
fi
v=${version#pi32v2-}
asset="pi32v2-llvm-$v-linux-x64.tar.xz"
dest="$HOME/.pi32v2-llvm/$v"
if [ ! -x "$dest/bin/clang" ]; then
    tmp=$(mktemp -d)
    curl -fsSL -o "$tmp/$asset" "https://github.com/jvitkauskas/pi32v2-llvm/releases/download/$version/$asset"
    got=$(sha256sum "$tmp/$asset" | awk '{print $1}')
    if [ "$want" = unpinned ]; then   # (a new pin: the hash beside the release's own SHA256SUMS, to record)
        curl -fsSL -o "$tmp/SHA256SUMS" "https://github.com/jvitkauskas/pi32v2-llvm/releases/download/$version/SHA256SUMS"
        echo "setup_open_tc: $asset SHA-256 $got; the release's SHA256SUMS says: $(grep "$asset" "$tmp/SHA256SUMS")" >&2
        exit 1
    fi
    if [ "$got" != "$want" ]; then
        echo "setup_open_tc: $asset has SHA-256 $got, tools/pi32v2.lock pins $want" >&2
        exit 1
    fi
    mkdir -p "$tmp/x" "$HOME/.pi32v2-llvm"
    tar -xJf "$tmp/$asset" -C "$tmp/x"
    rm -rf "$dest"
    mv "$tmp/x/"* "$dest"
    rm -rf "$tmp"
fi
ln -sfn "$v" "$HOME/.pi32v2-llvm/current"
"$dest/bin/clang" --version | head -1 >&2
echo "FM1B_OPEN_TC=$dest/bin"
