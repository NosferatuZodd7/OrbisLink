'use strict';
// Shared rendering helpers: native Chromium rasterisation of SVG strings,
// PNG chunk cleaning, and contact-sheet composition (ImageMagick).
const fs = require('fs');
const { execFileSync } = require('child_process');
const { chromium } = require('playwright');

const FONT = '/usr/share/fonts/opentype/inter/Inter-Medium.otf';

async function openRenderer() {
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 64, height: 64 }, deviceScaleFactor: 1 });
  // Render an SVG string natively at w x h px (transparent background).
  async function render(svg, n, out, h = n) {
    await page.setViewportSize({ width: n, height: h });
    const sized = svg.replace(/width="\d+" height="\d+"/, `width="${n}" height="${h}"`);
    await page.setContent(`<!doctype html><html><head><style>html,body{margin:0;padding:0;background:transparent}` +
      `svg{display:block}</style></head><body>${sized}</body></html>`);
    await page.screenshot({ path: out, omitBackground: true, clip: { x: 0, y: 0, width: n, height: h } });
    keepCritical(out);
  }
  return { render, close: () => browser.close() };
}

function pngChunks(file) {
  const b = fs.readFileSync(file), out = [];
  let o = 8;
  while (o < b.length) {
    const len = b.readUInt32BE(o);
    out.push(b.toString('ascii', o + 4, o + 8)); o += 12 + len;
  }
  return out;
}
// Drop every chunk except IHDR / IDAT / IEND.
function keepCritical(file) {
  const b = fs.readFileSync(file), parts = [b.subarray(0, 8)];
  let o = 8;
  while (o < b.length) {
    const len = b.readUInt32BE(o), type = b.toString('ascii', o + 4, o + 8);
    if (type === 'IHDR' || type === 'IDAT' || type === 'IEND') parts.push(b.subarray(o, o + 12 + len));
    o += 12 + len;
  }
  fs.writeFileSync(file, Buffer.concat(parts));
}
const im = (...a) => execFileSync('convert', a, { stdio: 'inherit' });

// Contact sheet.
//   rows: [{ label, cells: [{ file, size }] }]
//   bgs : backgrounds each cell is shown on (default dark + light)
//   zoom: cells <= 64 px are also shown magnified (nearest neighbour)
function sheet(rows, out, { bgs = ['#15161c', '#f2f2f7'], pad = 24, zoom = 0, title = '' } = {}) {
  const zoomed = s => zoom && s <= 64;
  const tileH = s => (zoomed(s) ? s * zoom : s);
  const tileW = s => (zoomed(s) ? s * zoom + s + 4 * pad : s + 2 * pad);
  const lab = rows.some(r => r.label) ? 44 : 0, head = title ? 64 : 0;
  const rowH = Math.max(...rows.map(r => Math.max(...r.cells.map(c => tileH(c.size))))) + 2 * pad;
  const width = Math.max(...rows.map(r => r.cells.reduce((w, c) => w + bgs.length * tileW(c.size), 0)));
  const H = head + rows.length * (rowH + lab);
  const a = ['-size', `${width}x${H}`, 'xc:#0b0c10', '-font', FONT];
  if (title) a.push('-fill', '#e8e8ee', '-pointsize', '30', '-annotate', `+${pad}+${head - 20}`, title);
  rows.forEach((r, ri) => {
    let x = 0;
    const y0 = head + ri * (rowH + lab);
    if (r.label) a.push('-fill', '#a9abb8', '-pointsize', '22', '-annotate', `+${pad}+${y0 + 30}`, r.label);
    const yt = y0 + lab;
    for (const c of r.cells) {
      for (const bg of bgs) {
        const showZoom = zoomed(c.size);
        const tw = showZoom ? c.size * zoom : c.size;
        const tW = tileW(c.size);
        a.push('(', '-size', `${tW}x${rowH}`, `xc:${bg}`, ')', '-geometry', `+${x}+${yt}`, '-composite');
        a.push(c.file, '-geometry', `+${x + pad}+${yt + Math.round((rowH - c.size) / 2)}`, '-composite');
        if (showZoom) {
          a.push('(', c.file, '-filter', 'point', '-resize', `${zoom * 100}%`, ')', '-geometry',
                 `+${x + 3 * pad + c.size}+${yt + Math.round((rowH - tw) / 2)}`, '-composite');
        }
        x += tW;
      }
    }
  });
  im(...a, '-strip', `PNG24:${out}`);
  keepCritical(out);
}

module.exports = { openRenderer, pngChunks, keepCritical, sheet, im };
