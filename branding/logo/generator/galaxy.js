'use strict';
// OrbisLink / OrbisLinkTV orb logo: a minimal vector galaxy.
//
// Design space: 1024 x 1024, orb centre (512, 512), radius 512.
// The galaxy lives in its own flat plane and is projected onto the orb with a
// tilt: axis ratio Q0 at the core, major axis rotated TILT degrees clockwise
// (top-left -> bottom-right). The ratio eases to 1 toward the rim so the
// galaxy fills the orb: the orb is the galaxy's own space-time.
//
// Content (deliberately reduced): five solid spiral arms, a glowing core with
// a black hole and its accretion ring, a handful of luminous points and a few
// 4-point sparkles, a thin glass rim. Nothing else.
//
// Geometry is identical for both apps; only the palette differs.

const C = 512, R = 512;
const TAU = Math.PI * 2;
const clamp = (x, a, b) => Math.max(a, Math.min(b, x));
const smooth = t => { t = clamp(t, 0, 1); return t * t * (3 - 2 * t); };
const f = x => (Math.round(x * 10) / 10).toString();

// ---------------------------------------------------------------------------
// Palettes. Arm roles: arms 2 and 4 = signature (they own the largest areas), 0, 1, 3 = neighbours.
// Each arm colour has [deep, base, light] for the optional depth treatment.
// ---------------------------------------------------------------------------
const PALETTES = {
  orbislink: {                         // signature azure #4fc3ff
    space: ['#0a1538', '#11245e'],     // rim, centre of the deep-space disc
    arms: [                            // index = arm; 2 and 4 carry the large areas
      ['#2a3fc4', '#3d5cf0', '#8ea2ff'],   // 0 cobalt / indigo   (right)
      ['#14a6b8', '#3fdfe0', '#a6fbf5'],   // 1 aqua              (lower right)
      ['#1f8fe0', '#4fc3ff', '#a8e6ff'],   // 2 azure, signature  (lower left)
      ['#5532d6', '#7c5cff', '#b9a6ff'],   // 3 violet            (left)
      ['#2aa7e8', '#4fc3ff', '#b5ecff']    // 4 azure, signature  (top)
    ],
    glow: '#4fc3ff', core: '#bfeeff', ring: '#f2fbff', hole: '#000000',
    stars: '#ffffff', starTint: '#bfeaff',
    mono: '#ffffff'
  },
  orbislinktv: {                       // signature pink #ff3d9e
    space: ['#1a0722', '#2e0c30'],
    arms: [
      ['#a01890', '#cc2aae', '#f08ade'],   // 0 magenta
      ['#e5605e', '#ff9a85', '#ffd2c4'],   // 1 peach
      ['#d81f7c', '#ff3d9e', '#ffa6d0'],   // 2 pink, signature
      ['#5f27c8', '#8a4dff', '#c5a8ff'],   // 3 purple / violet
      ['#e0287f', '#ff3d9e', '#ffb3d6']    // 4 pink, signature
    ],
    glow: '#ff3d9e', core: '#ffc6e2', ring: '#fff3f9', hole: '#000000',
    stars: '#ffffff', starTint: '#ffd0e6',
    mono: '#ffffff'
  }
};

// ---------------------------------------------------------------------------
// Tilt projection: plane (x, y) around 0 -> screen.
// ---------------------------------------------------------------------------
const GEO = {
  Q0: 0.42,            // axis ratio of the inner galaxy (strong, legible tilt)
  TILT: 32,            // degrees; major axis top-left -> bottom-right
  QR1: 350, QR2: 900   // plane radii over which the ratio eases toward 1 (0.75 at the rim)
};
function qAt(rho) { return GEO.Q0 + (1 - GEO.Q0) * smooth((rho - GEO.QR1) / (GEO.QR2 - GEO.QR1)); }
function T(p) {
  const rho = Math.hypot(p[0], p[1]), q = qAt(rho), a = GEO.TILT * Math.PI / 180;
  const u = p[0], v = p[1] * q;
  return [C + u * Math.cos(a) - v * Math.sin(a), C + u * Math.sin(a) + v * Math.cos(a)];
}
const polar = (r, t) => T([r * Math.cos(t), r * Math.sin(t)]);

