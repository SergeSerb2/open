# The reveal film

The film is code: frame N is always the same picture. Read [STORYBOARD.md](STORYBOARD.md) for the story.

| File | What it is |
|---|---|
| `timeline.ts` | All data: shots, cameras, words, fires, the pages on the sail |
| `src/` | The film engine. It draws with the shaders, the cloth and the tools of the app's own world, `Desktop/webui/lift`, and does not change them |
| `windows/` | Draws the pages on the sail with the real sidebar and command bar and with sample pages of our own |
| `music/` | The music, made from sines, saws and noise. It reads `timeline.ts` |
| `tools/` | `render.mjs` (frames), `sheet.mjs` (contact sheets), `film.sh` (everything) |

## Run it

One time: `npm ci` in `Desktop/site` (the film has no packages of its own; it uses esbuild and sharp from there) and `ffmpeg`. The music needs a Node that reads TypeScript (24 does).

```sh
export CHROME=/path/to/chromium
Desktop/film/tools/film.sh .re/film/work            # work/film.mp4, 960x540
Desktop/film/tools/film.sh .re/film/big --size 3840x2160 --fine --blur 8   # needs a GPU
node Desktop/film/tools/render.mjs .re/film/work/pictures .re/film/look --rough --list 600,1540
```

`--rough` skips the past of the cloth. It is fast and good for a look at a camera, but the folds are not those of the film.
`--blur N` keeps the shutter open for N pictures in each frame. Without it, `fast` in `timeline.ts` decides: 4 to 6 where the camera is fast, 1 everywhere else.
The renderer waits while the machine is busy (load above 10).

## Real pictures of the app

The sail shows PNG files from `<work>/pictures`. To use the real app, replace a file and keep its name and its shape: `morning`, `folder`, `calm`, `work`, `split`, `article`, `helper`, `french`, `english`, `crew`, `inn`, `strip`, `bar-0` to `bar-3`. `timeline.ts` says when each one hangs on the sail.
