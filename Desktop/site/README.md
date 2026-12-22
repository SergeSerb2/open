# The Open site

One page with the download, one page with the releases. The scroll is the flight: the same WebGL scene as
the onboarding (`../webui/lift`) runs behind the text. The site is static HTML, CSS and a little TypeScript.
It loads nothing from other hosts and sets no cookies.

## Run it

```sh
npm ci
npm start                      # builds into dist/ and serves http://127.0.0.1:8080
CHROME=<path of a Chromium> npm run check
```

`npm run check` tests both download states, the links, the preview flag, the keyboard order and small windows.

## Content

| File | What it holds |
|---|---|
| `content/downloads.json` | version, date, bytes, SHA-256, system and URL of each platform |
| `content/releases.json` | one entry for each release |
| `content/site.json` | `preview` (see below) and `address`, the final `https://` address of the site |
| `src/index.html` | the text of the page |

**Downloads.** While `url` is empty, the page says that there is no build. With a `url`, the build also asks
for `version`, `date` (`2027-01-15`), `bytes`, `sha256` and `needs`, and stops if one is missing. `bytes` and
`sha256` come from the published file: `stat -f %z Open.dmg` and `shasum -a 256 Open.dmg`.

**Preview.** With `"preview": true` every page has `noindex`, and the server sends `X-Robots-Tag: noindex`.
Change it to `false` for the public launch.

## The release file

`releases.json` is made for two readers: this site and the What's new page in the browser. The site also
publishes it as `/releases/releases.json`. The newest release comes first.

```json
{
  "releases": [
    {
      "version": "1.0.0",
      "date": "2027-01-15",
      "kind": "feature",
      "title": "Up we go",
      "summary": "One or two sentences for people.",
      "changes": [
        {"kind": "new", "title": "Peek from a pin", "text": "Optional: one or two sentences."},
        {"kind": "fixed", "title": "The last tab of a Space keeps its name"}
      ]
    }
  ]
}
```

| Field | Values |
|---|---|
| `kind` of a release | `feature`, `fix` or `security` |
| `kind` of a change | `new`, `better` or `fixed` |
| `text` | optional |

All texts are plain text. HTML in them is shown as written, not used.

## Pictures

| Folder | What it is | Make it again |
|---|---|---|
| `assets/windows` | the five browser windows on the sail, 2048x1280 each | `windows/build.mjs`, then `tools/windows.mjs` |
| `assets/stills` | the scene as pictures, for reduced motion and for computers without WebGL | `tools/stills.mjs`, on a real GPU |
| `assets/fonts` | Instrument Sans, cut to the letters we use (OFL) | |

The page keeps no copy of what the app has. `tools/shared.mjs` reads the colors from `../webui/lift/tokens.ts`
and `../webui/sidebar/tokens.css`, and the font Dela Gothic One from `../webui/welcome/face.ts` (OFL). In CSS a
color is `var(--sky)`, `var(--ink)` and so on.

The window pictures are temporary: they show our real sidebar code with sample tabs, but not the real app.
To put in a real one, copy it into `assets/windows`: a 1280x800 window as a 2048x1280 picture, with one of these
names. PNG, JPEG and WebP work. A PNG or JPEG goes before the WebP of the same name, and the build makes it
small. It stops if the size is wrong. Then make the stills again, because they show the sail.

| Name | The window to capture |
|---|---|
| `tabs` | Essentials, an open folder, pins, tabs, and one page |
| `split` | two pages in Split View |
| `peek` | a Peek open over a page |
| `compact` | Compact Mode: only the page |
| `land` | the same as `tabs`, with an empty page. The download text lies on it |

## What must stay clear

`tools/clear.mjs` scrolls through the page and takes pictures without the fixed parts, on a real GPU.
`tools/clear-read.mjs` then checks that the rope touches no text and no sail, that no sail is behind the words,
and that the logo (4.5) and the icons (3) have enough contrast at each place.

## Speed

`tools/ride.mjs` rides through the page in a real window and measures each frame. Run it on a Mac that does
nothing else. The scene draws fewer pixels when frames come late, and gives way to the still pictures if
that does not help. It stops when the page is hidden and rests when nobody moves.

## Put it online

`server/` has a Dockerfile, a Caddy config and the Railway config. In Railway, choose this repository, keep
the root folder of the service at the root of the repository, and set the config file to
`/Desktop/site/server/railway.json`. The security headers come from `build.mjs`.
