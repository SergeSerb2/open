# Zen 1.26b parity spec

One file per area: `docs/desktop/spec/<area>.md`. Area keys match `../zen-browser-tests.md`. Source: Zen 1.26b at revision `a9b6d24f89`, local clone `/home/serge/.cache/open-desktop/zen-src` (read-only; do not edit it).

## File template

```markdown
# <Area name>

Source dirs: <paths in zen-src>. Zen tests: <count> files (see ../zen-browser-tests.md#area-<key>).

## Behaviors
Numbered. One testable behavior each. Cite source as `path:line`.
B1. <trigger> → <observable result>. (`src/zen/.../File.mjs:123`)

## Prefs
| Pref | Default | Effect |

## Shortcuts
| Action | macOS | Windows/Linux | Source |

## Visual values
Sizes, colors, radii, opacity, z-order, CSS variables. Cite the CSS file:line.

## Motion
Animations: property, duration, easing/spring, trigger.

## Platform differences
What differs on macOS, Windows, Linux.

## Firefox dependencies
Each Firefox/Gecko API the area relies on, and the Chromium mechanism that gives the same user-visible result (a guess is marked "guess").

## Parity scenarios
<AREA>-S1: steps → expected. Each must be checkable through an automation socket (state, not pixels), plus an optional capture point for visual review.
```

Rules: facts only, in your own words; no copied code blocks longer than one line. Mark guesses as guesses.