// Smooth closed path through points (Catmull-Rom -> cubic Bezier).
function closedPath(pts) {
  const n = pts.length; let d = `M${f(pts[0][0])} ${f(pts[0][1])}`;
  for (let i = 0; i < n; i++) {
    const p0 = pts[(i - 1 + n) % n], p1 = pts[i], p2 = pts[(i + 1) % n], p3 = pts[(i + 2) % n];
    d += `C${f(p1[0] + (p2[0] - p0[0]) / 6)} ${f(p1[1] + (p2[1] - p0[1]) / 6)} ` +
         `${f(p2[0] - (p3[0] - p1[0]) / 6)} ${f(p2[1] - (p3[1] - p1[1]) / 6)} ${f(p2[0])} ${f(p2[1])}`;
  }
  return d + 'Z';
}
function planeCircle(rho, n = 72) {
  const pts = [];
  for (let i = 0; i < n; i++) pts.push(polar(rho, i / n * TAU));
  return closedPath(pts);
}

// ---------------------------------------------------------------------------
// Spiral arms. Centre line theta(r) = phase + F(r), with a variable pitch:
// open near the core (b = B_IN), flattening toward the rim (b = B_OUT) so the
// arms sweep along and hug the orb edge. F(r) = integral dr / (r b(r)).
// ---------------------------------------------------------------------------
const ARM = {
  N: 5,
  B_IN: 0.44, B_OUT: 0.18, BR1: 380, BR2: 700,
  RA: 40, RB: 760,       // centre-line extent (plane units); RB is past the rim
  H: 0.25,               // peak relative half-thickness of an arm
  PK: 0.72,              // where (0..1 along the arm, log radius) it is widest
  P_IN: 1.4, P_OUT: 1.0
};
const bAt = r => ARM.B_IN + (ARM.B_OUT - ARM.B_IN) * smooth((r - ARM.BR1) / (ARM.BR2 - ARM.BR1));
let F_TAB = null;
function buildFTable() {  // numeric integral of 1 / (r b(r)) in log radius
  const N = 2000, L0 = Math.log(4), L1 = Math.log(1200), dL = (L1 - L0) / N, th = new Float64Array(N + 1);
  for (let i = 1; i <= N; i++) {
    const ra = Math.exp(L0 + (i - 1) * dL), rb = Math.exp(L0 + i * dL);
    th[i] = th[i - 1] + dL * 0.5 * (1 / bAt(ra) + 1 / bAt(rb));
  }
  return { N, L0, dL, th };
}
F_TAB = buildFTable();
// Exploration hook: override geometry constants and rebuild the pitch table.
function configure(geo = {}, arm = {}) { Object.assign(GEO, geo); Object.assign(ARM, arm); F_TAB = buildFTable(); }
function Fr(r) {
  const { N, L0, dL, th } = F_TAB, x = clamp((Math.log(r) - L0) / dL, 0, N - 1e-9), i = Math.floor(x);
  return th[i] + (th[i + 1] - th[i]) * (x - i);
}
function envelope(u) {
  if (u <= 0 || u >= 1) return 0;
  return u < ARM.PK ? Math.pow(Math.sin(Math.PI / 2 * u / ARM.PK), ARM.P_IN)
                    : Math.pow(Math.sin(Math.PI / 2 * (1 - u) / (1 - ARM.PK)), ARM.P_OUT);
}
// Thickness is radial: inner edge r(1 - h_in), outer edge r(1 + h_out) at the
// same angle. Ratio 1 : 0.8 gives a blade with a fuller core-facing side.
// `band` = [a, b] picks a sub-band across the arm (0 = inner edge, 1 = outer).
function armPath(k, band = [0, 1], scaleH = 1) {
  const phase = k * TAU / ARM.N + ARM.ROT0;
  const n = 84, inner = [], outer = [];
  for (let i = 0; i <= n; i++) {
    const u = i / n, r = ARM.RA * Math.pow(ARM.RB / ARM.RA, u);
    const h = ARM.H * scaleH * envelope(u), th = phase + Fr(r) - Fr(ARM.RA);
    const e0 = -h * 1.0, e1 = h * 0.8;        // relative radial offsets of the edges
    const a = e0 + (e1 - e0) * band[0], b = e0 + (e1 - e0) * band[1];
    inner.push(polar(r * (1 + a), th));
    outer.push(polar(r * (1 + b), th));
  }
  return closedPath(inner.concat(outer.reverse()));
}
ARM.ROT0 = -0.8;   // chosen so the TV letters sit entirely on signature arm 2

