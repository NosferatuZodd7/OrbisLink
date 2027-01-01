// SPDX-License-Identifier: AGPL-3.0-or-later
//
// "Orbit": the scene behind the Orbit theme, drawn by OrbitBackground.qml.
//
// An invisible link orb, known only by its light, with satellites leaving
// trails of light around it that now and then link to each other; a crown of
// crystal rods in a pinwheel, swept by a wave of light. Every CYCLE seconds
// the satellites gather into one tilted ring, turn as one and scatter back;
// twice a cycle their trails shrink and they flare. Plain 2D canvas with its
// own 3D maths (about 90 polygons a frame), every colour from the palette.
//
// A port of the reference prototype (orbit.html, the same code the TV's
// video is made from): the same seeded random numbers, so the same scene, and
// each frame a pure function of the time t. Its soft filter (a quarter-size
// copy laid back over the frame) is OrbitBackground's MultiEffect here.
// An ECMAScript module, so the tests load it into a QJSEngine as it is.

export const PALETTES = {
    indigo: {
        bgInner: '#2a2152', bgOuter: '#06050d',
        rod: [78, 92, 215], rodEdge: [175, 190, 255],
        highlight: [90, 215, 255], dot: [238, 246, 255], glow: [140, 180, 255],
        crystal: [190, 185, 255], star: [200, 210, 255], wire: [150, 175, 255]
    },
    // Neutral greys with a cool highlight: no warm hue (Orbis graphite).
    graphite: {
        bgInner: '#1a1d23', bgOuter: '#0a0b0e',
        rod: [158, 188, 216], rodEdge: [210, 225, 240],
        highlight: [120, 205, 245], dot: [237, 239, 243], glow: [150, 190, 232],
        crystal: [237, 239, 243], star: [237, 239, 243], wire: [154, 161, 174]
    },
    // The three themes with a look of their own (the launch stage's still).
    tactical: {
        bgInner: '#1c0d08', bgOuter: '#060405',
        rod: [178, 88, 26], rodEdge: [255, 176, 96],
        highlight: [240, 135, 36], dot: [255, 243, 228], glow: [240, 135, 36],
        crystal: [244, 200, 150], star: [244, 232, 220], wire: [245, 154, 62]
    },
    ember: {
        bgInner: '#1a130e', bgOuter: '#0b0a09',
        rod: [150, 94, 36], rodEdge: [255, 208, 122],
        highlight: [255, 155, 56], dot: [255, 244, 214], glow: [216, 138, 50],
        crystal: [232, 196, 140], star: [232, 226, 216], wire: [216, 138, 50]
    },
    bloom: {
        bgInner: '#1b0e15', bgOuter: '#0b090b',
        rod: [150, 42, 80], rodEdge: [255, 170, 194],
        highlight: [242, 120, 159], dot: [255, 232, 238], glow: [224, 102, 142],
        crystal: [240, 184, 204], star: [239, 228, 232], wire: [224, 102, 142]
    }
};

export const CYCLE = 16; // the ring and the flares repeat every CYCLE seconds (= the TV video's length)

// The frame shown when the animation never ran (Off from the start): the
// loop's first frame, the same picture as the TV's still.
export const STILL = { t: 0, loop: true };

// How many frames a second to draw: 0 holds one frame. Off, a Remote Play
// session, or a window that cannot be seen stop it; Reduced is 15.
export function frameRate(setting, streaming, minimised, hidden) {
    if (setting === 'off' || streaming || minimised || hidden)
        return 0;
    return setting === 'reduced' ? 15 : 30;
}

// Loop mode: every frequency snapped to a whole number of turns per CYCLE and
// no entry fade, so frame CYCLE is frame 0 again. Set by render() per frame.
let LOOP = 0;
const clamp = (x, a, b) => Math.min(b, Math.max(a, x));
const ease = x => { x = clamp(x, 0, 1); return x * x * (3 - 2 * x); };
const qf = f => LOOP ? Math.sign(f) * Math.max(1, Math.round(Math.abs(f) * LOOP / (2 * Math.PI))) * 2 * Math.PI / LOOP : f;
const intro = x => LOOP ? 1 : ease(x);
const mod = (x, p) => ((x % p) + p) % p;

