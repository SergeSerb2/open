# Five worlds for Open: scene sources

Each folder holds the Blender scene of one world as a Python script. No binary scene, font or texture is committed.

| # | World | Idea | Material | Light | Camera | Mood | Grows from the mark | Daring |
|---|---|---|---|---|---|---|---|---|
| 1 | Elsewhere | Every Space is a door with its own weather | Salt flat, water film, lime plaster | Blue dusk, hard sun out of the door | Eye level, slow walk forward | Awe | Yes | |
| 2 | Your Tune | Pinned tabs are the pins of a music box | Lacquer, steel comb, enamel | Bright studio softboxes | Macro, tracks along the cylinder | Precise delight | No | |
| 3 | Lift | You set up inside a balloon while it fills | Ripstop nylon | Sun through the fabric | Very wide, inside, then straight up | Euphoria | No | |
| 4 | Sunny Side | Crack an egg, the white sets into the window | Shell, egg, toast, enamel | Hard kitchen sun | Level, then top down | Funny, hungry | No | Yes |
| 5 | The Mess | Your pile of tabs casts the shadow of a calm browser | Junk, acetate, thread | One lamp in a black room | From the side, then square to the wall | Guilt, then relief | No | Yes |

`lib/ob.py` holds the shared helpers. Render one image like this:

    blender -b --factory-startup -P 1-elsewhere/scene.py -- --shot signature --res 2560x1440 --spp 256 --out out.png

`--shot` is `signature`, `arrival` or `motion`. For `motion`, `--out` is a folder and `--frames 0:180:1` selects the frames (30 per second). `OB_ASSETS` must name a folder with `fonts/` and the flat pictures.

| File | What it does |
|---|---|
| `concepts.md` | The full text: story, landing page, film, daily use, marks, cost, ranking, sources |
| `ui/shoot.sh <folder>` | Makes the flat interface pictures with headless Chrome on macOS |
| `2-your-tune/tune.py out.wav 0.1 6` | Makes the sound of the video from the same score that moves the pins |
| `5-the-mess/scene.py -- --shot sim` | Drops the heap and writes `pile.json` |
| `marks.py` | Draws `mark-512.svg`, `mark-64.svg` and `mark-16.svg` in each world folder |
| `marks3d.py -- --shot 1` | Renders the mark of world 1 to 5 as an object |

Fonts are not committed. Get them from the Google Fonts repository (SIL Open Font License); `concepts.md` has the list.