// ---------------------------------------------------------------------------
// 4-point sparkle with concave sides.
// ---------------------------------------------------------------------------
function sparkle(x, y, L, w) {
  const q = p => `${f(p[0])} ${f(p[1])}`;
  const tip = i => [x + Math.cos(i * Math.PI / 2 - Math.PI / 2) * L, y + Math.sin(i * Math.PI / 2 - Math.PI / 2) * L];
  const cp = i => [x + Math.cos(i * Math.PI / 2 - Math.PI / 4) * w, y + Math.sin(i * Math.PI / 2 - Math.PI / 4) * w];
  let d = `M${q(tip(0))}`;
  for (let i = 0; i < 4; i++) d += `Q${q(cp(i))} ${q(tip(i + 1))}`;
  return d + 'Z';
}

// Luminous points: hand-placed in the dark lanes (plane radius, angle offset
// from an arm, size). Few and deliberate; the big ones are 4-point sparkles.
// Angle offset is measured from arm k's centre line (gap centre = +0.5 slot).
const STARS = [
  // [arm, plane r, gap fraction (0 = arm, 0.5 = middle of the lane), radius]
  [0, 300, 0.50, 5.5], [1, 250, 0.45, 4], [2, 420, 0.55, 4.5], [3, 360, 0.5, 5],
  [4, 470, 0.48, 3.5], [0, 470, 0.42, 3], [1, 430, 0.55, 3], [2, 230, 0.5, 3.5],
  [3, 520, 0.5, 3], [4, 300, 0.55, 3.5], [0, 395, 0.62, 2.5], [2, 340, 0.4, 2.5],
  [3, 250, 0.6, 2.5], [1, 340, 0.35, 2.5]
];
const SPARKLES = [
  // [arm, plane r, gap fraction, half length]
  [1, 380, 0.5, 26], [3, 450, 0.47, 20], [4, 390, 0.52, 15], [0, 520, 0.52, 13]
];
// Badge keep-out box (screen space), honoured by the luminous points in both apps.
const inBadge = (x, y, m = 0) => x > 633 - m && x < 847 + m && y > 701 - m && y < 823 + m;
function laneSpot(k, r, g) {
  const th = k * TAU / ARM.N + ARM.ROT0 + Fr(r) - Fr(ARM.RA) + g * TAU / ARM.N;
  return polar(r, th);
}

// ---------------------------------------------------------------------------
// TV badge: white rounded pill with the letters cut out (even-odd), in the
// same place as the reference badge. Refined: slightly larger, heavier
// letters, softer and lower shadow.
// ---------------------------------------------------------------------------
function badgePath(scale = 1) {
  const cx = 740, cy = 762;
  const s = scale, h = 122 * s, w = 214 * s, rr = h / 2, x0 = cx - w / 2, y0 = cy - h / 2;
  const lh = 64 * s, lt = 19 * s, ly = cy - lh / 2;
  const tW = 54 * s, vW = 62 * s, gap = 7 * s;
  const tx = cx - (tW + vW + gap) / 2, vx = tx + tW + gap;
  const sv = lt * 1.22;                      // horizontal stroke width of the V legs
  const P = (...pts) => 'M' + pts.map(p => `${f(p[0])} ${f(p[1])}`).join('L') + 'Z';
  const pill = `M${f(x0 + rr)} ${f(y0)}H${f(x0 + w - rr)}A${f(rr)} ${f(rr)} 0 0 1 ${f(x0 + w - rr)} ${f(y0 + h)}` +
               `H${f(x0 + rr)}A${f(rr)} ${f(rr)} 0 0 1 ${f(x0 + rr)} ${f(y0)}Z`;
  const T_ = P([tx, ly], [tx + tW, ly], [tx + tW, ly + lt], [tx + tW / 2 + lt / 2, ly + lt],
               [tx + tW / 2 + lt / 2, ly + lh], [tx + tW / 2 - lt / 2, ly + lh], [tx + tW / 2 - lt / 2, ly + lt], [tx, ly + lt]);
  const V_ = P([vx, ly], [vx + sv, ly], [vx + vW / 2, ly + lh - sv * 1.25], [vx + vW - sv, ly], [vx + vW, ly],
               [vx + vW / 2 + sv * 0.55, ly + lh], [vx + vW / 2 - sv * 0.55, ly + lh]);
  return pill + T_ + V_;
}

