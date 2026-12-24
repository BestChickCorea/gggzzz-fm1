#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""The web site (GitHub Pages) from site/, which ./build.sh made: the front page, emu/, manual/, install/, firmware/.

    tools/make_pages.py [OUT_DIR]        (default: build/pages)

It goes on the gh-pages branch: tools/publish_pages.sh."""
import re
import shutil
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
out = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "build/pages"
version = re.search(r'#define APP_VERSION "([^"]+)"', (root / "app/app.h").read_text()).group(1)
pkg = f"hivegrind-fm1-{version}.fwsc"
AT = {"Emulator": "emu", "Guide": "manual", "Installer": "install"}

if out.exists():
    shutil.rmtree(out)
for name, folder in AT.items():
    page = (root / f"site/Hivegrind FM1 {name}.html").read_text(encoding="utf-8")
    for other, there in AT.items():
        page = page.replace(f'href="Hivegrind FM1 {other}.html"', f'href="../{there}/"').replace(f'href="Hivegrind FM1 {other}.html#', f'href="../{there}/#')
    page = page.replace("open <b>Hivegrind FM1 Installer.html</b> in", 'open <a href="../install/">the installer</a> in')
    page = page.replace("<h1>", '<p><a href="../">Hivegrind FM1 home</a></p>\n<h1>', 1)
    (out / folder).mkdir(parents=True)
    (out / folder / "index.html").write_text(page, encoding="utf-8")
(out / "firmware").mkdir()
shutil.copy(root / "site/hivegrind-fm1.fwsc", out / "firmware" / pkg)
(out / "claude").mkdir()
shutil.copy(root / "site/Hivegrind-FM1.mcpb", out / "claude" / "Hivegrind-FM1.mcpb")
(out / "img").mkdir()
shutil.copy(root / "docs/img/screen-home.png", out / "img/screen.png")
front = (root / "web/landing.html").read_text(encoding="utf-8").replace("/*HIVE*/", (root / "web/hive.css").read_text(encoding="utf-8"))
(out / "index.html").write_text(front.replace("{{VERSION}}", version).replace("{{PKG}}", pkg), encoding="utf-8")
(out / ".nojekyll").touch()
left = [str(p) for p in out.rglob("*.html") if re.search(r'href="Hivegrind FM1 |\{\{[A-Z]+\}\}', p.read_text(encoding="utf-8"))]
if left:
    raise SystemExit("links or placeholders left in: " + ", ".join(left))
print(f"pages {out}: Hivegrind FM1 {version}")
