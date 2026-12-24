#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""One self-contained emulator page: web/emulator.html with app/build/emu/app.wasm inside (base64), so it opens
from disk with a double-click, no server.
    tools/make_emulator.py app/build/emu/app.wasm "site/Hivegrind FM1 Emulator.html" """
import base64
import datetime
import hashlib
import os
import re
import subprocess
import sys
from pathlib import Path

import controls_page

root = Path(__file__).resolve().parent.parent
wasm = Path(sys.argv[1] if len(sys.argv) > 1 else root / "app/build/emu/app.wasm").read_bytes()
out = Path(sys.argv[2] if len(sys.argv) > 2 else root / "site/Hivegrind FM1 Emulator.html")
version = os.environ.get("HIVEGRIND_VERSION") or re.search(r'#define APP_VERSION "([^"]+)"', (root / "app/app.h").read_text()).group(1)
guide = os.environ.get("HIVEGRIND_GUIDE_URL", "Hivegrind FM1 Guide.html")   # beside it (site/), or ../manual/ on the web site
commit = subprocess.run(["git", "-C", str(root), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
dirty = subprocess.run(["git", "-C", str(root), "status", "--porcelain", "app"], capture_output=True, text=True).stdout.strip()
day = datetime.date.today().strftime("%-d %b %Y")
build = f"Firmware {version} ({commit}{'+' if dirty else ''}), built {day}."
page = (root / "web/emulator.html").read_text().replace("/*HIVE*/", (root / "web/hive.css").read_text())
page = page.replace('href="Hivegrind FM1 Guide.html"', f'href="{guide}"')
for mark, text in (("/*CONTROLS*/", controls_page.css()), ("<!--CONTROLS-->", controls_page.script())):   # the Controls page, under the synth
    if page.count(mark) != 1:
        raise SystemExit(f"web/emulator.html: no one {mark}")
    page = page.replace(mark, text)
page = page.replace("{{WASM_B64}}", base64.b64encode(wasm).decode()).replace("{{BUILD}}", build)
page = page.replace('<span id="hash"></span>', f'<span id="hash">app.wasm SHA-256 {hashlib.sha256(wasm).hexdigest()[:16]}…</span>')
out.parent.mkdir(parents=True, exist_ok=True)
out.write_text(page)
print(f"emulator {out} ({len(page)} bytes): {build}")