// Small seeded random so every run (and every port) draws the same scene.
export function rng(seed) { let s = seed >>> 0; return () => ((s = (s * 1664525 + 1013904223) >>> 0) / 4294967296); }
const R = rng(7);

const rgba = (c, a) => `rgba(${clamp(c[0]|0, 0, 255)},${clamp(c[1]|0, 0, 255)},${clamp(c[2]|0, 0, 255)},${clamp(a, 0, 1).toFixed(3)})`;

// ---- vector maths
const add = (a, b) => [a[0]+b[0], a[1]+b[1], a[2]+b[2]];
const sub = (a, b) => [a[0]-b[0], a[1]-b[1], a[2]-b[2]];
const mul = (a, k) => [a[0]*k, a[1]*k, a[2]*k];
const dot = (a, b) => a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
const cross = (a, b) => [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]];
const mix = (a, b, k) => [a[0]+(b[0]-a[0])*k, a[1]+(b[1]-a[1])*k, a[2]+(b[2]-a[2])*k];
const norm = a => { const l = Math.hypot(a[0], a[1], a[2]) || 1; return [a[0]/l, a[1]/l, a[2]/l]; };
function rotAxis(v, axis, ang) { // Rodrigues
    const k = norm(axis), c = Math.cos(ang), s = Math.sin(ang);
    return add(add(mul(v, c), mul(cross(k, v), s)), mul(k, dot(k, v) * (1 - c)));
}
const rotX = (v, a) => [v[0], v[1]*Math.cos(a) - v[2]*Math.sin(a), v[1]*Math.sin(a) + v[2]*Math.cos(a)];
const rotY = (v, a) => [v[0]*Math.cos(a) + v[2]*Math.sin(a), v[1], -v[0]*Math.sin(a) + v[2]*Math.cos(a)];
const rotZ = (v, a) => [v[0]*Math.cos(a) - v[1]*Math.sin(a), v[0]*Math.sin(a) + v[1]*Math.cos(a), v[2]];

// ---- scene description (fixed, seeded; drawn in this order from R)
export const RODS = [];
for (let i = 0; i < 15; i++) {
    RODS.push({
        a: (i / 15) * Math.PI * 2 + (R() - 0.5) * 0.18,
        len: 0.9 + R() * 1.45,
        w: 0.1 + R() * 0.06,
        r0: 1.45 + R() * 0.2,
        z: (R() - 0.5) * 0.5,
        lift: (R() - 0.5) * 0.35,
        delay: i * 0.07
    });
}
const ROD_TWIST = 0.55; // rods lean off the radius: a pinwheel, not a sunburst
const ORBITS = [
    { axis: [0.25, 1, 0.1],  speed: 0.95, n: 4 },
    { axis: [1, 0.35, 0.4],  speed: -0.75, n: 4 },
    { axis: [0.2, -0.3, 1],  speed: 1.15, n: 3 }
];
export const STARS = Array.from({ length: 150 }, () => ({ x: R(), y: R(), s: 0.4 + R() * 1.1, p: R() * 6.28, f: 0.4 + R() * 1.2 }));

let W = 960, H = 540, ctx = null, PALETTE = PALETTES.graphite;

