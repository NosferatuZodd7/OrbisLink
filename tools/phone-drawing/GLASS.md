# The glass: the dot-matrix look of OrbisLink

What the owner calls "the VHS theme". It is one thing, used the same way in every app: an old display behind dark glass, made of
round lights. The phone page has the reference: `src/orbislink/http/web/app.js`, `field` (the big picture) and `makeSign` (the round
buttons). Nothing here is a picture file: everything is worked out from a grid, so it is sharp at any size.

## What makes it look right

1. **A grid of round dots, always there.** Unlit dots keep a faint violet `rgb(15,13,32)`, less towards the edges. A shape without the
   unlit dots around it is only a dotted icon.
2. **A shape is covered dots, not drawn dots.** Draw it large and soft, reduce it to one value per dot (0 to 1). Dots on the edge come out
   weaker: that is the soft border of the numbers.
3. **Size.** Big picture: one dot every 5.5 px on a phone, up to 9 px; on a screen seen from the sofa, about 1/110 of the picture's width.
   Round buttons: 2.75 px, so that a sign has 10 to 13 dots across. Under 9 dots a sign cannot be read.
   A dot's radius is 0.24 to 0.39 of the distance between two: lit dots never touch.
4. **Hot centre.** A fully covered dot goes towards white (half way), an edge dot keeps the colour.
5. **Light around it.** The same small picture, enlarged with smoothing and added over the first at 0.34. That is all of the glow: no
   blur filter, no shadow for each dot.
6. **Phosphor.** Each light moves towards its value, fast up and slowly down; green goes out first and blue last, which leaves a
   violet trail.
7. **Changes are written dot by dot, from the top.** Each dot has a small delay of its own (0.14 for its height, 0.16 by chance, in
   seconds; a button takes 0.46 s in all) and is a little too bright just as it changes. The old sign goes as the new one comes.
   Only what changes is written again.
8. **It stands still.** Between two changes nothing is drawn. The big picture moves only while something happens, and rests after some seconds.

## Colours

| Meaning | On the glass | On a button |
|---|---|---|
| number, neutral | `#EDF0FF` | |
| sending, and trying again | cyan `#59D6FF` | `#5AD7FF` |
| installing, the theme | violet `#9C87FF` | |
| ready, going on | green `#3DBA85` | `#4ADBA0` |
| waits, paused | gold `#C9962E` | `#F5B83D` |
| failed, cancel | red `#CC5C61` | `#FF6072` |

The ground is `#06050D`; a sheet over it `#17132F`; a round button's inside goes from `#241D4A` to `#0D0A1E`, with a ring of 1.5 px in its
own colour and a soft light outside. One colour has one meaning, everywhere. The word stands under the sign: colour alone never says it.

## The round buttons

Pause: two bars. Go on: a filled triangle. Cancel: a cross. Try again: a round arrow, open at the right, its head filled. The owner chose each
of these. 62 px, the small one 34 px in a 44 px place, the one of the head 52 px.

## What each state shows

`PLAY` and `OVER` in `field`: a wave that fills while sending, two reels while installing, a press while converting, snow and a cross when the
console is gone, the galaxy when all is ready, gold and two bars when paused. The number is always the largest thing.

## The themes of the phone page

Glass is the default; Tactical, Ember and Bloom are chosen on the page (`THEMES` in `app.js`). A theme is one block of CSS variables under
`[data-theme=…]` in `app.css`, and the canvases read their colours from the same variables: a new colour goes there, never in the code.

- No font is sent: the page's Content-Security-Policy has no `font-src`, and the phone's own condensed, serif and fixed types are used.
- Tactical: nothing is round, capitals are drawn by CSS, and a name a person gave (`.own`) never is in capitals. Its signs are CSS `content` with
  an empty name for a screen reader.
- Ember and Bloom: the scene (`scene` in `app.js`) is the PC's, letter for letter but for a thicker sword, in at most 48 x 40 letters.
- `themes.mjs` reads every text in every theme (WCAG AA); `THEME=ember node queue.mjs page.html` runs another check in a theme.

## In the other apps

- **TV (Compose):** one small bitmap, a pixel for each dot; draw it enlarged without smoothing under a mask of round holes, then once more
  with smoothing and `BlendMode.Plus` at 0.34. Not a `drawCircle` for each dot: a TV has some 10,000 of them. From the sofa a round button
  needs about 96 dp, and focus must be seen without the colour: the ring thickens and the light doubles.
- **PC (Qt Quick):** a `ShaderEffect` over a small texture, or an image provider that writes that small texture. Not `Canvas` with shadows:
  it is drawn by the processor and once held the settings window for seconds.
- **Everywhere:** with reduced motion the end of each change is shown at once; behind another window, or out of sight, nothing is
  drawn; when more than half of the frames come late, use fewer dots before a lower rate.
- **Not everywhere:** lists, sentences and forms stay in the ordinary type. The glass says what is happening and marks what is done
  about it; a whole screen of dots says nothing.