// ---------------------------------------------------------------------------
// Build the SVG.
//   opts.style : 'depth' (final) | 'flat' | 'glass' | 'duo'   (exploration)
//   opts.small : simplified hinting variant for 16-32 px
//   opts.mono  : single-colour silhouette (white on transparent)
//   opts.badge : draw the TV badge (default: id === 'orbislinktv')
//   opts.px    : width/height attribute
// ---------------------------------------------------------------------------
function buildSVG(id, opts = {}) {
  const P = PALETTES[id];
  if (!P) throw new Error('unknown id ' + id);
  // small: 0 = full detail, 1 = 24-32 px hinting variant, 2 = 16 px variant
  const style = opts.style || 'depth', small = Number(opts.small || 0), mono = !!opts.mono;
  const showBadge = opts.badge ?? (id === 'orbislinktv');
  const defs = [], L = [];
  const order = [1, 3, 0, 2, 4];          // draw order: signature arms on top

  if (mono) return monoSVG(id, opts);

  // --- deep space -----------------------------------------------------------
  defs.push(`<radialGradient id="space" cx="${C}" cy="${C}" r="${R}" gradientUnits="userSpaceOnUse">` +
            `<stop offset="0" stop-color="${P.space[1]}"/><stop offset="1" stop-color="${P.space[0]}"/></radialGradient>`);
  L.push(`<circle cx="${C}" cy="${C}" r="${R}" fill="url(#space)"/>`);

  // --- arms -------------------------------------------------------------------
  const H0 = small ? 1.08 : 1;
  if (style === 'duo') {
    const duo = [P.arms[0][1], P.arms[3][1], P.arms[0][1], P.arms[3][1], P.arms[0][0]];
    for (const k of order) L.push(`<path fill="${duo[k]}" d="${armPath(k, [0, 1], H0)}"/>`);
  } else if (style === 'flat') {
    for (const k of order) L.push(`<path fill="${P.arms[k][1]}" d="${armPath(k, [0, 1], H0)}"/>`);
  } else {
    // depth: per-arm radial ramp (lit by the core, deeper toward the rim) and
    // one flat light sliver on the core-facing edge. Near-flat, three tones max.
    P.arms.forEach((c, k) => {
      defs.push(`<radialGradient id="arm${k}" cx="${C}" cy="${C}" r="${R}" gradientUnits="userSpaceOnUse">` +
                `<stop offset="0.15" stop-color="${c[2]}"/><stop offset="0.5" stop-color="${c[1]}"/>` +
                `<stop offset="1" stop-color="${c[0]}"/></radialGradient>`);
    });
    for (const k of order) {
      const op = style === 'glass' ? ' fill-opacity="0.9"' : '';
      L.push(`<path fill="url(#arm${k})"${op} d="${armPath(k, [0, 1], H0)}"/>`);
      if (!small) L.push(`<path fill="${P.arms[k][2]}" fill-opacity="${style === 'glass' ? 0.4 : 0.5}" d="${armPath(k, [0, 0.3], H0)}"/>`);
      if (style === 'glass') L.push(`<path fill="none" stroke="#ffffff" stroke-opacity="0.35" stroke-width="2.5" d="${armPath(k, [0, 1], H0)}"/>`);
    }
  }

  // --- luminous points ----------------------------------------------------------
  if (!small) {
    const dots = STARS.map(([k, r, g, s]) => { const [x, y] = laneSpot(k, r, g); return inBadge(x, y, 24) ? '' : `<circle cx="${f(x)}" cy="${f(y)}" r="${s}"/>`; });
    L.push(`<g fill="${P.stars}">${dots.slice(0, 9).join('')}</g><g fill="${P.starTint}">${dots.slice(9).join('')}</g>`);
    defs.push(`<radialGradient id="halo"><stop offset="0" stop-color="${P.starTint}" stop-opacity="0.55"/>` +
              `<stop offset="1" stop-color="${P.starTint}" stop-opacity="0"/></radialGradient>`);
    for (const [k, r, g, Ls] of SPARKLES) {
      const [x, y] = laneSpot(k, r, g);
      if (inBadge(x, y, Ls + 16)) continue;
      L.push(`<circle cx="${f(x)}" cy="${f(y)}" r="${f(Ls * 0.8)}" fill="url(#halo)"/>` +
             `<path fill="${P.stars}" d="${sparkle(x, y, Ls, Ls * 0.1)}"/>`);
    }
  }

  // --- core: app-colour glow, bright tilted disc, black hole ------------------
  const a = GEO.TILT, q = GEO.Q0;
  const glowR = small ? 300 : 280;
  defs.push(`<radialGradient id="glow"><stop offset="0" stop-color="${P.core}" stop-opacity="1"/>` +
            `<stop offset="0.22" stop-color="${P.glow}" stop-opacity="0.95"/>` +
            `<stop offset="0.55" stop-color="${P.glow}" stop-opacity="0.32"/>` +
            `<stop offset="1" stop-color="${P.glow}" stop-opacity="0"/></radialGradient>`);
  L.push(`<ellipse rx="${glowR}" ry="${f(glowR * (q + 0.1))}" fill="url(#glow)" transform="translate(${C} ${C}) rotate(${a})"/>`);

  // Black hole: a tilted, stepped accretion disc (flat tones brightening
  // inward), a crisp round photon ring and the round shadow. Filled steps, not a
  // thin crossing band, so it never reads as a ringed planet.
  const hole = [50, 70, 84][small];
  const tr = `translate(${C} ${C}) rotate(${a})`;
  const steps = [[[150, P.glow, 0.85], [118, P.core, 1], [88, P.ring, 1]], [[150, P.glow, 1], [112, P.core, 1]], [[172, P.glow, 1], [132, P.core, 1]]][small];
  for (const [rx, col, op] of steps) {
    const ry = Math.max(rx * (q + 0.06), hole + 14);
    L.push(`<ellipse rx="${rx}" ry="${f(ry)}" fill="${col}"${op < 1 ? ` fill-opacity="${op}"` : ''} transform="${tr}"/>`);
  }
  L.push(`<circle cx="${C}" cy="${C}" r="${hole + [7, 10, 13][small]}" fill="${P.ring}"/>`);   // photon ring
  L.push(`<circle cx="${C}" cy="${C}" r="${hole}" fill="${P.hole}"/>`);

  // --- orb shading + glass rim ------------------------------------------------
  // A whisper of sphere: darker toward the lower-right edge, then a thin rim
  // line that catches light at the top-left.
  defs.push(`<radialGradient id="shade" cx="0.42" cy="0.38" r="0.68"><stop offset="0.7" stop-color="#000" stop-opacity="0"/>` +
            `<stop offset="1" stop-color="#000" stop-opacity="${style === 'glass' ? 0.35 : 0.16}"/></radialGradient>`);
  L.push(`<circle cx="${C}" cy="${C}" r="${R}" fill="url(#shade)"/>`);
  defs.push(`<linearGradient id="rim" x1="0.15" y1="0.08" x2="0.85" y2="0.92">` +
            `<stop offset="0" stop-color="#fff" stop-opacity="0.55"/><stop offset="0.45" stop-color="#fff" stop-opacity="0.12"/>` +
            `<stop offset="1" stop-color="#fff" stop-opacity="0.3"/></linearGradient>`);
  let rim = small ? '' : `<circle cx="${C}" cy="${C}" r="${R - 2.5}" fill="none" stroke="url(#rim)" stroke-width="3"/>`;
  if (style === 'glass') {
    // Liquid-Glass exploration: a broad soft specular crescent at the top-left
    defs.push(`<linearGradient id="spec" x1="0" y1="0" x2="0.6" y2="0.6"><stop offset="0" stop-color="#fff" stop-opacity="0.32"/>` +
              `<stop offset="1" stop-color="#fff" stop-opacity="0"/></linearGradient>`);
    rim += `<path fill="url(#spec)" fill-rule="evenodd" d="M${C} 14a498 498 0 1 0 0.1 0ZM${C + 30} 54a470 470 0 1 0 0.1 0Z"/>`;
  }

  // Everything in the galaxy layer is clipped to the orb circle.
  defs.push(`<clipPath id="orb"><circle cx="${C}" cy="${C}" r="${R}"/></clipPath>`);

  let badge = '';
  if (showBadge) {
    const bs = small ? 1.28 : 1;
    defs.push(`<filter id="bsh" x="-30%" y="-30%" width="160%" height="180%" color-interpolation-filters="sRGB">` +
              `<feDropShadow dx="0" dy="${small ? 4 : 6}" stdDeviation="${small ? 6 : 10}" flood-color="#000" flood-opacity="0.3"/></filter>`);
    badge = `<path filter="url(#bsh)" fill="#ffffff" fill-rule="evenodd" d="${badgePath(bs)}"/>`;
  }

  const px = opts.px || 1024;
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${px}" height="${px}" viewBox="0 0 1024 1024">` +
    `<defs>${defs.join('')}</defs><g clip-path="url(#orb)">${L.join('')}</g>${rim}${badge}</svg>`;
}

