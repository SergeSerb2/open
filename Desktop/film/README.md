# The reveal film

The film is code: frame N is always the same picture. Read [STORYBOARD.md](STORYBOARD.md) for the story.

| File | What it is |
|---|---|
| `timeline.ts` | All data: shots, cameras, words, fires, the pages on the sail, and the cuts |
| `data/compare.json` | Names and numbers of the comparison. Now only placeholders |
| `src/` | The film engine. It draws with the shaders, the cloth and the tools of the app's own world, `Desktop/webui/lift`, and does not change them |
| `windows/` | Draws the pages on the sail with the real sidebar and command bar and with sample pages of our own |
| `music/` | The music, made from sines, saws and noise. `score.mjs` reads `timeline.ts`; `short.mjs` is the 15 second piece |
| `tools/` | `render.mjs` (frames), `sheet.mjs` (contact sheets), `motion.mjs` (measures the camera), `film.sh` (everything) |

## Run it

One time: `npm ci` in `Desktop/site` (the film has no packages of its own; it uses esbuild and sharp from there) and `ffmpeg`. The music needs a Node that reads TypeScript (24 does).

```sh
export CHROME=/path/to/chromium
Desktop/film/tools/film.sh .re/film/work film       # work/film.mp4, 960x540; also film-plain, tall, short
Desktop/film/tools/film.sh .re/film/big film --size 3840x2160 --fine --png   # needs a GPU
node Desktop/film/tools/render.mjs .re/film/work/pictures .re/film/look --rough --list 600,1540 --cut tall
node Desktop/film/tools/motion.mjs short           # speed, change of speed, jumps, balloons that pop up
```

`--rough` skips the past of the cloth. It is fast and good for a look at a camera, but the folds are not those of the film.
`--sky N` draws the clouds N times smaller than the picture (2, or 1.5 with `--fine`), and their outlines are made smooth after that. The previews at 1080p use 1.4.

`--blur N` keeps the shutter open for N pictures in each frame. Without it, `fast` in `timeline.ts` decides: 4 to 8 where the camera is fast, 1 everywhere else; with `--fine` 16 and 4.
The renderer waits while the machine is busy (load above 10).

## Real pictures of the app

The sail shows PNG files from `<work>/pictures`. To use the real app, replace a file and keep its name and its shape: `morning`, `morning-side`, `folder-side` (the sidebar alone, six times as large, for the close flight), `folder`, `calm`, `work`, `split`, `article`, `helper`, `french`, `english`, `crew`, `inn`, `strip`, `bar-0` to `bar-3`. `timeline.ts` says when each one hangs on the sail.

Read [PLAN.md](PLAN.md) for the 4K render and the sounds.
