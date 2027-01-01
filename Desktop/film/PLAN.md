# From the animatic to the final film

Status 2026-12-22. The animatic is complete. This page says what the final 4K render needs, how the real pictures of the app come in, and which sounds the film wants. Nothing here is started, and no service was called.

## 1. The 4K render

**What we make:** 3840x2160 (and 2160x3840 for the vertical film), 24 frames a second, as PNG frames, then ProRes 422 HQ as master and H.264 / H.265 for upload.

| Cut | Frames | Pictures to draw at final quality |
|---|---|---|
| `film` (80 s) | 1,920 | 18,012 |
| `tall` (80 s) | 1,920 | 18,012 |
| `short` (15 s) | 360 | 4,428 |
| **All** | **4,200** | **40,452** |

"Final quality" is 16 pictures in each frame where the camera is fast and 4 elsewhere (`--fine`). The animatic draws 1 to 8.

**Time.** An estimate, not a measurement: no GPU was used yet.

| Step | One frame | All cuts |
|---|---|---|
| Draw, 0.05–0.15 s a picture on an L4 at 4K | 0.5–1.4 s | 0.5–1.7 h |
| Read back and write a 4K PNG | 0.8–1.5 s | 0.9–1.8 h |
| Encode | – | 0.3 h |
| **Sum** | | **about 2–4 h** |

**Cost.** I remember a Colab L4 at well below 1 US dollar an hour, so one full render is a few dollars, and three rounds stay below 15. **Verify the price before the start**; I did not look at the web.

**Memory.** One 4K picture with half-float color, 4x edges and depth is about 0.5 GB. An L4 has 24 GB. This is not a limit.

### The order

1. **Ten frames first** (10 minutes): 60, 300, 420, 540, 814, 1115, 1250, 1420, 1640, 1815. They give the true time for each frame. Look at each one at full size.
2. Render in parts of 240 frames and copy each part to storage at once. Frames that exist are kept, so a lost runtime costs one part only. The cloth is stepped from the start of its half in each part, which takes less than a minute.
3. Render 5 frames of each part two times and compare them. A frame depends only on its number; on one GPU they must be the same.
4. Encode, check loudness (-14 LUFS, peak below -1 dB), and look at the whole film one time on a large screen and one time on a phone.

### Risks

| Risk | What it means | What we do |
|---|---|---|
| A Colab machine has the compute driver, but often not the graphics one | Chromium then draws in software: 100 times slower | Test it in the first minute (`chrome://gpu`, renderer name). If it is software: the same command on a Mac with Metal over a night, only with the user's agreement |
| Another GPU rounds in another way | Folds differ a little from the animatic | Never mix machines in one cut |
| 4K shows what 540p hides | Balloons near the lens show their corners, the weave can shimmer, thin ropes can flicker | The ten frames show it. Finer balloon mesh for near ones, 6 pictures instead of 4 |
| Bands in the evening sky | Visible steps in the dark blue | The grain is already in the picture; keep 10 bit in the master |

## 2. Real pictures of the app

The sail shows PNG files by name. A real picture replaces a file; no code changes. Today they are drawn from the real sidebar and command bar code with sample pages, at 2560x1600.

| File | What to record | Size for 4K |
|---|---|---|
| `morning`, `folder`, `calm` | The window with the sample page; folder closed and open; quiet state | 5120x3200 |
| `morning-side`, `folder-side` | Only the sidebar, for the close flight (27.5–32.5 s) | 230x800 points, 8 times |
| `work`, `split`, `article` | Work Space; Split View; a long article with a link | 5120x3200 |
| `bar-0` … `bar-3` | The command bar: empty, "w", "wor", "work" | 4 times |
| `inn` | The Peek card. Its sun must stay at 82 % / 70 % of the card, because the camera flies through it | 4 times |
| `french`, `english` | The same page before and after translation, same layout, in Compact Mode | 5120x3200 |
| `helper`, `crew` | The page of the agent, if possible with the real dialog; the second page of Split View | 4 times |
| `strip` | The sidebar that falls | 4 times |

