#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# What the plugin is built from: JUCE, and WABT's wasm2c, each at one version and checked. Into plugin/deps.
set -e
cd "$(dirname "$0")/.."
mkdir -p deps
JUCE_TAG=8.0.18-security
JUCE_COMMIT=e929d10
if [ ! -d deps/JUCE ]; then git clone -q --depth 1 -b $JUCE_TAG https://github.com/juce-framework/JUCE deps/JUCE; fi
case "$(git -C deps/JUCE rev-parse HEAD)" in $JUCE_COMMIT*) ;; *) echo "JUCE isn't $JUCE_COMMIT"; exit 1;; esac
if [ "$1" != juce ] && [ ! -d deps/wabt ]; then
    curl -fsSL -o deps/wabt.tgz https://github.com/WebAssembly/wabt/releases/download/1.0.42/wabt-1.0.42-linux-x64.tar.gz
    echo "84895407a6bbb80e918f33b16b2fb2206021c150b6bc9ff6f761263a745ab131  deps/wabt.tgz" | sha256sum -c -
    mkdir deps/wabt.new; tar xzf deps/wabt.tgz -C deps/wabt.new --strip-components 1; mv deps/wabt.new deps/wabt; rm -f deps/wabt.tgz
fi
