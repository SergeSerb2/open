# Contrast and color blindness of the Lift colors

Made by `python3 brand/lift/tokens.py`. Do not edit by hand.

**Light**: smallest of all fills is in bold.

| Ground | Color | Text: cloth | field | hover | active | chosen | Quiet text: cloth | hover | Flame text | Focus ring: cloth | active |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| ground | `#f4ecdd` | 12.5 | 11.1 | 10.9 | 14.0 | 13.4 | 5.8 | **5.3** | 5.8 | 5.6 | 6.3 |
| dawn | `#fad8e5` | 11.3 | 10.0 | 9.8 | 13.9 | 12.8 | 5.5 | **5.1** | 5.2 | 5.0 | 6.3 |
| flame | `#ffd5be` | 11.0 | 9.7 | 9.5 | 13.9 | 12.7 | 5.4 | **5.0** | 5.0 | 4.8 | 6.3 |
| sun | `#fde8bd` | 12.2 | 10.8 | 10.6 | 14.0 | 13.3 | 5.7 | **5.3** | 5.7 | 5.5 | 6.3 |
| meadow | `#cee1d4` | 10.9 | 9.6 | 9.5 | 13.9 | 12.6 | 5.4 | **5.0** | 5.0 | 4.8 | 6.3 |
| lagoon | `#bff4f0` | 12.2 | 10.8 | 10.6 | 14.0 | 13.3 | 5.7 | **5.3** | 5.7 | 5.4 | 6.3 |
| sky | `#d4e7f7` | 11.7 | 10.4 | 10.2 | 14.0 | 13.0 | 5.6 | **5.2** | 5.4 | 5.2 | 6.3 |
| dusk | `#e0d8fb` | 10.9 | 9.6 | 9.5 | 13.9 | 12.6 | 5.4 | **5.0** | 5.0 | 4.8 | 6.3 |
| canvas | `#f2eddf` | 12.6 | 11.1 | 10.9 | 14.1 | 13.5 | 5.8 | **5.4** | 5.8 | 5.6 | 6.3 |

Text on the main button: 6.6. Ink on sun: 10.4.

**Dark**: smallest of all fills is in bold.

| Ground | Color | Text: cloth | field | hover | active | chosen | Quiet text: cloth | hover | Flame text | Focus ring: cloth | active |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| ground | `#141a29` | 14.0 | 10.2 | 10.5 | 7.9 | 9.2 | 8.1 | **6.5** | 8.3 | 8.7 | 4.8 |
| dawn | `#482835` | 10.5 | 7.5 | 7.7 | 5.9 | 6.9 | 6.5 | **5.1** | 6.1 | 6.4 | 3.6 |
| flame | `#502611` | 10.5 | 7.6 | 7.8 | 6.0 | 6.9 | 6.5 | **5.1** | 6.2 | 6.5 | 3.6 |
| sun | `#3c301a` | 10.5 | 7.4 | 7.7 | 5.9 | 6.8 | 6.5 | **5.1** | 6.2 | 6.5 | 3.5 |
| meadow | `#192f20` | 11.7 | 8.3 | 8.5 | 6.5 | 7.6 | 7.1 | **5.5** | 6.9 | 7.2 | 3.9 |
| lagoon | `#123835` | 10.5 | 7.5 | 7.7 | 6.0 | 6.9 | 6.5 | **5.1** | 6.2 | 6.5 | 3.6 |
| sky | `#233341` | 10.5 | 7.5 | 7.7 | 5.9 | 6.9 | 6.5 | **5.1** | 6.2 | 6.5 | 3.6 |
| dusk | `#352569` | 10.5 | 7.6 | 7.8 | 6.1 | 7.0 | 6.5 | **5.1** | 6.2 | 6.5 | 3.7 |
| canvas | `#353228` | 10.5 | 7.5 | 7.7 | 5.9 | 6.8 | 6.5 | **5.1** | 6.2 | 6.5 | 3.6 |

Text on the main button: 8.7. Ink on sun: 11.6.

Smallest text contrast in both modes: **4.95** (needed: 4.5).

**Color blindness.** Distance between two cloths (OKLab x 100). Under 2 is hard to tell apart side by side.

| Vision | Light: closest pair | Distance | Dark: closest pair | Distance | Dyes: closest pair | Distance |
|---|---|---:|---|---:|---|---:|
| normal | sun / canvas | 4.2 | sun / canvas | 2.3 | sun / canvas | 9.0 |
| protan | lagoon / canvas | 2.2 | flame / sun | 1.8 | flame / meadow | 6.0 |
| deutan | dawn / lagoon | 1.6 | flame / sun | 1.7 | dawn / lagoon | 8.7 |
| tritan | dawn / sun | 2.4 | lagoon / sky | 1.9 | sun / canvas | 6.6 |

All pairs, smallest distance over the four kinds of vision (light above, dark below):

| | dawn | flame | sun | meadow | lagoon | sky | dusk | canvas |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| dawn |  | 2.5 | 2.4 | 2.6 | 1.6 | 2.6 | 3.4 | 3.9 |
| flame | 3.1 |  | 3.8 | 2.9 | 6.3 | 7.4 | 5.8 | 4.9 |
| sun | 3.0 | 1.7 |  | 5.1 | 6.5 | 6.8 | 5.2 | 2.8 |
| meadow | 3.7 | 2.5 | 2.6 |  | 4.2 | 2.9 | 2.6 | 4.5 |
| lagoon | 1.8 | 5.8 | 4.3 | 3.8 |  | 1.7 | 4.2 | 2.2 |
| sky | 2.3 | 7.8 | 6.6 | 3.3 | 1.9 |  | 2.6 | 4.5 |
| dusk | 8.1 | 11.2 | 5.9 | 5.3 | 4.6 | 2.9 |  | 5.3 |
| canvas | 1.9 | 3.6 | 2.0 | 2.3 | 2.2 | 4.4 | 4.2 |  |
