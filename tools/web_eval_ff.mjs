// As tools/web_eval.mjs, in Firefox: JavaScript on a page of the DPI in a headless Firefox (WebDriver BiDi), the result
// printed. Firefox lays some things out in another way than Chrome (2026-12-27: the viewer left the screen).
//   firefox --headless --no-remote --profile <temp dir> --remote-debugging-port 9444 about:blank
//   node tools/web_eval_ff.mjs 9444 http://dpi.local/#media "$(cat tools/hwtest/web_viewer_tabs.js)"
const [port, url, expr] = process.argv.slice(2);
const ws = new WebSocket(`ws://127.0.0.1:${port}/session`);
let id = 0;
const pending = new Map(), errors = [];
ws.onmessage = m => {
  const d = JSON.parse(m.data);
  if (pending.has(d.id)) { pending.get(d.id)(d); pending.delete(d.id); }
  if (d.method === 'log.entryAdded' && d.params.level === 'error') errors.push(d.params.text);
};
await new Promise((r, x) => { ws.onopen = r; ws.onerror = () => x(new Error('no Firefox on port ' + port)); });
const send = (method, params = {}) => new Promise(r => { pending.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
await send('session.new', { capabilities: {} });
const { context } = (await send('browsingContext.getTree')).result.contexts[0];
await send('session.subscribe', { events: ['log.entryAdded'] });
await send('browsingContext.setViewport', { context, viewport: { width: 1280, height: 860 } });
await send('browsingContext.navigate', { context, url: 'about:blank', wait: 'complete' });   // else the same address with a # stays the old page
await send('browsingContext.navigate', { context, url, wait: 'complete' });
const r = await send('script.evaluate', { expression: `(async () => JSON.stringify(await (${expr.trim().replace(/;$/, '')})))()`,
  target: { context }, awaitPromise: true });
const v = r.result?.type === 'success' ? r.result.result.value : undefined;
console.log(v === undefined ? JSON.stringify(r, null, 1) : JSON.stringify(JSON.parse(v), null, 1));
if (errors.length) console.log('errors of the page:', errors.slice(0, 5));
await send('session.end');
ws.close();