// ---- camera: sums of slow sines with unrelated periods, so it keeps changing
// direction yet any frame is a pure function of t.
export function camera(t) {
    const spin = 0.9 * Math.sin(t * qf(0.31)) + 0.45 * Math.sin(t * qf(0.53) + 2.0) + 0.2 * Math.sin(t * qf(0.83) + 4.0);
    const tilt = 0.9 + 0.22 * Math.sin(t * qf(0.41) + 1.0) + 0.08 * Math.sin(t * qf(0.71));
    const yaw = 0.28 * Math.sin(t * qf(0.37) + 0.5) + 0.1 * Math.sin(t * qf(0.67) + 3.0);
    return { tilt, spin, yaw };
}
const view = (v, cam) => rotY(rotX(rotZ(v, cam.spin), cam.tilt), cam.yaw);
const unit = () => Math.min(W / 16, H / 9);
function project(v, cam) {
    const p = view(v, cam);
    const D = 6.6, F = 6.0;
    const s = F / (D + p[2]);
    const scale = unit();
    return { x: W * 0.5 + p[0] * s * scale * 2.1, y: H * 0.5 - p[1] * s * scale * 2.1, z: p[2], s, p };
}

// ---- drawing helpers
function glow(x, y, r, c, a) {
    const g = ctx.createRadialGradient(x, y, 0, x, y, r);
    g.addColorStop(0, rgba(c, a)); g.addColorStop(0.35, rgba(c, a * 0.35)); g.addColorStop(1, rgba(c, 0));
    ctx.fillStyle = g; ctx.beginPath(); ctx.arc(x, y, r, 0, 6.2832); ctx.fill();
}
function polyPath(pts) { ctx.beginPath(); pts.forEach((q, i) => i ? ctx.lineTo(q.x, q.y) : ctx.moveTo(q.x, q.y)); ctx.closePath(); }

const LIGHT = norm([-0.5, 0.7, -0.6]);
const HALF = norm(add(LIGHT, [0, 0, -1])); // light + view direction, for the specular glint

function addFace(list, verts, cam, colour, alpha, opts) {
    opts = opts || {};
    const pts = verts.map(v => project(v, cam));
    let n = norm(cross(sub(verts[1], verts[0]), sub(verts[2], verts[0])));
    const fc = mul(verts.reduce(add, [0, 0, 0]), 1 / verts.length);
    if (opts.c && dot(n, sub(fc, opts.c)) < 0) n = mul(n, -1); // outward normal whatever the winding
    const nr = view(n, cam);
    const facing = nr[2] < 0;
    const lit = clamp(0.5 + 0.5 * dot(nr, LIGHT), 0, 1);
    const spec = Math.pow(Math.max(0, dot(nr, HALF)), 18);
    const z = pts.reduce((s, q) => s + q.z, 0) / pts.length;
    list.push({ pts, z, facing, lit, spec, colour, alpha, edge: opts.edge, grad: opts.grad, cull: opts.cull, add: opts.add });
}

// A hexagonal crystal rod with a pointed tip, at a twist from the radius.
// `glint` (0..1) is the light wave sweeping round the crown.
function rodFaces(list, cam, rod, appear, glint) {
    const fade = intro(appear);
    if (fade < 0.01) return null;
    const da = rod.a + ROD_TWIST;
    const d = [Math.cos(da), Math.sin(da), rod.lift], p = [-Math.sin(da), Math.cos(da), 0], u = norm(cross(d, p));
    const ring = k => {
        const th = k * Math.PI / 3 + Math.PI / 6;
        return add(mul(p, Math.cos(th) * rod.w), mul(u, Math.sin(th) * rod.w));
    };
    const base = [Math.cos(rod.a) * rod.r0, Math.sin(rod.a) * rod.r0, rod.z];
    const tip = add(base, mul(d, rod.len));
    const apex = add(tip, mul(d, rod.w * 0.7));
    const c = add(base, mul(d, rod.len / 2));
    const colour = mix(PALETTE.rod, PALETTE.highlight, glint);
    const al = (0.7 + 0.15 * glint) * fade, edge = mix(PALETTE.rodEdge, PALETTE.highlight, glint);
    for (let k = 0; k < 6; k++) {
        const a = ring(k), b = ring((k + 1) % 6);
        addFace(list, [add(base, a), add(base, b), add(tip, b), add(tip, a)], cam, colour, al, { edge, grad: true, cull: true, c });
        addFace(list, [add(tip, a), add(tip, b), apex], cam, colour, al, { edge, cull: true, c });
    }
    return { base, apex, fade };
}

