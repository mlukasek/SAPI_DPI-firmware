// The viewer of the page Files (2026-11-18): a text, hex, the CP/M directory of the disk images on the card (RAM
// disk, RMD-1, 8", 2MB, FDC) that are not in use. As web_files_ui.js:
//   node tools/web_eval.mjs 9333 "$(cat tools/hwtest/web_viewer_ui.js)"
(async () => {
  const out = [];
  const sleep = ms => new Promise(r => setTimeout(r, ms));
  const until = async (f, ms = 20000) => { const t = Date.now(); while (Date.now() - t < ms) { const v = f(); if (v) return v; await sleep(150); } return null; };
  const H = { 'X-DPI': '1' };
  const list = async d => (await (await fetch('/api/v1/files?dir=' + encodeURIComponent(d), { headers: H })).json()).files;
  const closeAll = () => document.querySelectorAll('.veil').forEach(v => v.remove());
  // a text
  openViewer('/CTIMNE.TXT', 'CTIMNE.TXT', 896);
  let pre = await until(() => document.querySelector('.dlg.view pre.vtext'));
  out.push('text: tab ' + document.querySelector('.dlg.view .vtabs .primary').textContent + ', "' + (pre ? pre.textContent.slice(0, 70).replace(/\n/g, '|') : '-') + '"');
  [...document.querySelectorAll('.dlg.view .vtabs button')].find(b => b.textContent === 'Hex').click();
  const hx = await until(() => document.querySelector('.dlg.view .hexv .hr'));
  out.push('hex: ' + (hx ? document.querySelectorAll('.dlg.view .hexv .hr').length + ' rows, first "' + hx.textContent.slice(0, 60) + '"' : '-'));
  out.push('pages: ' + document.querySelector('.dlg.view .vbar .sub').textContent);
  closeAll();
  // a CP/M text with ^Z from the image? a .MAC file on the card: find one
  // disk images: the RAM disk, RMD-1, an 8" diskette and a 2MB that are not in use
  const imgs = [['/ZRMD', 'A_1116C.BIN']];
  const rmd = (await list('/RMD')).find(f => !f.d && !f.u); if (rmd) imgs.push(['/RMD', rmd.n]);
  const pmd = await list('/PMD32');
  const e8 = pmd.find(f => !f.u && /\.8SD$/i.test(f.n)); if (e8) imgs.push(['/PMD32', e8.n]);
  const e2 = pmd.find(f => !f.u && /\.2MB$/i.test(f.n)); if (e2) imgs.push(['/PMD32', e2.n]);
  const fdc = (await list('/FDC')).find(f => !f.u && f.s === 256256); if (fdc) imgs.push(['/FDC', fdc.n]);
  for (const [d, n] of imgs) {
    const f = (await list(d)).find(x => x.n === n);
    openViewer(d + '/' + n, n, f.s);
    const tab = await until(() => [...document.querySelectorAll('.dlg.view .vtabs button')].find(b => /CP\/M/.test(b.textContent)));
    if (!tab) { out.push(n + ': no CP/M tab'); closeAll(); continue; }
    await sleep(500);
    tab.click();
    const done = await until(() => { const b = document.querySelector('.dlg.view .vbody'); return b && !/reading/.test(b.textContent) && b.textContent.length > 20 && b; });
    const rows = [...document.querySelectorAll('.dlg.view table.cpm tr')].slice(1).map(tr => [...tr.children].map(td => td.textContent).join(' '));
    out.push(n + ' (' + f.s + '): ' + (done ? done.querySelector('p').textContent : '?') + ' | ' + rows.slice(0, 6).join('; '));
    closeAll();
  }
  return out;
})()
