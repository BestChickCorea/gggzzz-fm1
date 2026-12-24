# SPDX-License-Identifier: MPL-2.0
"""The Controls page's style and script (web/control), to put inside another page: the installer's Controls tab
(tools/make_installer.py) and the emulator (tools/make_emulator.py). One copy for both."""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "base" / "tools"))
import make_site as ms  # noqa: E402

CTL = ROOT / "web" / "control"


def css():
    return (CTL / "panel.css").read_text(encoding="utf-8")


def script():
    js = "\n".join(ms.strip_module(p.read_text(encoding="utf-8"))
                   for p in (ROOT / "base/web/fm1ports.js", CTL / "gz.js", CTL / "words.js", CTL / "panel.js"))
    if js.count("/*SNAP*/null") != 1:
        raise SystemExit("web/control/panel.js: no one place for controls.json")
    snap = (CTL / "controls.json").read_text(encoding="utf-8").strip().replace("<", "\\u003c")
    return '<script type="module">\n' + js.replace("/*SNAP*/null", snap) + "\n</script>\n"
