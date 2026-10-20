// The Czech web page: every page in turn, the texts (and title, placeholder) without a Czech letter outside the
// skipped elements (I18N_SKIP: what the firmware says). Names, commands and Czech words without diacritics come too.
//   python tools/web_proxy.py --dpi http://192.168.1.173
//   chrome --headless=new --user-data-dir=<temp dir> --lang=cs-CZ --remote-debugging-port=9333 http://localhost:8099/
//   node tools/web_i18n_check.mjs 9333
const port = process.argv[2] || '9333';
const tabs = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
const page = tabs.find(t => t.type === 'page');
const ws = new WebSocket(page.webSocketDebuggerUrl);
let id = 0;
const pending = new Map();
ws.onmessage = m => { const d = JSON.parse(m.data); if (pending.has(d.id)) { pending.get(d.id)(d); pending.delete(d.id); } };
await new Promise(r => ws.onopen = r);
const send = (method, params = {}) => new Promise(r => { pending.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
const expr = `(async () => {
  localStorage.setItem('dpi.lang', 'cs');
  if (LANG !== 'cs') return 'the page was English: run it again';
  const sleep = ms => new Promise(r => setTimeout(r, ms));
  const out = [], seen = new Set();
  const english = s => /[A-Za-z]{3}/.test(s) && !/[áčďéěíňóřšťúůýž]/i.test(s);
  const collect = p => {
    const w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT | NodeFilter.SHOW_ELEMENT);
    for (let n = w.currentNode; n; n = w.nextNode()) {
      if (n.nodeType === 1) {
        if (n.closest(I18N_SKIP)) continue;
        for (const a of ['title', 'placeholder']) {
          const v = n.getAttribute(a);
          if (v && english(v) && !seen.has(a + v)) { seen.add(a + v); out.push(p + ' [' + a + '] ' + v); }
        }
        continue;
      }
      const e = n.parentElement, s = n.data.trim();
      if (e && !e.closest(I18N_SKIP) && s && english(s) && !seen.has(s)) { seen.add(s); out.push(p + ' ' + JSON.stringify(s)); }
    }
  };
  for (const p of PAGES.map(x => x.id).concat(['config/ini', 'config/log'])) {
    location.hash = p;
    await sleep(p === 'memory' ? 5000 : 3000);
    collect(p);
  }
  return out.join('\\n');
})()`;
const r = await send('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true, timeout: 300000 });
console.log(r.result?.result?.value ?? JSON.stringify(r));
ws.close();
