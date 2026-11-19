// The page Files in a headless Chrome (2026-11-18): drag a row onto a folder (move), select and Copy to (copy on the
// DPI), a file from the PC on the list and on a folder, a folder onto the path above. Works in /UITEST (made here;
// remove it afterwards). Chrome on the page from tools/web_proxy.py:
//   node tools/web_eval.mjs 9333 "$(cat tools/hwtest/web_files_ui.js)"
(async () => {
  const log = [], msgs = [];
  const sleep = ms => new Promise(r => setTimeout(r, ms));
  window.toast = (m, k) => msgs.push((k || '') + ': ' + m);
  const H = { 'X-DPI': '1' };
  const A = (p, o = {}) => fetch(p, { ...o, headers: H });
  const ls = async d => { const r = await A('/api/v1/files?dir=' + encodeURIComponent(d)); return r.ok ? (await r.json()).files.map(f => f.n + (f.d ? '/' : '')).sort() : null; };
  const until = async (f, ms = 15000) => { const t = Date.now(); while (Date.now() - t < ms) { const v = await f(); if (v) return v; await sleep(150); } return null; };
  // a folder to play in
  for (const p of ['/UITEST/sub/a.txt', '/UITEST/sub/b.txt', '/UITEST/a.txt', '/UITEST/b.txt', '/UITEST/c.txt', '/UITEST/sub'])
    await A('/api/v1/file?path=' + encodeURIComponent(p), { method: 'DELETE' });
  await A('/api/v1/mkdir?path=%2FUITEST', { method: 'POST' });
  await A('/api/v1/mkdir?path=%2FUITEST%2Fsub', { method: 'POST' });
  for (const n of ['a.txt', 'b.txt']) await A('/api/v1/file?path=%2FUITEST%2F' + n, { method: 'PUT', body: 'file ' + n, headers: { ...H } });
  location.hash = '#files/UITEST';
  const rowOf = n => [...document.querySelectorAll('table.files tr')].find(tr => tr.textContent.includes(n));
  await until(() => rowOf('a.txt') && rowOf('sub'));
  log.push('rows: ' + document.querySelectorAll('table.files tr').length + ', checkboxes: ' + document.querySelectorAll('input.ck').length);

  // 1. drag a.txt onto the folder sub: a move
  let dt = new DataTransfer();
  rowOf('a.txt').dispatchEvent(new DragEvent('dragstart', { bubbles: true, dataTransfer: dt }));
  const sub = rowOf('sub');
  sub.dispatchEvent(new DragEvent('dragover', { bubbles: true, cancelable: true, dataTransfer: dt }));
  log.push('drop target lit: ' + sub.classList.contains('dropto'));
  sub.dispatchEvent(new DragEvent('drop', { bubbles: true, cancelable: true, dataTransfer: dt }));
  log.push('after the move: here ' + JSON.stringify(await until(async () => { const l = await ls('/UITEST'); return l && !l.includes('a.txt') && l; })) +
           ', sub ' + JSON.stringify(await ls('/UITEST/sub')));

  // 2. select b.txt, Copy to ..., sub, Copy here
  await until(() => rowOf('b.txt') && !rowOf('a.txt'));
  const ck = rowOf('b.txt').querySelector('input.ck');
  ck.click();
  const bar = document.querySelector('.selbar');
  log.push('selection bar: ' + (bar.style.display !== 'none') + ' "' + bar.querySelector('b').textContent + '"');
  [...bar.querySelectorAll('button')].find(b => /Copy to|Kopírovat do/.test(b.textContent)).click();
  const dlgItem = await until(() => [...document.querySelectorAll('.dlg .files div')].find(d => d.textContent.startsWith('sub/')));
  dlgItem.click();
  await until(() => document.querySelector('.dlg .sub') && document.querySelector('.dlg .sub').textContent === '/UITEST/sub');
  [...document.querySelectorAll('.dlg footer button')].find(b => /Copy here|Kopírovat sem/.test(b.textContent)).click();
  log.push('after the copy: sub ' + JSON.stringify(await until(async () => { const l = await ls('/UITEST/sub'); return l && l.includes('b.txt') && l; })) +
           ', here ' + JSON.stringify(await ls('/UITEST')));

  // 3. a file from the PC dropped on the list (synthetic: no entries, the plain files)
  await sleep(800);
  dt = new DataTransfer();
  dt.items.add(new File(['from the PC'], 'c.txt'));
  const box = document.querySelector('table.files').parentElement;
  box.dispatchEvent(new DragEvent('dragover', { bubbles: true, cancelable: true, dataTransfer: dt }));
  box.dispatchEvent(new DragEvent('drop', { bubbles: true, cancelable: true, dataTransfer: dt }));
  log.push('after the drop from the PC: ' + JSON.stringify(await until(async () => { const l = await ls('/UITEST'); return l && l.includes('c.txt') && l; })));

  // 4. the same file dropped on the folder sub
  await until(() => rowOf('c.txt'));
  dt = new DataTransfer();
  dt.items.add(new File(['into sub'], 'd.txt'));
  rowOf('sub').dispatchEvent(new DragEvent('drop', { bubbles: true, cancelable: true, dataTransfer: dt }));
  log.push('dropped on the folder: sub ' + JSON.stringify(await until(async () => { const l = await ls('/UITEST/sub'); return l && l.includes('d.txt') && l; })));

  // 5. drag sub onto the path above (the root): a move of a folder; then back
  await sleep(600);
  dt = new DataTransfer();
  rowOf('sub').dispatchEvent(new DragEvent('dragstart', { bubbles: true, dataTransfer: dt }));
  const crumbRoot = document.querySelector('.crumbs a');
  crumbRoot.dispatchEvent(new DragEvent('drop', { bubbles: true, cancelable: true, dataTransfer: dt }));
  log.push('folder dropped on the root: ' + JSON.stringify(await until(async () => { const l = await ls('/'); return l && l.includes('sub/') && l.filter(n => n === 'sub/'); })));
  await A('/api/v1/rename?from=%2Fsub&to=%2FUITEST%2Fsub', { method: 'POST' });
  log.push('messages: ' + JSON.stringify(msgs));
  return log;
})()
