// SPDX-License-Identifier: MPL-2.0
// The firmware itself in place of an FM-1 (the emulator's app.wasm): a link for web/control/gz.js, for the tests and
// for `server.mjs --sim app.wasm`. Time passes only in run(ms), unless started with { live: true }.
import { readFileSync } from 'node:fs';

export function simLink(path, { live = false } = {}) {
  let mem = null, ms = 0;
  const wasi = {
    clock_time_get: (id, p, out) => { new DataView(mem.buffer).setBigUint64(out, BigInt(Math.round(ms)) * 1000000n, true); return 0; },
    fd_write: (fd, iov, n, out) => { new DataView(mem.buffer).setUint32(out, 0, true); return 0; },
    proc_exit: () => {},
  };
  const stub = new Proxy(wasi, { get: (t, k) => (k in t ? t[k] : () => 0) });
  const inst = new WebAssembly.Instance(new WebAssembly.Module(readFileSync(path)), { wasi_snapshot_preview1: stub, env: new Proxy({}, { get: () => () => 0 }) });
  const ex = inst.exports; mem = ex.memory;
  if (ex._initialize) ex._initialize();
  ex.web_master(2800); ex.web_buttons(0); ex.web_boot();
  const link = {
    ex, onmessage: null, sent: 0,
    peak: 0,
    run(t) {
      for (const end = ms + t; ms < end; ms += 128 / 44.1) {
        ex.web_render(128);
        for (const v of new Float32Array(mem.buffer, ex.web_out_l(), 128)) if (Math.abs(v) > link.peak) link.peak = Math.abs(v);
      }
      link.drain();
    },
    drain() {
      const n = ex.web_sx_out_len();
      if (!n) return;
      const all = new Uint8Array(mem.buffer, ex.web_sx_out_buf(), n).slice();
      ex.web_sx_out_clear();
      for (let a = 0, i = 0; i < all.length; i++) { if (all[i] === 0xF0) a = i; if (all[i] === 0xF7) { const f = all.slice(a, i + 1); queueMicrotask(() => link.onmessage && link.onmessage(f)); } }
    },
    send(bytes) {
      link.sent++;
      new Uint8Array(mem.buffer, ex.web_sx_in_buf(), bytes.length).set(bytes);
      if (ex.web_sx_in(bytes.length) < 0) throw new Error('not a frame');
      link.drain();
    },
    close() { clearInterval(link.timer); },
  };
  link.run(500);
  if (live) { link.timer = setInterval(() => link.run(20), 20); link.timer.unref(); }
  return link;
}
