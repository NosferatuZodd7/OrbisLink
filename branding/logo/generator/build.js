#!/usr/bin/env node
'use strict';
// One-command deterministic build of every deliverable in ../ (the final/ folder):
//
//   node generator/build.js
//
// 1. master SVGs (orbislink.svg, orbislinktv.svg) + small-size hinting
//    variants (variants/*-small.svg for 24-32 px, variants/*-xs.svg for 16 px)
// 2. PNGs rendered natively by Chromium at every size (no resampling)
// 3. ICO files (16/24/32/48/64/128/256) assembled from those PNGs
// 4. monochrome silhouettes (SVG + 432/108 PNG) and their adaptive layouts
// 5. Android adaptive-icon foreground for OrbisLinkTV (108 canvas, 66 safe zone)
// 6. contact sheets: final_sheet, final_small, final_variants, exploration
// 7. PNG chunk audit: every PNG must contain only IHDR, IDAT, IEND
//
// No randomness is used anywhere; geometry is pure math from fixed constants.
const fs = require('fs');
const path = require('path');
const { execFileSync } = require('child_process');
const G = require('./galaxy');
const { openRenderer, pngChunks, keepCritical, sheet } = require('./render');

const OUT = path.resolve(__dirname, '..');
const WORK = path.join(__dirname, 'build');
const VAR = path.join(OUT, 'variants');
const IDS = ['orbislink', 'orbislinktv'];
const SIZES = [4096, 2048, 1024, 512, 256, 192, 128, 96, 64, 48, 32, 24, 16];
const ICO_SIZES = [16, 24, 32, 48, 64, 128, 256];
const DEF = { geo: { ...G.GEO }, arm: { ...G.ARM } };
const PRESETS = JSON.parse(fs.readFileSync(path.join(__dirname, 'presets.json'), 'utf8'));

// Which drawing a pixel size uses: full detail >= 48, hinted variants below.
const levelFor = n => (n <= 16 ? 2 : n <= 32 ? 1 : 0);
const p = (...a) => path.join(...a);
const write = (f, s) => fs.writeFileSync(f, s);

// Place a 1024-space drawing into Android's 108 x 108 adaptive canvas with the
// orb filling the 66-unit safe-zone circle (centred at 54, 54).
function adaptive(svg1024) {
  const inner = svg1024.replace(/^<svg[^>]*>/, '').replace(/<\/svg>$/, '');
  const s = 66 / 1024, o = (108 - 66) / 2;
  return `<svg xmlns="http://www.w3.org/2000/svg" width="108" height="108" viewBox="0 0 108 108">` +
         `<g transform="translate(${o} ${o}) scale(${s})">${inner}</g></svg>`;
}

