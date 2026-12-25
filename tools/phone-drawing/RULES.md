# What the PC and the TV must hold by themselves

The page hides what makes no sense, but it can be old, open on two phones, or a second late. So whoever answers it (the PC, or
the TV when it serves the page) refuses the same things on its own. The pretend PC, `set2/sim.js`, does all of this and is the
example to follow; `coherent.mjs` and `queue.mjs` check it.

1. Every job says its console, title ID, kind (`game`, `update`, `addon`, `ps1`, `ps2`) and version. What was received from a phone too.
2. Refused on install, on send **and on retry**: already installed there, already in that console's queue, or an update older than one installed or queued.
3. An update or a DLC is refused unless its game is on that console, ahead of it in that queue, or goes with it.
4. PS5 packages do not go to a PS4. What only the PC app installs is not taken from a phone.
5. Room is what is free less what is queued for that console: checked when it is queued, and again before it starts or resumes.
6. When the game fails or is cancelled, its update and DLC end too, the ones asked for later included, and all are one entry with it (`order`). A retry keeps the order: game, update, DLC.
7. What is missing is worked out for each console. A console that was left out is named with the reason (`refused`), never dropped in silence.
8. There is one pause, of one console's queue. `paused` on a job is true only when that job really stopped; one that goes on to its end is not paused.
9. A file on a console's own disk is installed on that console only.
10. "Installed" has one source, read again after every end and every uninstall, from whichever device. Each item says how its game stands there (`gameIs`: `installed`, `queued` or empty).
11. "Converted before" is asked only after a conversion that finished.

Time left goes as a number of seconds (`etaSeconds`): the page writes it in the phone's language.
