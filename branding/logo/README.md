# OrbisLink / OrbisLinkTV logo

This folder is the single source of truth for the OrbisLink (desktop) and OrbisLinkTV (Android TV) logos. Both are the same tilted spiral galaxy falling into a black hole, inside a circular orb. Only the colours differ: OrbisLink uses azure `#4fc3ff` and OrbisLinkTV uses pink `#ff3d9e`. The TV logo also carries the white "TV" pill.

The artwork is original. It is generated from code only, and no third-party image is used anywhere. It is licensed with the rest of the project.

## Rules for using it

1. **Never resize a PNG that was already resized.** Every size comes from the vector master (`*.svg`), rendered natively by `generator/build.js`. If a size you need is missing, add it to the generator instead of scaling an existing PNG.
2. **Do not edit the PNGs or the SVGs by hand.** Change `generator/galaxy.js` and rebuild.
3. **The 16–32 px files are hinted variants**, built from `variants/*-small.svg` and `variants/*-xs.svg`: they have no stars, thicker arms and a bigger black hole. This is intentional. Do not replace them with downscaled big ones.
4. **Strip metadata.** Every PNG here contains only the IHDR, IDAT and IEND chunks. Keep it that way: no text, XMP, C2PA or EXIF chunks.

## Files

| File | Use |
|---|---|
| `orbislink.svg`, `orbislinktv.svg` | Vector masters (1024 viewBox). |
| `orbislink-logo-{1024,512,256,192,128,96,64,48,32,24,16}.png` | OrbisLink sizes. |
| `orbislinktv-logo-{…}.png` | OrbisLinkTV sizes (same list). |
| `orbislink.ico`, `orbislinktv.ico` | Windows icons (16/24/32/48/64/128/256). |
| `orbislink-mono.svg`, `orbislinktv-mono.svg`, `*-mono-{432,108}.png` | Single-colour silhouettes (white on transparent), full bleed, for tinted or themed icons. |
| `variants/*-mono-adaptive.svg` (+ `-432.png`) | The monochrome icons placed in the Android adaptive 108/66 safe zone. Use these for the Android 13+ themed-icon layer. |
| `orbislinktv-adaptive-foreground.svg` (+ `-432.png`) | Android adaptive-icon foreground: 108×108 canvas with the orb inside the 66-unit safe zone, transparent background. |
| `variants/*-small.svg`, `variants/*-xs.svg` | Hinted small-size masters (24–32 px and 16 px). |
| `final_sheet.png`, `final_small.png`, `final_variants.png` | Preview sheets. |
| `generator/` | The build. |

The 2048 and 4096 PNGs are not committed (see `.gitignore`). The build recreates them when needed.

## Build

You need Node.js and Playwright with Chromium (`npm i playwright`), plus ImageMagick (`convert`, used for the `.ico` files).

```
cd branding/logo
node generator/build.js
```

The build is deterministic: two runs give byte-identical files. It writes every deliverable into this folder.

## Where each file goes

**OrbisLink (desktop, this repository):**

| Target | Source |
|---|---|
| `src/icons/logoorbis.png` (256) | `orbislink-logo-256.png` |
| `src/icons/orbisDDM.png` (512) | `orbislink-logo-512.png` |
| `src/icons/orbisDDM.ico` | `orbislink.ico` |
| `docs/images/logo.png` (512) | `orbislink-logo-512.png` |
| `src/icons/sibling/tv-logo.png` (48) | `orbislinktv-logo-48.png` |
| `src/icons/sibling/tv-logo@2x.png` (96) | `orbislinktv-logo-96.png` |

The phone page (`src/orbislink/http/web/web.qrc`) serves `orbislink.svg` itself, as its icon.

**OrbisLinkTV (Android TV):**

| Target | Source |
|---|---|
| Launcher foreground, per density (mdpi 108 / hdpi 162 / xhdpi 216 / xxhdpi 324 / xxxhdpi 432 px) | `orbislinktv-adaptive-foreground.svg`, rendered at each size by the generator (add the sizes there; do not scale the 432 preview) |
| Launcher monochrome layer | `variants/orbislinktv-mono-adaptive.svg` |
| In-app logo (`drawable-nodpi`) | `orbislinktv-logo-512.png` |
| Docs and branding images | `orbislinktv-logo-512.png` |
| TV banner | Compose the orb from `orbislinktv.svg` with the app name. Keep the orb unscaled from the master. |
| Sibling link to OrbisLink | `orbislink-logo-48.png`, `orbislink-logo-96.png` |

Android Studio's vector import drops SVG filters and masks, which would lose the TV pill's shadow. Use rendered PNGs per density instead of converting the SVGs to VectorDrawables.
