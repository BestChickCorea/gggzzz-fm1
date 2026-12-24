#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""The guide as one file: docs/guide.html with its images (docs/img) inside as data URIs, and the version filled in.
    tools/make_guide.py docs/guide.html "site/Hivegrind FM1 Guide.html" """
import base64
import datetime
import os
import re
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
src = Path(sys.argv[1] if len(sys.argv) > 1 else root / "docs/guide.html")
out = Path(sys.argv[2] if len(sys.argv) > 2 else root / "site/Hivegrind FM1 Guide.html")
version = os.environ.get("HIVEGRIND_VERSION") or re.search(r'#define APP_VERSION "([^"]+)"', (root / "app/app.h").read_text()).group(1)
emu = os.environ.get("HIVEGRIND_EMU_URL", "Hivegrind FM1 Emulator.html")    # beside it (site/), or ../emu/ on the web site
install = os.environ.get("HIVEGRIND_INSTALL_URL", "https://bestchickcorea.github.io/hivegrind-fm1/install/")
commit = subprocess.run(["git", "-C", str(root), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
build = f"built {datetime.date.today().strftime('%-d %b %Y')} from {commit}"
page = src.read_text().replace("{{VERSION}}", version).replace("{{BUILD}}", build)
page = page.replace("/*HIVE*/", (root / "web/hive.css").read_text())
page = page.replace('href="Hivegrind FM1 Emulator.html"', f'href="{emu}"').replace("{{INSTALL}}", install)


def png_bytes(f):
    """the screenshot, recompressed losslessly when Pillow is here (the simulator writes them uncompressed)"""
    try:
        import io
        from PIL import Image
        im = Image.open(f)
        if len(im.convert("RGB").getcolors(256) or []) == 0:
            return f.read_bytes()
        b = io.BytesIO()
        im.convert("RGB").quantize(colors=256, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE).save(b, "PNG", optimize=True)
        return b.getvalue()
    except Exception:
        return f.read_bytes()


def inline(m):
    f = src.parent / m.group(1)
    return f'src="data:image/png;base64,{base64.b64encode(png_bytes(f)).decode()}"'


page, n = re.subn(r'src="(img/[^"]+\.png)"', inline, page)
out.parent.mkdir(parents=True, exist_ok=True)
out.write_text(page)
print(f"guide    {out} ({len(page)} bytes, {n} images inside)")
