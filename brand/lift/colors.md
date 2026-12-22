# Contrast and color blindness of the Lift colors

Made by `python3 brand/lift/tokens.py`. Do not edit by hand.

**Light**: smallest of all fills is in bold.

| Ground | Color | Text: cloth | field | hover | active | chosen | Quiet text: cloth | hover | Flame text | Focus ring: cloth | active |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| ground | `#f4ecdd` | 12.5 | 11.1 | 10.9 | 14.0 | 13.4 | 5.9 | **5.4** | 5.8 | 5.6 | 6.3 |
| sail | `#fffcf5` | 14.2 | 12.5 | 12.3 | 14.2 | 14.2 | 6.2 | **5.8** | 6.7 | 6.4 | 6.4 |
| dawn | `#f9d3e2` | 10.9 | 9.7 | 9.5 | 13.9 | 12.6 | 5.4 | 5.0 | **5.0** | 4.8 | 6.3 |
| flame | `#ffd5be` | 11.0 | 9.7 | 9.5 | 13.9 | 12.7 | 5.4 | **5.0** | 5.0 | 4.8 | 6.3 |
| sun | `#fde9c2` | 12.4 | 10.9 | 10.7 | 14.0 | 13.3 | 5.8 | **5.4** | 5.7 | 5.5 | 6.3 |
| meadow | `#cee1d4` | 10.9 | 9.6 | 9.5 | 13.9 | 12.6 | 5.4 | 5.0 | **5.0** | 4.8 | 6.3 |
| lagoon | `#b5f2ed` | 12.0 | 10.6 | 10.4 | 14.0 | 13.1 | 5.7 | **5.3** | 5.5 | 5.3 | 6.3 |
| sky | `#cde3f5` | 11.3 | 10.0 | 9.8 | 13.9 | 12.8 | 5.5 | **5.1** | 5.2 | 5.0 | 6.3 |
| dusk | `#e0d8fb` | 10.9 | 9.6 | 9.5 | 13.9 | 12.6 | 5.4 | 5.0 | **5.0** | 4.8 | 6.3 |
| canvas | `#efeada` | 12.3 | 10.8 | 10.6 | 14.0 | 13.3 | 5.8 | **5.3** | 5.7 | 5.5 | 6.3 |

Text on the main button: 6.6. Ink on sun: 10.4.

**Dark**: smallest of all fills is in bold.

| Ground | Color | Text: cloth | field | hover | active | chosen | Quiet text: cloth | hover | Flame text | Focus ring: cloth | active |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| ground | `#141a29` | 14.0 | 10.2 | 10.5 | 7.9 | 9.2 | 8.2 | **6.6** | 8.3 | 8.7 | 4.8 |
| sail | `#2f384c` | 9.6 | 6.9 | 7.1 | 5.5 | 6.3 | 6.1 | **4.8** | 5.6 | 5.9 | 3.3 |
| dawn | `#482834` | 10.5 | 7.5 | 7.7 | 6.0 | 6.9 | 6.6 | **5.1** | 6.2 | 6.5 | 3.6 |
| flame | `#502611` | 10.5 | 7.6 | 7.8 | 6.0 | 7.0 | 6.5 | **5.1** | 6.2 | 6.5 | 3.6 |
| sun | `#3b301a` | 10.5 | 7.5 | 7.7 | 5.9 | 6.8 | 6.6 | **5.1** | 6.2 | 6.5 | 3.6 |
| meadow | `#1a3422` | 11.0 | 7.8 | 8.1 | 6.2 | 7.2 | 6.8 | **5.3** | 6.5 | 6.8 | 3.7 |
| lagoon | `#123734` | 10.5 | 7.5 | 7.8 | 6.0 | 6.9 | 6.5 | **5.1** | 6.2 | 6.5 | 3.6 |
| sky | `#233341` | 10.5 | 7.5 | 7.7 | 5.9 | 6.9 | 6.6 | **5.1** | 6.2 | 6.5 | 3.6 |
| dusk | `#2e2155` | 11.6 | 8.4 | 8.6 | 6.6 | 7.6 | 7.1 | **5.6** | 6.9 | 7.2 | 4.0 |
| canvas | `#353228` | 10.5 | 7.4 | 7.7 | 5.9 | 6.8 | 6.6 | **5.1** | 6.2 | 6.5 | 3.5 |

Text on the main button: 8.7. Ink on sun: 10.4.

Smallest text contrast in both modes: **4.76** (needed: 4.5).

Any other Space color in light: text 9.45 or more, quiet text 5.00 or more (at `#80552a`, strength 0.5).

Any other Space color in dark: text 5.87 or more, quiet text 5.08 or more (at `#bfbfaa`, strength 0.7).

**Color blindness.** Distance between two cloths (OKLab x 100). Under 2 is hard to tell apart side by side.

| Vision | Light: closest pair | Distance | Dark: closest pair | Distance | Dyes: closest pair | Distance |
|---|---|---:|---|---:|---|---:|
| normal | sun / canvas | 3.4 | sun / canvas | 2.2 | sun / canvas | 9.0 |
| protan | sky / dusk | 2.5 | meadow / canvas | 1.0 | flame / meadow | 6.0 |
| deutan | sky / dusk | 1.1 | dawn / lagoon | 1.7 | dawn / lagoon | 8.7 |
| tritan | dawn / flame | 1.3 | meadow / sky | 1.8 | sun / canvas | 6.6 |

All pairs, smallest distance over the four kinds of vision (light above, dark below):

| | dawn | flame | sun | meadow | lagoon | sky | dusk | canvas |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| dawn |  | 1.3 | 4.1 | 1.7 | 1.8 | 3.1 | 3.5 | 4.2 |
| flame | 3.1 |  | 4.0 | 2.9 | 6.2 | 7.3 | 5.8 | 3.9 |
| sun | 2.9 | 1.7 |  | 5.1 | 5.8 | 7.8 | 5.3 | 1.9 |
| meadow | 3.1 | 2.6 | 1.4 |  | 3.5 | 2.1 | 2.6 | 3.5 |
| lagoon | 1.7 | 5.7 | 4.3 | 2.2 |  | 2.3 | 3.4 | 2.6 |
| sky | 2.6 | 7.9 | 6.6 | 1.8 | 1.9 |  | 1.1 | 5.4 |
| dusk | 7.9 | 10.9 | 5.7 | 3.5 | 5.0 | 3.6 |  | 4.4 |
| canvas | 1.8 | 3.6 | 1.9 | 1.0 | 2.1 | 4.5 | 4.2 |  |
