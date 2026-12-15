# Linux M3 visual review 1

**VERIFIED** on Linux under Xvfb. Open Desktop 160.0.8195.19 on serge-pc WSL x64 and Zen 1.26b (Firefox 162.0) on the arm64 VM. **M3 visual parity is not met.** The largest difference is dark Glance. Design approval remains with the lead.

The local gallery is `.re/visual/linux/index.html`. Run `~/.cache/open-desktop/venv/bin/python Desktop/tools/visual-linux.py` with the local receipts present. It produced 20 pairs. All 60 linked PNGs decoded at 1440 × 900. No resizing, alignment, exclusion mask or theme substitution. Diff brightness is four times the absolute RGB difference, clipped at 255. Percentages count pixels with any original channel difference above 32. These include page rasterization differences and are not a pass threshold.

## Observations

Open comes first. Measurements are in CSS pixels at 1×. Each key identifies `.re/visual/linux/{light,dark}/{open,zen}/KEY.{png,json}`. For the Zen menu use `menu-root.png`. Coordinates start at the top left. Values below use light captures unless stated. D refers to `../spec/design-system.md`. Other spec paths are relative to `../spec/`.

| Key | Open compared with Zen | Light / dark pixels | Spec lines |
|---|---|---|---|
| tabs | Both have 2 Essentials, 2 pins and 3 ordinary tabs. Navigation strip at (50,20) is #fff / #e9e9e9, dark #363840 / #131313. Four visible navigation controls / five. The field shows “Not secure” / a clipped fixture URL. Both Essentials have 81 × 46 fills. | 1.27% / 3.11% | D 133–134, 201, 235–236, urlbar.md 17 |
| folder | Research children start at x23 / 21, width 158 / 160. Label x60.3 / 58.3. Indent from x7 is 16 / 14. Both rows start at y300 and 340. | 1.38% / 3.23% | D 222–226 |
| work | Work active. Switcher matches at (39,865), 110 × 30. Page pane starts at y9 / 8 and measures 1245 × 883 / 1246 × 884. | 1.21% / 3.05% | spaces.md 12, 62 and D 187–190 |
| split | Two top pane toolbars in Zen, zero in Open. Open puts controls along the bottom. Page fill at x800 ends at y862 / 889 inclusive. Pane widths 620 + 619 / 619.5 + 619.5. | 5.66% / 8.66% | ui.md 40 and D 188, 240 |
| glance | Layout reports 996 × 884 / 996.8 × 884. Actual fixture fill spans 898 × 796 / 996 × 884 on the center scans at y400 and x800. The page behind is obscured in Open. At (250,400) the backdrop is #fcfcfe / #ececee, dark #2b2d33 / #131314. | 3.62% / 23.92% | glance.md 39–43 |
| compact | Both hidden sidebar boxes start at x−197 and both content boxes at (8,8). Flat page fill starts at y9 / 8. Top frame at (600,2) is #fff / #e9e9e9, dark #363840 / #131313. | 1.17% / 3.08% | compact_mode.md 48–51 and D 187–190 |
| drawer | Both painted interiors span x5–188. Layout boxes differ, x4 width 186 / x−4 width 202. Open leaves the URL bar at x−183 / Zen x10. First Essential y10 / 90.5. The missing toolbar shifts the entire list up. | 1.22% / 3.84% | compact_mode.md 48–51 and D 165–169 |
| bar | Close Tab result fill at x800 spans y359–402 / 359–403, 44 / 45 solid pixels. Both sample #71affb at (800,400). Open also shows query text and an AI Mode button in the sidebar field. Zen leaves that field empty. | 2.06% / 4.00% | D 152–154 and urlbar.md 89–91 |
| toast | Split limit appears at (8,800), about 170 × 50, two lines, versus (1082,16), about 343 × 42, one line. Open fill #272b30 at (50,804). Zen #1a71e2 at (1250,25), 6 padding, radius 14, 14px/600. | 3.03% / 4.84% | ui.md 44, 56 |
| menu | Right-click on home. Open has three actions in a 177 × 95 popover at x9, radius 10, padding 6. Zen spans x96–316 and y310 to the screen bottom, with submenus and a 2 / 12 Essentials counter. Only the visible extent is measured. | 2.13% / 4.23% | pinned.md 23, folders.md 15 |

Across all 20 pairs the full-width tab row measures 174 × 40 with a 170 × 36 fill, 2px inset and 14px radius. Both use 13.3333px at weight 400. The label element measures 15 / 22.7 high despite matching font sizes. These are element boxes, not glyph heights. The regular sidebar is 186 wide. See D 116, 123, 201 and 222–225. The gallery lists per-state box measurements and six point samples.

## Capture evidence and limits

- The supplied WSL binary was `/home/serge/open-desktop/chromium/src/out/Open/chrome`. Its exact source SHA was **not verified**. Protocol hello returned the versions above. The local runner checkout started at `dcb18240`.
- The local capture driver `.re/visual/linux/run.py` used `Desktop/tests/e2e/` backends, disposable profiles, `bootstrap_start`, and separate FixtureServer instances at fixture.test port 43147. Both loaded the same home, notes, start, Mail, Calendar, Docs, Maps and subsequent state pages. Open used X11 on a private 1600 × 1000 Xvfb screen to avoid window clamping. Zen used its backend's 1440 × 900 Xvfb screen. Both clients and PNGs measured 1440 × 900. Both used reduced motion and separate light and dark launches.
- Both environments reported 96 × 96 dpi via `xdpyinfo`. GTK_THEME was set to Adwaita. Private Fontconfig restricted both to DejaVu Sans and Serif Book/Bold, and Sans Mono Book/Bold/Oblique/Bold Oblique. The effective `fc-list` and `fc-match` inventories in each app's `env.txt` match. Platform and engine rasterization can still differ.
- Geometry comes from `ui.layout`, computed styles and bounding rectangles in the JSON `css` array, and PNG scans. Open sidebar DOM y values are local to its WebUI. Window coordinates use layout or pixels. The drawer used Open's show-sidebar command and Zen's `zen-user-show` attribute as in `Desktop/tools/zen-capture/capture.py:2019–2032`. Hover timing was not measured.
- Both rejected five panes. Zen's shim returned the limit without a visible toast, so the capture invoked its own `gZenUIManager.showToast("zen-split-view-limit-toast")` as identified in `src/zen/split-view/ZenViewSplitter.mjs:1563`. This verifies appearance only. Open displayed its own toast on rejection.
- Open's socket rejected sidebar right-click as unimplemented. CDP sent a right-button press and release to the selected WebUI tab. Zen used Marionette right-click. Zen's `capture.window` omits the native popup, so the gallery uses the private Xvfb root for that frame. All ten states were captured in both themes.