Rules for recording: window 1280x800 points, light look, sample data only (no real name, address or account), no pointer, the same color profile for all.

## 3. The numbers

`data/compare.json` waits for real numbers. Measure all browsers on one machine, on one day, with the same steps, several runs each; use the median. Then set `placeholder` to false and fill in `note` (version, machine, day). The film refuses a fact in which Open does not lead.

## 4. The sounds

The film has music and soft sounds, no voice. Our own track (`music/`) stays as the fallback, and it is the exact map: a better track must have **96 beats a minute, D major, and its hits on the times below**.

### Music, by section

One bar is 2.5 s. Make the sections as separate files with 2 s of tail, so that we can place each on its frame. Ask for "instrumental, no vocals" each time.

| Time (`film`) | Length | Feeling | Prompt |
|---|---|---|---|
| 0–10 s | 4 bars | Dark, near, curious | Instrumental, no vocals. 96 BPM, D major. Almost silent intro: one very low sustained note, soft felt piano, three single notes far apart, warm room, slow breath-like swells on bars 2, 3 and 4. Intimate, full of expectation. No drums. |
| 10–17.5 s | 3 bars | Growing, wider, faster | Instrumental, no vocals. 96 BPM, D major. Build-up of 3 bars: plucked nylon guitar arpeggio in eighths, then sixteenths, five bright bell notes in bar 1, low toms closer and closer, strings open up. Ends abruptly on the last beat, no resolve. |
| 17.5–22.5 s | 2 bars | Weightless; the first look at the sky | Instrumental, no vocals. 96 BPM, D major. Everything stops. Only air, a glass bell and four rising piano notes, high strings very thin. The last beat is complete silence. |
| 22.5–42.5 s | 8 bars | Joy, open sky, easy confidence | Instrumental, no vocals. 96 BPM, D major, chords D, Bm, G, A, one bar each. The drop: warm acoustic band, round bass, soft kick, light claps, shaker, nylon guitar arpeggio, a simple four-note piano tune that climbs and stays on top. Bright, human, not epic, not corporate. A full stop for the second half of bar 6, then the band is back. |
| 42.5–47.5 s | 2 bars | Held breath | Instrumental, no vocals. 96 BPM, D major. The same band as if behind a closed door: muffled, no drums, soft pulse. In the last beat a rising filter opens it. |
| 47.5–57.5 s | 4 bars | Lighter, higher, the fullest moment at the end | Instrumental, no vocals. 96 BPM, D major. The band returns and is lighter and higher, with more air. Bells rise in bars 2 and 3. Bar 4 is the widest and richest of the piece. |
| 57.5–62.5 s | 2 bars | Calm pride, a small smile | Instrumental, no vocals. 96 BPM, chords G, A. The same band, half as loud, no claps: guitar, bass, shaker, small piano tune. Must also work when it is left out. |
| 62.5–72.5 s | 4 bars | Night, trust | Instrumental, no vocals. 96 BPM, half-time feel, chords Bm, G, A, D. Warm dark pads, few piano notes, soft kick. In bar 3 everything waits: two rising notes like a question, a rest, two again. Bar 4 answers warmly and resolves. |
| 72.5–80 s | 3 bars | Morning, arrival | Instrumental, no vocals. 96 BPM, chords G, A, Bm, G, then a final D major. Felt piano tune in eighths, strings grow for 2 bars, one full warm final chord exactly at the start of bar 3 (5.0 s), then a long fade with one high bell. |

