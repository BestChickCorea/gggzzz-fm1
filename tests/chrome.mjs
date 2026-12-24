// SPDX-License-Identifier: MPL-2.0
// Chrome for the page tests, by its own protocol: no package needed. CHROME=... says which browser.
import { spawn } from 'node:child_process';
import { readFileSync, existsSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

export const browser = typeof WebSocket !== 'undefined' && [process.env.CHROME, '/usr/bin/google-chrome', '/usr/bin/chromium', '/usr/bin/chromium-browser', '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'].find(x => x && existsSync(x));
export const wait = ms => new Promise(r => setTimeout(r, ms));
export const errors = [];                                      // what the pages threw
export async function start() {
  const dir = mkdtempSync(join(tmpdir(), 'gz-page-'));
  const chrome = spawn(browser, ['--headless=new', '--no-sandbox', '--disable-gpu', '--remote-debugging-port=0', `--user-data-dir=${dir}`, '--no-first-run', '--disable-component-update', '--disable-background-networking', 'about:blank'], { stdio: 'ignore' });
  process.on('exit', () => { chrome.kill(); try { rmSync(dir, { recursive: true, force: true }); } catch (_) {} });
  for (let i = 0; i < 100 && !existsSync(join(dir, 'DevToolsActivePort')); i++) await wait(100);
  const port = readFileSync(join(dir, 'DevToolsActivePort'), 'utf8').split('\n')[0];
  return async function tab() {
    const t = await (await fetch(`http://127.0.0.1:${port}/json/new?about:blank`, { method: 'PUT' })).json(), ws = new WebSocket(t.webSocketDebuggerUrl), waiting = new Map();
    await new Promise(r => { ws.onopen = r; });
    let n = 0;
    ws.onmessage = m => { const d = JSON.parse(m.data); if (d.id) { const w = waiting.get(d.id); waiting.delete(d.id); d.error ? w[1](new Error(d.error.message)) : w[0](d.result); } else if (d.method === 'Runtime.exceptionThrown') errors.push(d.params.exceptionDetails.exception?.description || d.params.exceptionDetails.text); };
    const send = (method, params = {}) => new Promise((a, b) => { waiting.set(++n, [a, b]); ws.send(JSON.stringify({ id: n, method, params })); });
    await send('Runtime.enable'); await send('Page.enable');
    const run = async (f, ...a) => { const r = await send('Runtime.evaluate', { expression: `(${f})(...${JSON.stringify(a)})`, awaitPromise: true, returnByValue: true }); if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text); return r.result.value; };
    const mouse = (type, x, y, more = {}) => send('Input.dispatchMouseEvent', { type, x, y, button: type === 'mouseMoved' && !more.buttons ? 'none' : 'left', clickCount: 1, ...more });
    const key = async (k, code = k) => { const p = { key: k, code, windowsVirtualKeyCode: { ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40, Tab: 9, ' ': 32, Enter: 13, End: 35, Home: 36 }[k] || 0 }; await send('Input.dispatchKeyEvent', { type: 'keyDown', ...p, ...(k === 'Enter' ? { text: '\r' } : {}) }); await send('Input.dispatchKeyEvent', { type: 'keyUp', ...p }); };
    return { send, run, mouse, key };
  }
}
