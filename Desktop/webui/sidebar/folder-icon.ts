// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Open Desktop sidebar: folder icon (back sheet, front sheet, icon slot, active dots).
// Adapted from Zen, commit a9b6d24f890de22ec0ea6b547d278431a2c02ed1:
//   src/zen/folders/ZenFolder.mjs (nsZenFolder.rawIcon)
// Changes: Zen's --zen-folder-* properties are --open-folder-*; the gradients
// get per-instance ids; fallback RSS icon is our own inline SVG path.

const kNs = "http://www.w3.org/2000/svg";

const kBackPath =
  "M8 5.625H11.9473C12.4866 5.625 13.0105 5.80861 13.4316 6.14551L14.2881 6.83105C14.9308 7.34508 15.7298 7.625 16.5527 7.625H20C21.3117 7.625 22.375 8.68832 22.375 10V20C22.375 21.3117 21.3117 22.375 20 22.375H8C6.68832 22.375 5.625 21.3117 5.625 20V8C5.625 6.68832 6.68832 5.625 8 5.625Z";

let gradientCount = 0;

function node(tag: string, attrs: Record<string, string>, ...children: SVGElement[]): SVGElement {
  const element = document.createElementNS(kNs, tag);
  for (const [name, value] of Object.entries(attrs)) {
    element.setAttribute(name, value);
  }
  element.append(...children);
  return element;
}

function gradient(id: string, y1: string): SVGElement {
  return node(
    "linearGradient",
    { gradientUnits: "userSpaceOnUse", x1: "14", y1, x2: "14", y2: "22.375", id },
    node("stop", { offset: "0", "stop-color": "rgb(255, 255, 255)" }),
    node("stop", { offset: "1", "stop-color": "rgb(0, 0, 0)" }),
  );
}

// Own 11x11 RSS glyph placed at (8.5, 10.5) inside the 27x27 folder icon.
function rssGlyph(): SVGElement {
  return node(
    "g",
    {
      class: "live-rss-glyph",
      transform: "translate(9.5, 11.5) scale(0.56)",
      style: "display: none; stroke: var(--open-folder-stroke); fill: none; stroke-width: 2; stroke-linecap: round;",
    },
    node("circle", { cx: "3", cy: "13", r: "1.6", style: "fill: var(--open-folder-stroke); stroke: none;" }),
    node("path", { d: "M2.5 8.2A5.3 5.3 0 0 1 7.8 13.5" }),
    node("path", { d: "M2.5 3.5A10 10 0 0 1 12.5 13.5" }),
  );
}

// Own 11x11 branch glyph for GitHub Live Folders (hard rule 1).
function githubGlyph(): SVGElement {
  return node(
    "g",
    {
      class: "live-github-glyph",
      transform: "translate(9.5, 11.5) scale(0.56)",
      style: "display: none; stroke: var(--open-folder-stroke); fill: none; stroke-width: 1.8; stroke-linecap: round;",
    },
    node("circle", { cx: "4.5", cy: "4", r: "1.8" }),
    node("circle", { cx: "4.5", cy: "12.5", r: "1.8" }),
    node("circle", { cx: "11.5", cy: "12.5", r: "1.8" }),
    node("path", { d: "M4.5 5.8v4.9M11.5 10.7V7.5a2 2 0 0 0-2-2H7.2" }),
  );
}

// state "open" skews the sheets apart (sidebar.css); active shows the dots
// in place of the icon when a collapsed folder holds the active tab.
export function folderIcon(): SVGElement {
  const back = `open-folder-back-${++gradientCount}`;
  const front = `open-folder-front-${gradientCount}`;
  const stroke = "stroke-width: 1.5px; stroke: var(--open-folder-stroke); fill-opacity: 0.1;";
  const rect = { x: "5.625", y: "9.625", width: "16.75", height: "12.75", rx: "2.375" };
  return node(
    "svg",
    { width: "28", height: "28", viewBox: "0 0 27 27", fill: "none" },
    node("defs", {}, gradient(back, "5.625"), gradient(front, "9.625")),
    node("path", { class: "back", d: kBackPath, style: "fill: var(--open-folder-behind-bg);" }),
    node("path", { class: "back", d: kBackPath, style: `${stroke} fill: url(#${back});` }),
    node("rect", { class: "front", ...rect, style: "fill: var(--open-folder-front-bg);" }),
    node("rect", { class: "front", ...rect, style: `${stroke} fill: url(#${front});` }),
    node(
      "g",
      { class: "icon" },
      node("image", { href: "", x: "8.5", y: "10.5", width: "11", height: "11", preserveAspectRatio: "xMidYMid meet" }),
      rssGlyph(),
      githubGlyph(),
    ),
    node(
      "g",
      { class: "dots", style: "fill: var(--open-folder-stroke);" },
      node("ellipse", { cx: "10", cy: "16", rx: "1.25", ry: "1.25" }),
      node("ellipse", { cx: "14", cy: "16", rx: "1.25", ry: "1.25" }),
      node("ellipse", { cx: "18", cy: "16", rx: "1.25", ry: "1.25" }),
    ),
  );
}

export function updateFolderIcon(
  svg: Element,
  liveFolder?: { readonly type: string; readonly icon: string | null } | null,
): void {
  const image = svg.querySelector<SVGImageElement>("g.icon > image");
  const rss = svg.querySelector<SVGGElement>("g.icon > g.live-rss-glyph");
  const github = svg.querySelector<SVGGElement>("g.icon > g.live-github-glyph");
  if (!image || !rss || !github) {
    return;
  }
  if (liveFolder?.icon) {
    image.setAttribute("href", liveFolder.icon);
    image.style.display = "";
    rss.style.display = "none";
    github.style.display = "none";
  } else if (liveFolder?.type === "rss") {
    image.setAttribute("href", "");
    image.style.display = "none";
    rss.style.display = "";
    github.style.display = "none";
  } else if (liveFolder?.type.startsWith("github:")) {
    image.setAttribute("href", "");
    image.style.display = "none";
    rss.style.display = "none";
    github.style.display = "";
  } else {
    image.setAttribute("href", "");
    image.style.display = "none";
    rss.style.display = "none";
    github.style.display = "none";
  }
}
