#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Hivegrind FM1's installer as one HTML file, with the firmware inside: open it in Chrome or Edge, Connect, Install.
No terminal, no web site, no internet. Like the emulator and the guide, it opens from disk with a double-click.

    tools/make_installer.py [PACKAGE] [OUT_DIR]       (defaults: app/build/hivegrind-fm1.fwsc, site/)

  OUT_DIR/Hivegrind FM1 Installer.html   one page, as Evenkeel's: back up and restore the scenes and settings, then
                                        install. fm1-base's web installer (base/web/installer.html, the site's
                                        install/ page) filled in as tools/make_site.py fills it, with the package and
                                        m-bootloader inside it (base64) and its scripts inlined; fm1-base's backup page
                                        (base/web/backup/index.html) inside it as the "Back up first" section, its
                                        element ids prefixed bk-, its script in a scope of its own, styled as the
                                        installer

The installer page asks for its packages with fetch(); a page opened from disk may not fetch files, so a small script
at the top answers those requests from inside the page. Everything else is fm1-base's page as it is: it checks the
package (identity, loader, checksums) before anything is written, resumes a cut-off install, can put M-VAVE's stock
firmware back, and offers m-bootloader after the install.

PACKAGE: a release build (identity FM-1_488XXYYZZ: version X.Y.Z) or a development build (FM-1_48800: the version is
app.h's APP_VERSION). ./build.sh runs this after every package build.
"""
import base64
import datetime
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APP = ROOT / "app"
BASE = ROOT / "base"
sys.path.insert(0, str(BASE / "tools"))
import make_site as ms  # noqa: E402  (fm1-base's site generator: the same page, filled the same way)

INSTALLER = "Hivegrind FM1 Installer.html"
HARDWARE_UNTESTED = False                        # False once it has run on an FM-1: the warning at the top goes
OLD_BACKUP = "Hivegrind FM1 Backup.html"          # (the backup page of its own, before it went into the installer)
GUIDE = "Hivegrind FM1 Guide.html"


def version_of(product, prefix):
    """the package's version: X.Y(.Z) from a release identity, app.h's APP_VERSION for a development build"""
    m = re.fullmatch(re.escape(prefix) + r"(\d\d)(\d\d)(\d\d)", product)
    if m:
        x, y, z = (int(g) for g in m.groups())
        return f"{x}.{y}.{z}" if z else f"{x}.{y}"
    if product == prefix + "00":
        app_v = re.search(r'#define APP_VERSION "([^"]+)"', (APP / "app.h").read_text()).group(1)
        return f"{app_v} (development build)"
    raise SystemExit(f"the package says {product!r}, not Hivegrind FM1 ({prefix}...): build it with ./build.sh")


def fonts_inline():
    """fm1-base's page fonts (Barlow, SIL OFL 1.1) as one <style>, the files inside it"""
    css = (BASE / "web" / "fonts" / "fonts.css").read_text(encoding="utf-8")
    def data(m):
        b = (BASE / "web" / "fonts" / m.group(1)).read_bytes()
        return f"url(data:font/woff2;base64,{base64.b64encode(b).decode()})"
    return "<style>\n" + re.sub(r"url\(([^)]+\.woff2)\)", data, css) + "\n</style>"


def embed_fetch(files):
    """a script that answers fetch() for the given names from inside the page"""
    table = json.dumps({k: base64.b64encode(v).decode() for k, v in files.items()})
    return ("<script>\n/* the packages, inside the page (tools/make_installer.py): fetch() of these names is answered "
            "from here, so the page works opened from disk */\n(() => {\n  const FILES = " + table + ";\n"
            "  const real = window.fetch ? window.fetch.bind(window) : null;\n"
            "  window.fetch = (u, o) => {\n"
            "    const k = typeof u === 'string' ? u : (u && u.url) || '';\n"
            "    if (Object.prototype.hasOwnProperty.call(FILES, k)) {\n"
            "      const bin = atob(FILES[k]), b = new Uint8Array(bin.length);\n"
            "      for (let i = 0; i < bin.length; i++) b[i] = bin.charCodeAt(i);\n"
            "      return Promise.resolve(new Response(b, { status: 200, headers: { 'Content-Type': 'application/octet-stream' } }));\n"
            "    }\n"
            "    return real ? real(u, o) : Promise.reject(new Error('no fetch'));\n"
            "  };\n})();\n</script>\n")


def one(html, what, old, new):
    if html.count(old) != 1:
        raise SystemExit(f"{what}: expected {old!r} once (fm1-base's page changed?)")
    return html.replace(old, new)


BK_CSS = """<style>
  /* the backup section (fm1-base's backup page, inside the installer): in the installer's colours and type */
  #bk { margin: 8px 0 32px; }
  #bk h2 { margin-top: 32px; }
  #bk h3 { font-size: 16px; font-weight: 600; margin: 0 0 8px; }
  #bk .card { border: 1px solid color-mix(in srgb, var(--dim) 35%, transparent); border-radius: 10px; padding: 12px 14px;
              margin: 0 0 12px; }
  #bk .card p { color: var(--dim); font-size: 15px; }
  #bk .card p.file { color: var(--fg); }
  #bk .row { display: flex; flex-wrap: wrap; gap: 10px; align-items: center; }
  #bk button.quiet, #bk label.pick { font: inherit; background: none; color: var(--fg); border: 1px solid var(--dim);
              border-radius: 999px; padding: 8px 22px; cursor: pointer; display: inline-block; position: relative; }
  #bk label.pick input { position: absolute; width: 1px; height: 1px; opacity: 0; }
  #bk label.pick:focus-within { outline: 3px solid var(--focus); outline-offset: 2px; }
  #bk .status { border-left: 4px solid var(--accent); padding: 6px 12px; margin: 0 0 12px; }
  #bk .status.err { border-left-color: var(--bad); }
  #bk .status.ask { border-left-color: #e2a63c; }
  #bk .status p { margin: 0; }
  #bk #bk-alert { color: var(--bad); font-weight: 600; }
  #bk #bk-alert:empty { display: none; }
  #bk progress { margin: 0 0 12px; }
  #bk progress[hidden] { display: none; }
  #bk ul.small { padding-left: 20px; margin: 0; }
  #bk ul.ports { list-style: none; padding: 0; }
  #bk ul.ports li { display: flex; gap: 10px; align-items: center; margin: 0 0 6px; }
  #bk .ask { border-top: 1px solid color-mix(in srgb, var(--dim) 35%, transparent); margin-top: 12px; padding-top: 10px; }
  #bk .ask p { color: var(--fg); }
  #bk kbd { font: 600 .9em inherit; border: 1px solid var(--dim); border-bottom-width: 2px; border-radius: 4px; padding: 0 .3em; }
</style>
"""


def with_backup(html, bak):
    """fm1-base's backup page as the installer's first section ("Back up first"): its markup with its ids prefixed
    bk- (both pages use status, alert, bar, backup, restore...), its script with the same ids in a scope of its own"""
    body = bak[bak.index("<main>") + 6:bak.index("</main>")]
    body = re.sub(r"<h1>.*?</h1>\s*", "", body, count=1, flags=re.S)
    body = re.sub(r'<p class="lede">.*?</p>\s*', "", body, count=1, flags=re.S)   # (the section says it)
    scripts = re.findall(r"<script>(.*?)</script>", bak, flags=re.S)
    if len(scripts) != 1:
        raise SystemExit("base/web/backup/index.html: expected one script")
    js = scripts[0]
    ids = sorted(set(re.findall(r'\sid="([^"]+)"', body)), key=len, reverse=True)
    for i in ids:
        body = re.sub(r'(\s(?:id|for|aria-labelledby|aria-describedby)=")' + re.escape(i) + '"', r"\1bk-" + i + '"', body)
        js = js.replace(f'$("{i}")', f'$("bk-{i}")')
    left = [m for m in re.findall(r'\$\("([^"]+)"\)', js) if not m.startswith("bk-")]
    if left:
        raise SystemExit(f"backup page: script ids not renamed: {sorted(set(left))}")
    body = body.replace("<h2", "<h3").replace("</h2>", "</h3>")
    section = ('<section id="bk" aria-labelledby="bk-h">\n  <h2 id="bk-h">Back up first</h2>\n'
               '  <p class="small">Installing can lose what Hivegrind FM1 has saved. Back up your scenes and settings '
               'here first; restore them after.</p>\n' + body + '</section>\n  <h2>Install</h2>\n')
    # the installer's "Back up first" box becomes the section; the confirm dialog's link goes to it
    a = html.index('<p class="backup">')
    b = html.index("</p>", a) + 4
    html = html[:a] + section + html[b:]
    html = html.replace('href="../backup/" target="_blank" rel="noopener"', 'href="#bk"')
    html = one(html, "web/installer.html", "</style>", BK_CSS.split("<style>", 1)[1].rsplit("</style>", 1)[0] + "</style>")
    close = ("\n<script>\n/* the confirm dialog's \"Back up\" link: close the dialog and go to the section */\n"
             "document.querySelectorAll('dialog a[href=\"#bk\"]').forEach((a) => a.addEventListener('click', () => "
             "{ const d = a.closest('dialog'); if (d && d.open) d.close('cancel'); }));\n</script>\n")
    return one(html, "web/installer.html", "</body>", "<script>\n(() => {\n" + js + "\n})();\n</script>" + close + "</body>")


HIVE_CSS = """
  /* fm1-base's names for them, and what it draws with them */
  :root, :root[data-theme="dark"], :root:not([data-theme="light"]) { --bg: var(--page); --fg: var(--ink); --on-accent: var(--page); }
  h1 { font-size: 28px; font-weight: 800; line-height: 1.2; letter-spacing: -.02em; display: table; padding: 4px 14px 6px; background: var(--yellow); color: var(--black); }
  button { background: var(--go); color: var(--on-go); }
  .fwbox, .backup { border-color: var(--yellow); background: var(--card); }
  #bk .status { border-left-color: var(--yellow); }
  main a, footer a { color: var(--accent); }
"""


def with_colors(html):
    """this firmware's own colors (web/hive.css) over the base's"""
    css = (ROOT / "web" / "hive.css").read_text(encoding="utf-8") + HIVE_CSS
    return one(html, "web/installer.html", "</style>\n</head>", css + "</style>\n</head>")


def with_controls(html):
    """the Controls tab (web/control): the page's whole width, its scripts one module of their own"""
    ctl = ROOT / "web" / "control"
    js = "\n".join(ms.strip_module(p.read_text(encoding="utf-8")) for p in (BASE / "web" / "fm1ports.js", ctl / "gz.js", ctl / "words.js", ctl / "panel.js"))
    js = one(js, "web/control/panel.js", "/*SNAP*/null", (ctl / "controls.json").read_text(encoding="utf-8").strip().replace("<", "\\u003c"))
    html = one(html, "web/installer.html", "</style>\n</head>", (ctl / "panel.css").read_text(encoding="utf-8") + "</style>\n</head>")
    html = one(html, "web/installer.html", "<body>\n", '<body>\n<nav class="tabs" role="tablist" aria-label="This page">'
               '<button type="button" role="tab" id="tab-install" aria-selected="true">Install</button>'
               '<button type="button" role="tab" id="tab-controls" aria-selected="false" aria-controls="gz">Controls</button></nav>\n')
    return one(html, "web/installer.html", "</body>", '<div id="gz" role="tabpanel" aria-labelledby="tab-controls" hidden></div>\n<script type="module">\n' + js + "\n</script>\n</body>")


def main():
    pkg = Path(sys.argv[1]) if len(sys.argv) > 1 else APP / "build" / "hivegrind-fm1.fwsc"
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "site"
    if not pkg.exists():
        raise SystemExit(f"no {pkg}: build the firmware first (./build.sh)")
    conf = ms.read_conf(APP / "fm1.toml")
    raw = pkg.read_bytes()
    product = ms.product_of(raw)
    version = version_of(product, conf["id_prefix"])
    if b"FELUCCA-LOADER-1" not in raw:
        raise SystemExit(f"{pkg}: no update loader in it")
    name = "Hivegrind FM1"
    pkg_name = "embedded/hivegrind-fm1-" + re.sub(r"[^A-Za-z0-9.-]", "-", version.split(" ")[0]) + ".fwsc"
    boot = BASE / "web" / "m-bootloader" / f"fm1-uboot-{ms.MBOOT_VERSION}.fwsc"
    boot_name = f"embedded/m-bootloader-{ms.MBOOT_VERSION}.fwsc"

    # the installer: as tools/make_site.py makes install/index.html
    html = (BASE / "web" / "installer.html").read_text(encoding="utf-8")
    lib = "\n".join(ms.strip_module((BASE / "web" / f).read_text(encoding="utf-8"))
                    for f in ("fm1ports.js", "fm1pkg.js", "fm1ota.js"))
    meta = json.dumps({"version": version, "product": product, "pkg": pkg_name, "backup": bool(conf.get("backup")),
                       "res": None,
                       "boot": {"pkg": boot_name, "version": ms.MBOOT_VERSION,
                                "sha256": hashlib.sha256(boot.read_bytes()).hexdigest()}})
    repo = conf.get("repo", "")
    credits = conf.get("credits", "")
    for key, val in (("RES", f"{name}'s data"), ("RES_JA", f"{name} のデータ"), ("NAME", name), ("REPO", repo),
                     ("REPO_SHORT", re.sub(r"^https?://", "", repo)), ("LICENSE", conf.get("licence", "MPL-2.0")),
                     ("CREDITS", " " + credits if credits else "")):
        html = html.replace("{{" + key + "}}", val)
    for mark, val in (("/*LIB*/", lib), ("/*META*/", meta), ("/*APP*/", "null")):
        html = one(html, "web/installer.html", mark, val)
    commit = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--short", "HEAD"], capture_output=True,
                            text=True).stdout.strip() or "?"
    built = datetime.datetime.now(datetime.timezone.utc).strftime("%-d %b %Y, %H:%M UTC")
    sha = hashlib.sha256(raw).hexdigest()
    fwbox = (f'<div class="fwbox" role="note" aria-label="The firmware in this page">'
             f'<p class="fwname">{name} {version}</p>'
             f'<p class="small">The firmware inside this page: built {built} from commit {commit}. Identity {product}, '
             f'{len(raw):,} bytes, SHA-256 <code>{sha[:16]}</code>…</p>'
             + ('<p style="margin-top:8px"><b>This build has not run on a real FM-1 yet.</b> Read out the whole flash with '
                '<a href="https://github.com/jvitkauskas/m-flasher">M-Flasher</a> first, and install it only on an FM-1 you are ready to recover.</p>'
                if HARDWARE_UNTESTED else '') + '</div>')
    html = one(html, "web/installer.html", "<h1>Install {{NAME}}</h1>".replace("{{NAME}}", name),
               f"<h1>Back up and install {name}</h1>\n  {fwbox}")
    html = one(html, "web/installer.html", "</style>", """  .fwbox { border: 2px solid var(--accent); border-radius: 10px; padding: 10px 14px; margin: 0 0 20px; }
  .fwbox p { margin: 0; }
  .fwbox .fwname { font-weight: 600; font-size: 18px; }
  .fwbox code { font-size: 12px; }
</style>""")
    html = one(html, "web/installer.html", f"<title>Install · {name}</title>", f"<title>Back up and install · {name}</title>")
    html = one(html, "web/installer.html", 'href="../"', f'href="{GUIDE}"')
    html = one(html, "web/installer.html", "<head>", "<head>\n" + embed_fetch({pkg_name: raw, boot_name: boot.read_bytes()}))
    if "../fonts/fonts.css" in html:
        html = re.sub(r'<link[^>]*\.\./fonts/fonts\.css[^>]*>', lambda m: fonts_inline(), html)
    left = re.findall(r"\{\{[A-Z_]+\}\}", html)
    if left:
        raise SystemExit(f"installer: not filled in: {sorted(set(left))}")

    # the backup page, as tools/make_site.py makes backup/index.html, into the installer as its first section
    html = with_backup(html, ms.tool_pages(APP, conf, {"NAME": name})["backup/index.html"])

    html = with_colors(html)
    html = with_controls(html)

    out.mkdir(parents=True, exist_ok=True)
    (out / INSTALLER).write_text(html, encoding="utf-8")
    if (out / OLD_BACKUP).exists():
        (out / OLD_BACKUP).unlink()
    print(f"installer {out / INSTALLER} ({len(html) // 1024} KB): {name} {version}, {product}, "
          f"sha256 {hashlib.sha256(raw).hexdigest()[:12]}")


if __name__ == "__main__":
    main()