// ---------------------------------------------------------------------------
// Monochrome silhouette (Android 13+ themed icon, Apple tinted icon):
// one colour on transparent. Arms are solid; the black hole is a true hole
// framed by a thin round gap (photon ring); no strokes, no hairlines.
// ---------------------------------------------------------------------------
function monoSVG(id, opts = {}) {
  const P = PALETTES[id], col = P.mono;
  const a = GEO.TILT, q = GEO.Q0;
  const showBadge = opts.badge ?? (id === 'orbislinktv');
  const parts = [];
  for (let k = 0; k < ARM.N; k++) parts.push(`<path d="${armPath(k, [0, 1], 0.96)}"/>`);
  // solid core disc (tilted); the mask below carves the black hole and a thin
  // round gap that frames its photon ring
  parts.push(`<ellipse rx="175" ry="${f(175 * (q + 0.1))}" transform="translate(${C} ${C}) rotate(${a})"/>`);
  const mask = `<mask id="m" maskUnits="userSpaceOnUse" x="0" y="0" width="1024" height="1024">` +
    `<circle cx="${C}" cy="${C}" r="${R}" fill="#fff"/>` +
    `<circle cx="${C}" cy="${C}" r="92" fill="none" stroke="#000" stroke-width="14"/>` +   // gap around the photon ring
    `<circle cx="${C}" cy="${C}" r="62" fill="#000"/>` +                                         // the black hole itself
    (showBadge ? `<path fill="#000" d="${badgeOutline(26)}"/>` : '') +
    `</mask>`;
  let badge = '';
  if (showBadge) badge = `<path fill="${col}" fill-rule="evenodd" d="${badgePath(1)}"/>`;
  const px = opts.px || 1024;
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${px}" height="${px}" viewBox="0 0 1024 1024">` +
    `<defs>${mask}</defs><g fill="${col}" mask="url(#m)">${parts.join('')}</g>${badge}</svg>`;
}
// Pill outline grown by `m` (used to knock a clean gap around the mono badge).
function badgeOutline(m) {
  const cx = 740, cy = 762, h = 122 + 2 * m, w = 214 + 2 * m, rr = h / 2, x0 = cx - w / 2, y0 = cy - h / 2;
  return `M${f(x0 + rr)} ${f(y0)}H${f(x0 + w - rr)}A${f(rr)} ${f(rr)} 0 0 1 ${f(x0 + w - rr)} ${f(y0 + h)}` +
         `H${f(x0 + rr)}A${f(rr)} ${f(rr)} 0 0 1 ${f(x0 + rr)} ${f(y0)}Z`;
}

module.exports = { buildSVG, configure, PALETTES, GEO, ARM };