For `film-plain`, leave out 57.5–62.5 s and play all that follows 5 s earlier. For `short` (15 s): *"Instrumental, no vocals. 96 BPM, D major, exactly 6 bars. A low swell at 0.3 s and two piano notes, then a very fast guitar build from 1.9 s. A stop at 3.1 s with a glass bell. Drop with the full warm band at 4.4 s, for 4 seconds, with a quarter of a beat of silence at 7.3 s. Night at 8.75 s: soft pad, two rising questioning notes. Warm answer at 10.6 s. Final D major chord at 13.1 s with a short fade."*

### Soft sounds

Quiet, dry, close. They lie under the music (about 12 to 18 dB lower), except the ones in bold.

| Time | Length | Sound | Prompt |
|---|---|---|---|
| 0 | 1.2 s | Pilot light | Small steady gas pilot flame, very close, soft hiss, dry, no room |
| **2.5, 5, 7.5**; 12.5, 15 | 1.8 s | Burner | Hot air balloon burner, one long deep roar, warm, starts at once, ends in half a second, heard from inside the balloon, not harsh |
| 2.7–10 | 7 s | Cloth fills | Large nylon balloon envelope slowly filling with warm air, soft low rustle, wide |
| 10.1 and each 0.6 s, five times | 0.4 s | Stitch | One thick thread pulled quickly through strong cloth, short and soft, a small tight end |
| 13.5–17.5 | 4 s | Going up | Air that rushes past while rising inside a huge tent, grows, ends suddenly |
| 17.5–22 | 5 s | High air | Calm thin wind at great height, open sky, very soft, no whistle |
| 21.7 | .7 s | Roll lets go | Heavy rolled canvas slips out of its straps |
| **22.5** | 1.5 s | Sail opens | Large heavy sail falls open and snaps tight in the wind, one deep full clap of cloth, then two softer flaps |
| 28.7, 29.1 | .6 s | Ropes | Thick rope pulls tight around wood, short low creak |
| 33.0 | .75 s | Bar falls | Light wooden bar falls through the air toward us, soft whoosh, no hit |
| **33.75** | .8 s | Bar hits the cloth | Flat wooden bar hits a tight canvas sail, dull soft thump, the cloth swings back |
| 34.4, 35, 35.5 | .1 s | Keys | One soft key press on a quiet keyboard, close (three versions) |
| 38–40 | 2 s | Second sail comes | Sail on ropes flies past from right to left, gentle flap, small rope creaks |
| **40.0** | .7 s | It lands | Two sheets of canvas meet and tie together, soft double thump |
| 45.6–46.8 | 1.2 s | Into the light | Soft air rush that opens up from muffled to bright, no hit at the end |
| 47.6 | .5 s | Strap opens | Leather strap and brass buckle let go |
| **48.3** | .9 s | Sidebar passes | Large cloth tumbles past very near the ear from front to back, two flaps, then falls away |
| 47.8–49 | 1.3 s | The jump | Balloon suddenly rises, basket creaks lightly, air presses down |
| 51–54 | 3 s | Sun over the cloth | Very soft warm shimmer, tiny glass, slowly from left to right |
| 55.4, 56 | 1.5 s | Balloons pass | A large balloon glides past closely, low soft air, basket creak |
| 59.9 | .6 s | Sails turn over | Four small canvas flags turn over in the wind, one after another |
| 62.5–72 | 10 s | Night air | Quiet night above the clouds, soft low air, no insects |
| **67.5, 68.1** | .5 s | The question | Small gas burner, two short gentle puffs, polite, like a question |
| **70.0** | 1.2 s | The answer | Warm longer balloon burner, calm, reassuring |
| 77.5 | .8 s | The icon closes | Soft thick paper settles on a table |

### What a better track needs

- Real players for guitar and piano. That is where our own track sounds made by a machine.
- The silence just before 22.5 s, the stop at 36 s and the final chord at 77.5 s must stay exactly there: the picture is built on them.
- Stems (drums, bass, guitar, piano, pads), so that the band can go "behind the door" at 42.5 s and we can put the sounds under it.
- A written licence for use in advertising.
