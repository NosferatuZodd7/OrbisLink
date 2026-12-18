'use strict';
// Exploration contact sheet: each direction at 512 (stand-in for 1024), 128,
// 48 and 16 px on dark and light. Usage: node explore.js <out.png> [id] [styles...]
const fs = require('fs');
const path = require('path');
const G = require('./galaxy');
const { buildSVG } = G;
const DEF = { geo: { ...G.GEO }, arm: { ...G.ARM } };
const PRESETS = fs.existsSync(path.join(__dirname, 'presets.json')) ? JSON.parse(fs.readFileSync(path.join(__dirname, 'presets.json'))) : {};
const { openRenderer, sheet } = require('./render');

(async () => {
  const out = path.resolve(process.argv[2] || 'explore.png');
  const id = process.argv[3] || 'orbislink';
  const styles = process.argv.slice(4).length ? process.argv.slice(4) : ['flat', 'depth', 'glass', 'duo'];
  const tmp = path.join(__dirname, 'work'); fs.mkdirSync(tmp, { recursive: true });
  const r = await openRenderer();
  const rows = [];
  for (const st of styles) {
    const [spec, preset] = st.split('@');
    const [style, ...flags] = spec.split('+');
    const pr = PRESETS[preset] || {};
    G.configure({ ...DEF.geo, ...(pr.geo || {}) }, { ...DEF.arm, ...(pr.arm || {}) });
    const cells = [];
    for (const n of (process.env.SIZES ? process.env.SIZES.split(',').map(Number) : [512, 128, 48, 16])) {
      const o = path.join(tmp, `${id}-${st}-${n}.png`);
      const small = flags.includes('xs') ? 2 : flags.includes('small') ? 1 : flags.includes('auto') ? (n <= 16 ? 2 : n <= 32 ? 1 : 0) : 0;
      const svg = buildSVG(id, { style, small, mono: flags.includes('mono') });
      await r.render(svg, n, o);
      cells.push({ file: o, size: n });
    }
    rows.push({ label: st, cells });
  }
  await r.close();
  sheet(rows, out, { zoom: 4 });
  console.log('wrote', out);
})().catch(e => { console.error(e); process.exit(1); });