// Lambert-ish body colour plus a white glint, so faces read as solid glass.
function shade(c, lit, spec) {
    const k = 0.25 + 1.0 * lit, w = 255 * spec * 0.55;
    return [c[0] * k + w, c[1] * k + w, c[2] * k + w];
}

// Returns how many polygons it drew (back faces are culled).
function drawFaces(list) {
    let drawn = 0;
    list.sort((a, b) => b.z - a.z);
    for (const f of list) {
        if (f.cull && !f.facing) continue;
        const fog = 1 - 0.5 * clamp(f.z / 2.5, 0, 1); // far side sinks into the haze
        const col = shade(f.colour, f.lit, f.facing ? f.spec : 0), a = f.alpha * fog;
        ctx.globalCompositeOperation = f.add ? 'lighter' : 'source-over';
        polyPath(f.pts);
        if (f.grad) {
            const g = ctx.createLinearGradient((f.pts[0].x + f.pts[1].x) / 2, (f.pts[0].y + f.pts[1].y) / 2,
                                               (f.pts[2].x + f.pts[3].x) / 2, (f.pts[2].y + f.pts[3].y) / 2);
            g.addColorStop(0, rgba(mul(col, 0.55), a * 0.6)); g.addColorStop(1, rgba(col, Math.min(1, a * 1.2)));
            ctx.fillStyle = g;
        } else ctx.fillStyle = rgba(col, a);
        ctx.fill();
        drawn++;
        if (f.edge) { ctx.strokeStyle = rgba(f.edge, (f.facing ? 0.45 : 0.12) * fog); ctx.lineWidth = Math.max(1, W / 1400); ctx.stroke(); }
    }
    ctx.globalCompositeOperation = 'source-over';
    return drawn;
}

// The gathering: 0 = free orbits, 1 = ring.
const FORM = { start: 3.5, blend: 1.1, hold: 6, spin: 1.3 };
function formation(tt) {
    const c = mod(tt - FORM.start, CYCLE);
    return ease(c / FORM.blend) * (1 - ease((c - FORM.blend - FORM.hold) / FORM.blend));
}
// Twice a cycle the trails shrink and the satellites flare: 0 = normal, 1 = flare.
const FLARE = { starts: [6.0, 12.4], rise: 0.5, hold: 1.5, fall: 0.9 };
function flare(tt) { return Math.max(...FLARE.starts.map(s => flareAt(mod(tt - s, CYCLE)))); }
function flareAt(c) { return ease(c / FLARE.rise) * (1 - ease((c - FLARE.rise - FLARE.hold) / FLARE.fall)); }
function ringPoint(tt, ang) { // a point of the gathering ring, on the invisible orb
    const m = LOOP ? 0 : Math.floor((tt - FORM.start) / CYCLE); // which gathering: fixed while the ring is visible
    const axis = norm([Math.sin(m * 2.3), Math.cos(m * 1.7), 1.2]);
    return mul(rotAxis(norm(cross(axis, [1, 0, 0.2])), axis, ang), 1.09);
}
const SATS = (() => {
    const out = [], N = ORBITS.reduce((s, o) => s + o.n, 0);
    ORBITS.forEach((o, j) => {
        for (let k = 0; k < o.n; k++) {
            const slot = out.length;
            const free = tt => mul(rotAxis(norm(cross(o.axis, [0.3, 0.2, 1])), o.axis, tt * qf(o.speed) + k * (6.2832 / o.n) + j), 1.09);
            const ring = tt => ringPoint(tt, tt * qf(FORM.spin) + slot * 6.2832 / N);
            const at = tt => { const f = formation(tt); return f <= 0 ? free(tt) : mul(norm(mix(free(tt), ring(tt), f)), 1.09); };
            out.push({ at, j, k });
        }
    });
    return out;
})();

// The satellites' positions in 3D at time t (for the tests).
export function satellites(t, loop) {
    LOOP = loop ? CYCLE : 0;
    return SATS.map(s => s.at(t));
}

