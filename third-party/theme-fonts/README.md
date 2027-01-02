# The themes' own typefaces

Used by the Tactical, Ember and Bloom themes only; everything else is set in Figtree and JetBrains Mono.
All of them come from Google Fonts and are under the SIL Open Font License 1.1 (the `OFL-*.txt` files).

| File | From | Changed |
|---|---|---|
| `BarlowCondensed-*.ttf` | Barlow Condensed, by the Barlow project | The family and weight names only, so the three weights are one family |
| `ShareTechMono-Regular.ttf` | Share Tech Mono, by Carrois Type Design | Nothing: its name is reserved for the original |
| `EBGaramond-SemiBold.ttf` | EB Garamond, by the EB Garamond project | Latin letters only |
| `ShipporiMinchoB1-Marks.ttf` | Shippori Mincho B1 ExtraBold, by the Shippori Mincho project | Only the characters of `marks` in `qml/orbislink/Tokens.mjs` |

`python3 scripts/make-theme-fonts.py <folder with the originals>` makes the changed ones again; run it after adding a
mark.
