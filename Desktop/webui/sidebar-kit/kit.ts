// Open Desktop sidebar style kit: view switches and row data.
//   ?theme=light (default) | dark    -> scheme attribute; tokens.css picks
//                                        colors with light-dark() from it.
//   ?state=default (default) | essentials | pinned | pinned-changed | hover
//                                     -> state attribute and the rows below.
// Any other value, or any other parameter, is an error.
//
// Each state reproduces one reference capture (.re/zen-capture/<state>.png,
// see Desktop/tools/zen-capture/README.md): same rows, same order, same
// titles. Titles that contain the reference product's name use "Ben", which
// has the same advance width, so the rest of the label does not move.

const kOptions = {
  theme: ["light", "dark"],
  state: ["default", "essentials", "pinned", "pinned-changed", "hover"],
} as const;
type Param = keyof typeof kOptions;
type State = (typeof kOptions.state)[number];

interface Row {
  label: string;
  selected?: boolean;
  // Pinned tab moved off its pinned URL: shows the reset-pin box.
  changed?: boolean;
  // Static stand-in for :hover (the screenshot has no pointer).
  hover?: boolean;
}

interface View {
  essentials: number;
  pinned: Row[];
  tabs: Row[];
}

const kNotes = "Notes — Ben Capture";
const kHome = "Home — Ben Capture";
const kWork = "Work Space — Ben Capture";
const kGlance = "Glance Target — Local Preview";
const kSplitLeft = "Split Left — Pane A";
const kSplitRight = "Split Right — Pane B";

const kViews: Record<State, View> = {
  default: { essentials: 0, pinned: [], tabs: [{ label: kNotes }, { label: kHome, selected: true }] },
  essentials: { essentials: 6, pinned: [], tabs: [{ label: kNotes }, { label: kHome, selected: true }] },
  pinned: {
    essentials: 0,
    pinned: [{ label: kWork }, { label: kHome, selected: true }, { label: kGlance }],
    tabs: [{ label: kSplitLeft }, { label: kNotes }],
  },
  "pinned-changed": {
    essentials: 0,
    pinned: [{ label: kSplitRight, changed: true }, { label: kHome, selected: true }, { label: kGlance }],
    tabs: [{ label: kSplitLeft }, { label: kNotes }],
  },
  hover: { essentials: 0, pinned: [], tabs: [{ label: kNotes, hover: true }, { label: kHome, selected: true }] },
};

function isParam(name: string): name is Param {
  return Object.hasOwn(kOptions, name);
}

const params = new URLSearchParams(location.search);
for (const name of params.keys()) {
  if (!isParam(name)) {
    throw new Error(`sidebar-kit: unknown parameter "${name}"; use theme or state`);
  }
}

function read(name: Param): string {
  const allowed: readonly string[] = kOptions[name];
  const value = params.get(name) ?? allowed[0];
  if (!allowed.includes(value)) {
    throw new Error(`sidebar-kit: unknown ${name} "${value}"; use ${allowed.join(" or ")}`);
  }
  return value;
}

function isState(value: string): value is State {
  return (kOptions.state as readonly string[]).includes(value);
}

function el(tag: string, name: string, attrs: Record<string, string> = {}): HTMLElement {
  const node = document.createElement(tag);
  node.setAttribute("data-open", name);
  for (const [key, value] of Object.entries(attrs)) {
    node.setAttribute(key, value);
  }
  return node;
}

// Close cross: two 15px arms with round ends (13.5px between the cap
// centers) through the center of a 16px box.
const kCrossPath = "M3.23 3.23 12.77 12.77M12.77 3.23 3.23 12.77";

function svg(viewBox: string, path: string): SVGSVGElement {
  const ns = "http://www.w3.org/2000/svg";
  const root = document.createElementNS(ns, "svg");
  root.setAttribute("viewBox", viewBox);
  const line = document.createElementNS(ns, "path");
  line.setAttribute("d", path);
  root.append(line);
  return root;
}

function tabRow(row: Row, pinned: boolean): HTMLElement {
  const tab = el("div", "tab");
  for (const [flag, on] of [["pinned", pinned], ["selected", row.selected], ["pinned-changed", row.changed], ["hover", row.hover]] as const) {
    if (on) {
      tab.setAttribute(flag, "");
    }
  }
  tab.append(el("span", "tab-icon"));
  if (row.changed) {
    tab.append(el("button", "reset-pin", { "aria-label": "Back to pinned page" }));
  }
  const label = el("span", "tab-label");
  label.textContent = row.label;
  tab.append(label);
  if (!pinned) {
    const close = el("button", "tab-close", { "aria-label": "Close tab" });
    close.append(svg("0 0 16 16", kCrossPath));
    tab.append(close);
  }
  return tab;
}

function find(name: string): HTMLElement {
  const node = document.querySelector<HTMLElement>(`[data-open="${name}"]`);
  if (!node) {
    throw new Error(`sidebar-kit: index.html has no [data-open="${name}"]`);
  }
  return node;
}

// Labels fade at the clipped end only when they overflow, as in the reference.
function markOverflow(): void {
  for (const label of document.querySelectorAll<HTMLElement>('[data-open="tab-label"]')) {
    label.toggleAttribute("overflowing", label.scrollWidth > label.clientWidth);
  }
}

function build(state: State): void {
  const view = kViews[state];
  const essentials = find("essentials");
  for (let i = 1; i <= view.essentials; i++) {
    const tile = el("div", "tab", { essential: "", "aria-label": `Essential ${i}` });
    tile.append(el("span", "tab-icon"));
    essentials.append(tile);
  }
  find("separator").before(...view.pinned.map(row => tabRow(row, true)));
  find("tabs").append(...view.tabs.map(row => tabRow(row, false)));
  // A hovered row means the pointer is in the sidebar (the reference's
  // implicit sidebar hover): URL field buttons and the "Clear" label show.
  find("sidebar").toggleAttribute("hover", [...view.pinned, ...view.tabs].some(row => row.hover));
  markOverflow();
}

const root = document.documentElement;
const state = read("state");
if (!isState(state)) {
  throw new Error(`sidebar-kit: unknown state "${state}"`);
}
root.setAttribute("scheme", read("theme"));
root.setAttribute("state", state);
document.addEventListener("DOMContentLoaded", () => build(state));