// Draws the frame at time t (seconds) on a w×h Context2D. Returns how many
// polygons it drew.
export function render(context, t, w, h, palette, loop) {
    ctx = context; W = w; H = h; PALETTE = palette || PALETTES.graphite; LOOP = loop ? CYCLE : 0;
    const cam = camera(t);
    ctx.globalCompositeOperation = 'source-over'; ctx.globalAlpha = 1; ctx.lineCap = 'butt';
    // backdrop
    const g = ctx.createRadialGradient(W * 0.46, H * 0.48, 0, W * 0.5, H * 0.5, Math.hypot(W, H) * 0.62);
    g.addColorStop(0, PALETTE.bgInner); g.addColorStop(1, PALETTE.bgOuter);
    ctx.fillStyle = g; ctx.fillRect(0, 0, W, H);
    // stars
    for (const s of STARS) {
        const a = (0.25 + 0.55 * (0.5 + 0.5 * Math.sin(t * qf(s.f) + s.p))) * intro(t / 1.5);
        ctx.fillStyle = rgba(PALETTE.star, a * 0.4);
        ctx.fillRect(s.x * W, s.y * H, s.s * W / 960, s.s * W / 960);
    }
    // slow drifting haze, so the void has depth
    [[0.28, 0.32, 0.62, 0.16, PALETTE.glow], [0.74, 0.62, 0.55, 0.13, PALETTE.rod], [0.55, 0.85, 0.5, 0.09, PALETTE.crystal]]
        .forEach(([x, y, r, a, c], i) => glow(W * (x + 0.05 * Math.sin(t * qf(0.12) + i * 2.1)), H * (y + 0.04 * Math.cos(t * qf(0.1) + i)), H * r, c, a * intro(t / 2)));
    // soft aura behind the orb
    const c0 = project([0, 0, 0], cam);
    glow(c0.x, c0.y, H * 0.55, PALETTE.glow, 0.14 * intro(t / 2));

    // rods, depth sorted
    const faces = [];
    const sweep = t * qf(1.5); // a wave of light travelling round the crown
    const rodLines = [];
    RODS.forEach(r => {
        const dA = Math.atan2(Math.sin(r.a - sweep), Math.cos(r.a - sweep));
        const glint = Math.exp(-dA * dA / 0.12);
        const ax = rodFaces(faces, cam, r, (t - 0.4) / 1.6, glint);
        if (ax) rodLines.push({ base: ax.base, apex: ax.apex, fade: ax.fade, w: r.w, glint });
    });
    const polygons = drawFaces(faces);

    ctx.globalCompositeOperation = 'lighter';
    // the orb itself is invisible: only its light shows
    const rs = 1.05 * c0.s * unit() * 2.1;
    glow(c0.x, c0.y, rs * 0.9, PALETTE.glow, 0.16 * intro(t / 1.6));
    // bloom: three stacked faint strokes along every rod fake a soft falloff
    for (const r of rodLines) {
        const a = project(r.base, cam), b = project(r.apex, cam);
        const al = (0.025 + 0.035 * r.glint) * r.fade * (1 - 0.5 * clamp(a.z / 2.5, 0, 1));
        for (const k of [4, 3, 2.2]) {
            ctx.strokeStyle = rgba(mix(PALETTE.rod, PALETTE.highlight, r.glint), al);
            ctx.lineWidth = r.w * k * a.s * unit() * 2.1;
            ctx.beginPath(); ctx.moveTo(a.x, a.y); ctx.lineTo(b.x, b.y); ctx.stroke();
        }
    }
    for (const r of rodLines) if (r.glint > 0.05) { const q = project(r.apex, cam); glow(q.x, q.y, H * 0.07 * q.s, PALETTE.highlight, 0.45 * r.glint * r.fade); }
    ctx.globalCompositeOperation = 'source-over';

    // satellites: trail, glow, and links between close ones
    const pos = SATS.map((s, i) => {
        const appear = intro((t - 0.9 - i * 0.12) / 0.8);
        const p3 = s.at(t);
        return { s, appear, p3, p: project(p3, cam) };
    });
    const fl = flare(t), step = 0.065 * (1 - 0.8 * fl);
    ctx.lineCap = 'butt'; // round caps would overlap at every joint and leave beads of light
    pos.forEach(o => {
        if (o.appear <= 0) return;
        let prev = null;
        ctx.globalCompositeOperation = 'lighter';
        for (let i = 0; i <= 14; i++) {
            const q = project(o.s.at(t - i * step), cam);
            if (prev) {
                const k = 1 - i / 14, back = q.z < 0 ? 1 : 0.35;
                ctx.strokeStyle = rgba(PALETTE.wire, 0.12 * k * o.appear * back); // wide soft halo
                ctx.lineWidth = Math.max(1, 9 * q.s * W / 1100 * k);
                ctx.beginPath(); ctx.moveTo(prev.x, prev.y); ctx.lineTo(q.x, q.y); ctx.stroke();
                ctx.strokeStyle = rgba(PALETTE.glow, 0.6 * k * k * o.appear * back); // bright core
                ctx.lineWidth = Math.max(1, 2.4 * q.s * W / 1100 * k);
                ctx.beginPath(); ctx.moveTo(prev.x, prev.y); ctx.lineTo(q.x, q.y); ctx.stroke();
            }
            prev = q;
        }
        ctx.globalCompositeOperation = 'source-over';
    });
    const fm = formation(t);
    for (let i = 0; i < pos.length; i++) for (let j = i + 1; j < pos.length; j++) {
        const d = Math.hypot(...sub(pos[i].p3, pos[j].p3));
        if (d < 0.95 && pos[i].appear > 0.5 && pos[j].appear > 0.5) {
            ctx.strokeStyle = rgba(PALETTE.dot, (1 - d / 0.95) * 0.45 * (1 - fm));
            ctx.lineWidth = Math.max(1, W / 1300);
            ctx.beginPath(); ctx.moveTo(pos[i].p.x, pos[i].p.y); ctx.lineTo(pos[j].p.x, pos[j].p.y); ctx.stroke();
        }
    }
    if (fm > 0.2) { // gathered: one perfect circle through the satellites
        ctx.strokeStyle = rgba(PALETTE.dot, 0.5 * fm * fm * fm); ctx.lineWidth = Math.max(1, W / 1100);
        ctx.beginPath();
        for (let k = 0; k <= 96; k++) { const q = project(ringPoint(t, k * 6.2832 / 96), cam); k ? ctx.lineTo(q.x, q.y) : ctx.moveTo(q.x, q.y); }
        ctx.stroke();
    }
    pos.forEach(o => {
        if (o.appear <= 0) return;
        const front = o.p.z < 0.2;
        const r = (front ? 5.2 : 3.4) * o.p.s * W / 960 * o.appear * (1 + 0.35 * fl);
        ctx.globalCompositeOperation = 'lighter';
        glow(o.p.x, o.p.y, r * (5 + 2 * fl), PALETTE.glow, (0.6 + 0.25 * fl) * (front ? 1 : 0.5) * o.appear);
        ctx.globalCompositeOperation = 'source-over';
        ctx.fillStyle = rgba(PALETTE.dot, (front ? 1 : 0.65) * o.appear);
        ctx.beginPath(); ctx.arc(o.p.x, o.p.y, r, 0, 6.2832); ctx.fill();
    });

    // vignette (the prototype lays it after its soft filter; here the filter
    // is a MultiEffect over the whole canvas, vignette included)
    const v = ctx.createRadialGradient(W / 2, H / 2, Math.min(W, H) * 0.35, W / 2, H / 2, Math.hypot(W, H) * 0.62);
    v.addColorStop(0, 'rgba(0,0,0,0)'); v.addColorStop(1, 'rgba(0,0,0,0.55)');
    ctx.fillStyle = v; ctx.fillRect(0, 0, W, H);
    return polygons;
}
