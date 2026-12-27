// Every tab of the viewer for every image on the page Disks & tape: the window stays on the screen (2026-12-27: in
// Firefox a long run of bytes without a break, as UTF-8, moved it 20000 px to the right). Run it in both browsers:
//   node tools/web_eval.mjs 9333 "$(cat tools/hwtest/web_viewer_tabs.js)"          (Chrome, the page open on #media)
//   node tools/web_eval_ff.mjs 9444 http://dpi.local/#media "$(cat tools/hwtest/web_viewer_tabs.js)"
(async () => {
  const out = [];
  let bad = 0;
  const sleep = ms => new Promise(r => setTimeout(r, ms));
  const until = async (f, ms = 15000) => { const t = Date.now(); while (Date.now() - t < ms) { const v = f(); if (v) return v; await sleep(150); } return null; };
  const eyes = () => [...document.querySelectorAll('.drive .acts button.ic')];
  await until(() => eyes().length);
  for (let k = 0; k < eyes().length; k++) {
    const name = eyes()[k].closest('.drive').querySelector('.img').textContent;
    eyes()[k].click();
    const tabs = () => [...document.querySelectorAll('.dlg.view .vbar .vtabs button')];
    await until(() => tabs().length && document.querySelector('.dlg.view .vbar .vtabs .primary'));
    for (let t = 0; t < tabs().length; t++) {
      const label = tabs()[t].textContent;
      tabs()[t].click();
      await sleep(300);
      const r = document.querySelector('.dlg.view').getBoundingClientRect();
      const ok = r.left >= 0 && r.top >= 0 && r.right <= innerWidth + 1 && r.bottom <= innerHeight + 1;
      if (!ok) bad++;
      out.push((ok ? 'PASS ' : 'FAIL ') + name + ', ' + label + ': x ' + Math.round(r.left) + ' to ' + Math.round(r.right) + ' of ' + innerWidth);
    }
    document.querySelectorAll('.veil').forEach(v => v.remove());
  }
  out.push(out.length + ' views, ' + bad + ' off the screen');
  return out;
})()
