// Run JavaScript on the DPI web page in a headless Chrome over the DevTools protocol and print the result:
// the page's own functions can be tried without clicking (2026-10-17: download/upload of the RAM disk).
//   chrome --headless=new --user-data-dir=<temp dir> --remote-debugging-port=9333 http://dpi.local/#media
//   node tools/web_eval.mjs 9333 "(async () => { window.toast = (m, k) => console.log(m); ... })()"
// Overwrite toast to collect the messages and HTMLAnchorElement.prototype.click so that nothing is saved.
const [port, expr] = process.argv.slice(2);
const tabs = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
const page = tabs.find(t => t.type === 'page');
const ws = new WebSocket(page.webSocketDebuggerUrl);
let id = 0;
const pending = new Map();
ws.onmessage = m => { const d = JSON.parse(m.data); if (pending.has(d.id)) { pending.get(d.id)(d); pending.delete(d.id); } };
await new Promise(r => ws.onopen = r);
const send = (method, params = {}) => new Promise(r => { pending.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
const r = await send('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true, timeout: 120000 });
console.log(JSON.stringify(r.result?.result?.value ?? r.result ?? r, null, 1));
ws.close();