(async () => {
  fs.mkdirSync(WORK, { recursive: true });
  fs.mkdirSync(VAR, { recursive: true });
  const R = await openRenderer();
  G.configure(DEF.geo, DEF.arm);

  for (const id of IDS) {
    // --- masters and variants
    const master = G.buildSVG(id);
    write(p(OUT, `${id}.svg`), master);
    write(p(VAR, `${id}-small.svg`), G.buildSVG(id, { small: 1 }));
    write(p(VAR, `${id}-xs.svg`), G.buildSVG(id, { small: 2 }));
    // --- PNG sizes, each rendered natively
    for (const n of SIZES) {
      await R.render(G.buildSVG(id, { small: levelFor(n) }), n, p(OUT, `${id}-logo-${n}.png`));
    }
    // --- ICO
    execFileSync('convert', [...ICO_SIZES.map(n => p(OUT, `${id}-logo-${n}.png`)), p(OUT, `${id}.ico`)]);
    // --- monochrome
    const mono = G.buildSVG(id, { mono: true });
    write(p(OUT, `${id}-mono.svg`), mono);
    for (const n of [432, 108]) await R.render(mono, n, p(OUT, `${id}-mono-${n}.png`));
    const monoA = adaptive(mono);
    write(p(VAR, `${id}-mono-adaptive.svg`), monoA);
    await R.render(monoA, 432, p(VAR, `${id}-mono-adaptive-432.png`));
    console.log(`${id}: svg ${(master.length / 1024).toFixed(1)} KB, mono ${(mono.length / 1024).toFixed(1)} KB`);
  }

  // --- Android adaptive foreground (TV app)
  const fg = adaptive(G.buildSVG('orbislinktv'));
  write(p(OUT, 'orbislinktv-adaptive-foreground.svg'), fg);
  await R.render(fg, 432, p(OUT, 'orbislinktv-adaptive-foreground-432.png'));

  // --- sheets ----------------------------------------------------------------
  // final_sheet: both logos at 1024 on dark and light
  sheet([{ label: 'OrbisLink', cells: [{ file: p(OUT, 'orbislink-logo-1024.png'), size: 1024 }] },
         { label: 'OrbisLinkTV', cells: [{ file: p(OUT, 'orbislinktv-logo-1024.png'), size: 1024 }] }],
        p(OUT, 'final_sheet.png'), { pad: 48, title: 'OrbisLink / OrbisLinkTV, 1024 px on #15161c and #f2f2f7' });
  // final_small: 256..16 at 1:1, plus 4x magnified 64/48/32/16 for judging pixels
  const smallSizes = [256, 128, 64, 48, 32, 16];
  sheet(IDS.map(id => ({ label: id, cells: smallSizes.map(n => ({ file: p(OUT, `${id}-logo-${n}.png`), size: n })) })),
        p(OUT, 'final_small.png'), { zoom: 4, title: 'Native renders 256 / 128 / 64 / 48 / 32 / 16 px (small ones also at 4x, nearest neighbour)' });

  // final_variants: monochrome on dark and on a themed tint, adaptive foreground
  // under circle and squircle masks with the 66/108 safe zone outlined
  {
    const tint = '#2d3a63';
    const masked = [];
    for (const [shape, clip] of [['circle', '<circle cx="54" cy="54" r="54"/>'],
                                 ['squircle', '<rect x="0" y="0" width="108" height="108" rx="30"/>']]) {
      const fgInner = fg.replace(/^<svg[^>]*>/, '').replace(/<\/svg>$/, '');
      const s = `<svg xmlns="http://www.w3.org/2000/svg" width="108" height="108" viewBox="0 0 108 108">` +
        `<defs><clipPath id="adm">${clip}</clipPath></defs><g clip-path="url(#adm)"><rect width="108" height="108" fill="#1b1030"/>${fgInner}</g>` +
        `<circle cx="54" cy="54" r="33" fill="none" stroke="#ffffff" stroke-opacity="0.55" stroke-width="0.4" stroke-dasharray="1.5 1.5"/></svg>`;
      const f = p(WORK, `adaptive-${shape}.png`);
      await R.render(s, 432, f);
      masked.push({ file: f, size: 432 });
    }
    sheet([
      { label: 'Monochrome silhouettes (white on transparent) on dark and on a themed tint', cells: IDS.map(id => ({ file: p(OUT, `${id}-mono-432.png`), size: 432 })) },
      { label: 'Monochrome at 108 px', cells: IDS.map(id => ({ file: p(OUT, `${id}-mono-108.png`), size: 108 })) },
      { label: 'OrbisLinkTV adaptive foreground (dashed: 66/108 safe zone), circle and squircle masks', cells: masked }
    ], p(OUT, 'final_variants.png'), { bgs: ['#15161c', tint], title: 'Themed / adaptive variants' });
  }

  // exploration: the directions that were compared
  {
    const rows = [
      ['early', 'depth', 'A. First sketch: thin arms, tight winding (reads as stripes, weak tilt)'],
      ['stripes', 'depth', 'B. Stronger tilt, flattened outer pitch (better tilt, still a candy-stripe rhythm)'],
      ['wide', 'depth', 'C. Wide open arms (bold, but lanes vanish and the 5 arms stop reading)'],
      [null, 'flat', 'D. Final geometry, pure flat (clean, slightly lifeless)'],
      [null, 'glass', 'E. Liquid-Glass translucency and specular crescent (too heavy for the brief)'],
      [null, 'duo', 'F. Duotone (too restrained, loses the signature azure)'],
      [null, 'depth', 'G. CHOSEN: final geometry, flat tones + one soft light ramp per arm']
    ];
    const out = [];
    for (const [pre, style, label] of rows) {
      const pr = pre ? PRESETS[pre] : {};
      G.configure({ ...DEF.geo, ...(pr.geo || {}) }, { ...DEF.arm, ...(pr.arm || {}) });
      const cells = [];
      for (const id of IDS) {
        for (const n of [512, 48, 16]) {
          const f = p(WORK, `x-${pre || 'final'}-${style}-${id}-${n}.png`);
          await R.render(G.buildSVG(id, { style, small: style === 'depth' && !pre ? levelFor(n) : 0 }), n, f);
          cells.push({ file: f, size: n });
        }
      }
      out.push({ label, cells });
    }
    G.configure(DEF.geo, DEF.arm);
    sheet(out, p(OUT, 'exploration.png'), { zoom: 3, title: 'Exploration: 512 / 48 / 16 px, OrbisLink then OrbisLinkTV, each on dark and light' });
  }
  await R.close();

  // --- chunk audit ---------------------------------------------------------------
  const pngs = [];
  const walk = d => { for (const e of fs.readdirSync(d, { withFileTypes: true })) {
    const f = p(d, e.name);
    if (e.isDirectory()) { if (e.name !== 'generator') walk(f); } else if (f.endsWith('.png')) pngs.push(f);
  } };
  walk(OUT);
  let bad = 0;
  for (const f of pngs.sort()) {
    keepCritical(f);
    const ch = [...new Set(pngChunks(f))];
    if (!ch.every(t => ['IHDR', 'IDAT', 'IEND'].includes(t))) { bad++; console.log('BAD', f, ch.join(',')); }
  }
  console.log(`chunk audit: ${pngs.length} PNGs, ${bad} with extra chunks`);
  if (bad) process.exitCode = 1;
})().catch(e => { console.error(e); process.exit(1); });
