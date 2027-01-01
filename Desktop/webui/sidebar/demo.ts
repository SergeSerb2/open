// Open Desktop sidebar demo: fixture data and local actions, so the real
// front end (render.ts, sidebar.css) runs in a plain browser.
//
//   ?theme=light (default) | dark
//   ?state=default (default) | essentials | pinned | pinned-changed | hover
//          -> the five reference captures (.re/zen-capture/<state>.png):
//             same rows, same order, same titles. Titles that contain the
//             reference product's name use "Ben" (same advance width).
//   ?state=essentials-selected | peek | folders | spaces
//          -> source-ported states with no capture.
//   ?state=pager
//          -> 12 Spaces with themes, 200 tabs in "Research", a locked Space
//             and two Spaces with their own Essentials (space-pager.ts).
//   ?state=drag
//          -> folders, a split, Essentials, a locked Space and 200 tabs in
//             "Long" (drag.ts).
//   ?state=cloths
//          -> five Spaces with the colors of cloths.ts.
//   ?side=left (default) | right
//   ?frame=mac uses the narrow Mac capture and this page's navigation history.
// Any other value or parameter throws.
//
// Clicks change the fixture and render again, as browser snapshots would.

import { mountSidebar } from "./render.js";
import type { DownloadProgress, Item, MoveAnswer, MoveTarget, SidebarActions, SidebarModel, Space, SpacePage, SpaceTheme, Tab } from "./model.js";

const kOptions = {
  theme: ["light", "dark"],
  state: ["default", "essentials", "pinned", "pinned-changed", "hover", "essentials-selected", "peek", "folders", "spaces", "pager", "drag", "cloths"],
  side: ["left", "right"],
  frame: ["default", "mac"],
  rail: ["0", "1"],
} as const;
type Param = keyof typeof kOptions;
type State = (typeof kOptions.state)[number];

const kNotes = "Notes — Ben Capture";
const kHome = "Home — Ben Capture";
const kWork = "Work Space — Ben Capture";
const kGlance = "Glance Target — Local Preview";
const kSplitLeft = "Split Left — Pane A";
const kSplitRight = "Split Right — Pane B";

// Own favicons for the source-ported states (plain shapes, data URIs).
function favicon(color: string, shape: string): string {
  const svg = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16"><${shape} fill="${color}"/></svg>`;
  return `data:image/svg+xml,${encodeURIComponent(svg)}`;
}
const kIconBlue = favicon("#2f6fed", 'rect x="1" y="1" width="14" height="14" rx="4"');
const kIconGreen = favicon("#1f9d55", 'circle cx="8" cy="8" r="7"');
const kIconOrange = favicon("#e8590c", 'path d="M8 1 15 15H1Z"');

let nextId = 0;

interface TabOptions {
  active?: boolean;
  favicon?: string;
  unloaded?: boolean;
  changedUrl?: Tab["changedUrl"];
  peek?: Tab["peek"];
  multiselected?: boolean;
  audible?: boolean;
  splitId?: string;
}

function tab(title: string, options: TabOptions = {}): Tab {
  return {
    kind: "tab",
    id: `tab-${++nextId}`,
    title,
    active: options.active ?? false,
    favicon: options.favicon ?? null,
    unloaded: options.unloaded ?? false,
    changedUrl: options.changedUrl ?? null,
    peek: options.peek ?? null,
    multiselected: options.multiselected ?? false,
    audible: options.audible ?? false,
    splitId: options.splitId ?? null,
  };
}

interface SpaceData {
  space: Space;
  readonly theme?: SpaceTheme;
  // Key in Fixture.containers; without one the Space shows the shared
  // Essentials.
  readonly container?: string;
  pinned: Item[];
  tabs: Tab[];
  // The tab that was active when the Space was last left.
  resume?: string;
}

interface Fixture {
  essentials: Tab[];
  containers?: Record<string, Tab[]>;
  spaces: SpaceData[];
  activeSpaceId: string;
  // Title of the row drawn hovered (static stand-in for :hover).
  hover?: string;
  downloads?: DownloadProgress | null;
}

function oneSpace(pinned: Item[], tabs: Tab[], essentials: Tab[] = []): Fixture {
  return { essentials, spaces: [{ space: { id: "space", name: "Space", icon: null }, pinned, tabs }], activeSpaceId: "space" };
}

const solid = (light: string, dark: string, accentLight: string, accentDark: string): SpaceTheme => ({
  light: [light, light, light],
  dark: [dark, dark, dark],
  accentLight,
  accentDark,
  texture: 1,
});

// Theme colors as the browser resolves them (Desktop/src/open/space_theme.h;
// Desktop/tests/webui/space_theme_check.cc prints them).
const kThemes: readonly SpaceTheme[] = [
  solid("#f9d4d3", "#581f1e", "#f10500", "#e53935"),
  solid("#fde3a2", "#3b3117", "#f7b000", "#fbc02d"),
  solid("#c9e4ca", "#1f3720", "#20bb27", "#43a047"),
  solid("#b3e6ed", "#0f373c", "#00b7ce", "#00acc1"),
  solid("#c5e0f8", "#16344e", "#007ce8", "#1e88e5"),
  solid("#ead6ef", "#4a1b56", "#a405ce", "#8e24aa"),
  solid("#fbd2e0", "#4b2733", "#ff095c", "#f06292"),
  solid("#dcdcdc", "#323232", "#787878", "#787878"),
  solid("#ffff8e", "#343410", "#e7e700", "#ffff00"),
  solid("#d9d9ff", "#0b0b7c", "#0000e7", "#0000ff"),
  solid("#dcdcdc", "#0b0b0b", "#000000", "#000000"),
];

function manySpaces(): Fixture {
  const names = ["Home", "Work", "Travel", "Reading", "Music", "Research", "Garden", "Vault", "Studio", "Client", "Lab", "Archive"];
  const icons = ["🏠", "💼", "✈️", "📚", "🎵", "🔬", "🌱", "🔒", "🎨", "🤝", null, "🗄️"];
  const spaces = names.map((name, index): SpaceData => {
    const pinned = Array.from({ length: index % 3 + 1 }, (_, i) => tab(`${name} pin ${i + 1}`, { favicon: kIconBlue }));
    const count = name === "Research" ? 200 : 4 + index;
    const tabs = Array.from({ length: count }, (_, i) =>
      tab(`${name} tab ${i + 1}`, { favicon: i % 2 ? kIconGreen : kIconOrange, unloaded: i % 3 === 2 }));
    return {
      space: { id: name.toLowerCase(), name, icon: icons[index]!, locked: name === "Vault",
        agent: name === "Travel" ? { name: "Claude Code", paused: false } : null },
      // "Home" has the default theme.
      ...(index ? { theme: kThemes[index - 1]! } : {}),
      ...(name === "Client" || name === "Lab" ? { container: "client" } : {}),
      pinned,
      tabs,
      resume: tabs[name === "Research" ? 150 : 1]!.id,
    };
  });
  const travel = spaces[2]!;
  travel.tabs = travel.tabs.map((item, index) => ({ ...item, active: item.id === travel.resume, agent: index === 0 }));
  return {
    essentials: Array.from({ length: 6 }, (_, i) => tab(`Essential ${i + 1}`, { favicon: kIconBlue })),
    containers: { client: [tab("Client mail", { favicon: kIconOrange }), tab("Client chat", { favicon: kIconGreen })] },
    spaces,
    activeSpaceId: "travel",
  };
}

function dragSpaces(): Fixture {
  const icons = [kIconBlue, kIconGreen, kIconOrange];
  const tabs = (name: string, count: number): Tab[] =>
    Array.from({ length: count }, (_, i) => tab(`${name} ${i + 1}`, { favicon: icons[i % 3]! }));
  const home = tabs("Tab", 9);
  home[1] = { ...home[1]!, active: true };
  home.splice(6, 0, tab("Left pane", { favicon: kIconBlue, splitId: "split" }), tab("Right pane", { favicon: kIconGreen, splitId: "split" }));
  return {
    essentials: tabs("Essential", 4),
    containers: { last: tabs("Last essential", 1) },
    spaces: [
      { space: { id: "empty", name: "Empty", icon: "🌱" }, theme: kThemes[2]!, pinned: [], tabs: [] },
      {
        space: { id: "home", name: "Home", icon: "🏠" },
        pinned: [
          tab("Pin 1", { favicon: kIconBlue }),
          {
            kind: "folder", id: "folder-work", name: "Work", collapsed: false, revealed: [],
            items: [
              ...tabs("Work", 2),
              { kind: "folder", id: "folder-inner", name: "Inner", collapsed: true, revealed: [], items: tabs("Inner", 2) },
            ],
          },
          { kind: "folder", id: "folder-reading", name: "Reading", collapsed: true, revealed: [], items: tabs("Article", 3) },
          tab("Pin 2", { favicon: kIconGreen }),
        ],
        tabs: home,
      },
      { space: { id: "long", name: "Long", icon: "📚" }, theme: kThemes[4]!, pinned: tabs("Long pin", 3), tabs: tabs("Long tab", 200), resume: "" },
      { space: { id: "vault", name: "Vault", icon: "🔒", locked: true }, theme: kThemes[6]!, pinned: [], tabs: tabs("Secret", 3) },
      { space: { id: "last", name: "Last", icon: "🗄️" }, theme: kThemes[5]!, container: "last", pinned: tabs("Last pin", 1), tabs: tabs("Last tab", 2) },
    ],
    activeSpaceId: "home",
  };
}

// Five cloths as the browser resolves them (brand/lift/tokens.py --json).
const kCloths: readonly SpaceTheme[] = [
  solid("#fde9c2", "#3b301a", "#f9b939", "#f9b939"),
  solid("#cde3f5", "#233341", "#5ca4e0", "#5ca4e0"),
  solid("#cee1d4", "#1a3422", "#2b7d44", "#2b7d44"),
  solid("#ffd5be", "#502611", "#ff5e0a", "#ff5e0a"),
  solid("#e0d8fb", "#2e2155", "#6941ea", "#6941ea"),
];

function clothSpaces(): Fixture {
  const names = ["Morning", "Work", "Garden", "Kitchen", "Night"];
  const icons = ["🌤️", "💼", "🌱", "🍳", "🌙"];
  const kWave = favicon("#1a7f8e", 'path d="M1 10q3.5-6 7 0t7 0v5H1z"');
  const kLeaf = favicon("#2b7d44", 'path d="M2 14C2 5 7 2 14 2c0 8-4 12-12 12z"');
  const kNote = favicon("#8a4fd0", 'path d="M6 2h8v3H8v7a3 3 0 1 1-2-2.800z"');
  const kDrop = favicon("#c2410c", 'path d="M8 1c4 5 5 7 5 9a5 5 0 0 1-10 0c0-2 1-4 5-9z"');
  const pages = names.map((name, index): SpaceData => ({
    space: { id: name.toLowerCase(), name, icon: icons[index]! },
    theme: kCloths[index]!,
    pinned: [
      tab("Launch field", { favicon: kWave }),
      {
        kind: "folder", id: `folder-${index}`, name: "Plans", collapsed: false, revealed: [],
        items: [tab("Cloud base", { favicon: kIconBlue }), tab("Crew list", { favicon: kIconOrange })],
      },
      tab("Wind map", { favicon: kIconGreen, unloaded: true }),
    ],
    tabs: [
      tab("Wind at six: almost none", { favicon: kDrop, active: index === 0 }),
      tab("Fabric samples", { favicon: kNote }),
      tab("Knots, step by step", { favicon: kIconGreen }),
      tab("How to fold an envelope", { favicon: kLeaf }),
    ],
  }));
  const essentials = [kIconBlue, kNote, kIconOrange, kLeaf, kWave, kIconGreen].map((icon, i) => tab(`Essential ${i + 1}`, { favicon: icon }));
  return { essentials, spaces: pages, activeSpaceId: "morning", hover: "Knots, step by step" };
}

const kFixtures: Record<State, () => Fixture> = {
  cloths: clothSpaces,
  default: () => oneSpace([], [tab(kNotes), tab(kHome, { active: true })]),
  essentials: () =>
    oneSpace([], [tab(kNotes), tab(kHome, { active: true })], Array.from({ length: 6 }, (_, i) => tab(`Essential ${i + 1}`))),
  pinned: () => oneSpace([tab(kWork), tab(kHome, { active: true }), tab(kGlance)], [tab(kSplitLeft), tab(kNotes)]),
  "pinned-changed": () =>
    oneSpace(
      [tab(kSplitRight, { changedUrl: { favicon: null, title: kWork } }), tab(kHome, { active: true }), tab(kGlance)],
      [tab(kSplitLeft), tab(kNotes)],
    ),
  peek: () =>
    oneSpace(
      [
        tab(kWork, { favicon: kIconGreen, active: true, peek: { favicon: kIconOrange, title: kNotes } }),
        tab(kHome, { peek: { favicon: null, title: kNotes } }),
      ],
      [tab(kNotes)],
      [tab("Mail", { favicon: kIconBlue, peek: { favicon: kIconGreen, title: kNotes } }), tab("Calendar", { favicon: kIconGreen })],
    ),
  hover: () => ({ ...oneSpace([], [tab(kNotes), tab(kHome, { active: true })]), hover: kNotes }),
  "essentials-selected": () =>
    oneSpace([tab(kWork, { favicon: kIconGreen })], [tab(kNotes, { favicon: kIconOrange })], [
      tab("Mail", { favicon: kIconBlue, active: true }),
      tab("Calendar", { favicon: kIconGreen }),
      tab("Chat", { favicon: kIconOrange }),
      tab("Docs"),
    ]),
  folders: () =>
    oneSpace(
      [
        {
          kind: "folder",
          id: "folder-work",
          name: "Work",
          collapsed: false,
          revealed: [],
          items: [tab("Board", { favicon: kIconBlue }), tab("Roadmap", { active: true })],
        },
        { kind: "folder", id: "folder-reading", name: "Reading", collapsed: true, revealed: [], items: [tab("Article"), tab("Paper", { unloaded: true })] },
        tab(kGlance),
      ],
      [tab(kSplitLeft), tab(kNotes, { audible: true })],
    ),
  spaces: () => ({
    essentials: [],
    spaces: [
      { space: { id: "personal", name: "Personal", icon: null }, pinned: [tab(kHome)], tabs: [tab(kNotes, { active: true, multiselected: true }), tab(kSplitLeft, { multiselected: true })] },
      { space: { id: "work", name: "Work", icon: "💼" }, pinned: [tab(kWork, { active: true })], tabs: [tab(kSplitRight, { unloaded: true })] },
      { space: { id: "travel", name: "Travel", icon: "✈️" }, pinned: [], tabs: [] },
    ],
    activeSpaceId: "work",
  }),
  pager: manySpaces,
  drag: dragSpaces,
};

function isParam(name: string): name is Param {
  return Object.hasOwn(kOptions, name);
}

function isState(value: string): value is State {
  return (kOptions.state as readonly string[]).includes(value);
}

const params = new URLSearchParams(location.search);
for (const name of params.keys()) {
  if (!isParam(name)) {
    throw new Error(`sidebar demo: unknown parameter "${name}"; use ${Object.keys(kOptions).join(", ")}`);
  }
}

function read(name: Param): string {
  const allowed: readonly string[] = kOptions[name];
  const value = params.get(name) ?? allowed[0]!;
  if (!allowed.includes(value)) {
    throw new Error(`sidebar demo: unknown ${name} "${value}"; use ${allowed.join(", ")}`);
  }
  return value;
}

const state = read("state");
if (!isState(state)) {
  throw new Error(`sidebar demo: unknown state "${state}"`);
}
document.documentElement.setAttribute("scheme", read("theme"));
document.documentElement.setAttribute("side", read("side"));
if (read("rail") === "1") {
  document.documentElement.setAttribute("rail", "1");
}

if (read("frame") === "mac") {
  document.documentElement.setAttribute("frame", "mac");
  const back = document.querySelector<HTMLButtonElement>('[action="back"]')!;
  const forward = document.querySelector<HTMLButtonElement>('[action="forward"]')!;
  const updateHistory = () => {
    back.disabled = !window.navigation.canGoBack;
    forward.disabled = !window.navigation.canGoForward;
  };
  back.onclick = () => history.back();
  forward.onclick = () => history.forward();
  window.navigation.addEventListener("currententrychange", updateHistory);
  updateHistory();
}

export const fixture = kFixtures[state]();

function activeSpace(): SpaceData {
  return fixture.spaces.find(data => data.space.id === fixture.activeSpaceId)!;
}

function allTabs(items: readonly Item[]): Tab[] {
  return items.flatMap(item => (item.kind === "tab" ? [item] : allTabs(item.items)));
}

// A locked Space sends no titles (sidebar_ui.cc MakeRow).
function conceal(tabs: readonly Tab[]): Tab[] {
  return tabs.map(item => ({ ...item, title: "Locked", favicon: null, active: false }));
}

// The browser sends a page again only when it changed (sidebar_ui.cc
// SendSpaces), so an unchanged page stays the same object.
const sentPages = new Map<string, SpacePage>();
function pageOf(data: SpaceData): SpacePage {
  const active = data === activeSpace();
  const page: SpacePage = {
    id: data.space.id,
    theme: data.theme ?? null,
    essentials: data.container ?? "",
    resumeTab: active || data.space.locked ? null : data.resume ?? null,
    pinned: active ? [] : data.space.locked ? conceal(allTabs(data.pinned)) : data.pinned,
    tabs: active ? [] : data.space.locked ? conceal(data.tabs) : data.tabs,
  };
  const sent = sentPages.get(page.id);
  if (sent && JSON.stringify(sent) === JSON.stringify(page)) {
    return sent;
  }
  sentPages.set(page.id, page);
  return page;
}

let serial = 0;
function model(): SidebarModel {
  const space = activeSpace();
  const container = space.container ?? "";
  const essentials = new Map(Object.entries({ "": fixture.essentials, ...fixture.containers }));
  return {
    serial,
    essentials: essentials.get(container)!,
    pages: fixture.spaces.map(pageOf),
    otherEssentials: new Map([...essentials].filter(([key]) => key !== container)),
    spaces: fixture.spaces.map(data => data.space),
    activeSpaceId: fixture.activeSpaceId,
    pinned: space.space.locked ? conceal(allTabs(space.pinned)) : space.pinned,
    tabs: space.space.locked ? conceal(space.tabs) : space.tabs,
    ...(fixture.downloads !== undefined ? { downloads: fixture.downloads } : {}),
  };
}

// Replaces one tab wherever it is (Essentials, pinned, folders, tabs).
export function updateTab(id: string, change: (tab: Tab) => Tab | null): void {
  const visit = (items: readonly Item[]): Item[] =>
    items.flatMap<Item>(item => {
      if (item.kind === "folder") {
        return [{ ...item, items: visit(item.items) }];
      }
      const next = item.id === id ? change(item) : item;
      return next ? [next] : [];
    });
  fixture.essentials = visit(fixture.essentials) as Tab[];
  for (const [key, tabs] of Object.entries(fixture.containers ?? {})) {
    fixture.containers![key] = visit(tabs) as Tab[];
  }
  for (const data of fixture.spaces) {
    data.pinned = visit(data.pinned);
    data.tabs = visit(data.tabs) as Tab[];
  }
}

function everyEssential(): Tab[] {
  return [...fixture.essentials, ...Object.values(fixture.containers ?? {}).flat()];
}

function everyTab(): Tab[] {
  return [...everyEssential(), ...fixture.spaces.flatMap(data => [...allTabs(data.pinned), ...data.tabs])];
}

function enterSpace(id: string): void {
  const left = activeSpace();
  const active = [...allTabs(left.pinned), ...left.tabs].find(item => item.active);
  if (active) {
    left.resume = active.id;
  }
  fixture.activeSpaceId = id;
  const { resume, space } = activeSpace();
  for (const item of everyTab()) {
    if (resume && item.active !== (item.id === resume && !space.locked)) {
      updateTab(item.id, current => ({ ...current, active: !item.active }));
    }
  }
}

// What the front end reported, for Desktop/tests/webui.
export const log = {
  settled: [] as string[],
  blends: [] as Array<[string, string, number]>,
  locked: [] as string[],
  library: [] as Array<{ target: "default" | "downloads" | "warning" }>,
};

function stopColor(id: string, index: 0 | 1 | 2): string {
  const theme = fixture.spaces.find(data => data.space.id === id)!.theme;
  return theme ? `light-dark(${theme.light[index]}, ${theme.dark[index]})` : "var(--open-window-bg)";
}

// How the browser side answers a move, for Desktop/tests/webui. The model and
// the reply use two pipes, so either can come first.
export const native = { delay: 12, modelFirst: true, refuse: "", moves: [] as Array<{ ids: readonly string[]; target: MoveTarget; error: string | null }> };

const wait = (ms: number): Promise<void> => new Promise(resolve => setTimeout(resolve, ms));

type Folder = Extract<Item, { kind: "folder" }>;

function findFolder(items: readonly Item[], id: string): Folder | null {
  for (const item of items) {
    if (item.kind === "folder") {
      const found = item.id === id ? item : findFolder(item.items, id);
      if (found) {
        return found;
      }
    }
  }
  return null;
}

// Puts items at a target, with the checks of TabActions::MoveItems. Returns
// why they cannot move.
function put(items: readonly Item[], target: MoveTarget): string | null {
  const ids = new Set(items.map(item => item.id));
  const data = fixture.spaces.find(entry => entry.space.id === target.space);
  if (target.section === "essential" ? target.space !== null : !data) {
    return "unknown-space";
  }
  if (activeSpace().space.locked || data?.space.locked) {
    return "space-locked";
  }
  const folder = target.folder === null ? null : findFolder(data!.pinned, target.folder);
  if (target.folder !== null && !folder) {
    return "unknown-folder";
  }
  if (folder?.liveFolder) {
    return "live-folder";
  }
  if (items.some(item => item.kind === "folder" && target.section !== "pinned")) {
    return "unsupported-section";
  }
  if (target.folder && items.some(item => item.id === target.folder || (item.kind === "folder" && findFolder(item.items, target.folder!)))) {
    return "folder-cycle";
  }
  const { container } = activeSpace();
  const essentials = container ? fixture.containers![container]! : fixture.essentials;
  const place = target.section === "essential" ? essentials : folder ? folder.items : target.section === "pinned" ? data!.pinned : data!.tabs;
  const rest = place.filter(item => !ids.has(item.id));
  const countTiles = (list: readonly Item[]): number => {
    let n = 0;
    const splits = new Set<string>();
    for (const item of list) {
      if (item.kind === "tab" && item.splitId) {
        if (!splits.has(item.splitId)) {
          splits.add(item.splitId);
          n++;
        }
      } else {
        n++;
      }
    }
    return n;
  };
  if (target.section === "essential" && countTiles(rest) + countTiles(items) > 12) {
    return "essentials-limit";
  }
  // The default place: new arrivals go to the top of the tabs. Among the pinned
  // items they go below the other tabs and above the folders.
  let index = rest.length;
  if (target.neighbor === null && target.section !== "essential" && items[0]!.kind === "tab") {
    index = target.section === "normal" || everyEssential().includes(items[0]!) ? 0
      : rest.map(item => item.kind).lastIndexOf("tab") + 1;
  } else if (target.neighbor !== null) {
    index = rest.findIndex(item => item.id === target.neighbor);
    if (index < 0) {
      return "invalid-neighbor";
    }
    if (!target.before) {
      const split = (rest[index] as Tab).splitId;
      do {
        index++;
      } while (split && (rest[index] as Tab | undefined)?.splitId === split);
    }
  }
  rest.splice(index, 0, ...items);
  const drop = (list: readonly Item[]): Item[] => list.filter(item => !ids.has(item.id))
    .map(item => item.kind === "folder" ? { ...item, items: item.id === folder?.id ? rest : drop(item.items) } : item);
  fixture.essentials = drop(fixture.essentials) as Tab[];
  for (const [key, tabs] of Object.entries(fixture.containers ?? {})) {
    fixture.containers![key] = drop(tabs) as Tab[];
  }
  for (const entry of fixture.spaces) {
    entry.pinned = drop(entry.pinned);
    entry.tabs = drop(entry.tabs) as Tab[];
  }
  if (target.section === "essential" && container) {
    fixture.containers![container] = rest as Tab[];
  } else if (target.section === "essential") {
    fixture.essentials = rest as Tab[];
  } else if (!folder) {
    data![target.section === "pinned" ? "pinned" : "tabs"] = rest as Tab[];
  }
  return null;
}

async function answer(ids: readonly string[], items: readonly Item[], target: MoveTarget): Promise<MoveAnswer> {
  await wait(native.delay);
  const error = native.refuse || put(items, target);
  native.moves.push({ ids, target, error });
  if (error) {
    return { error, shown: 0 };
  }
  const shown = serial + 1;
  if (native.modelFirst) {
    update();
    await wait(native.delay);
  } else {
    void wait(native.delay).then(update);
  }
  return { error: null, shown };
}

function updateAgent(id: string, agent: Space["agent"]): void {
  const data = fixture.spaces.find(item => item.space.id === id)!;
  data.space = { ...data.space, agent };
  update();
}

export const actions: SidebarActions = {
  stopAgent: id => updateAgent(id, null),
  continueAgent: id => updateAgent(id, { ...activeSpace().space.agent!, paused: false }),
  activate(id, _split, toggleSelection = false) {
    const all = everyTab();
    const target = all.find(item => item.id === id);
    if (!target) {
      return;
    }
    if (!toggleSelection) {
      const group = target.splitId ? new Set(all.filter(t => t.splitId === target.splitId).map(t => t.id)) : new Set([id]);
      for (const item of all) {
        updateTab(item.id, current => ({
          ...current,
          active: current.id === id,
          unloaded: group.has(current.id) ? false : current.unloaded,
          multiselected: group.size > 1 && group.has(current.id),
        }));
      }
      update();
      return;
    }
    const selected = new Set(all.filter(item => item.active || item.multiselected).map(item => item.id));
    const group = target.splitId ? all.filter(t => t.splitId === target.splitId).map(t => t.id) : [id];
    let nextActive = all.find(item => item.active)?.id ?? "";
    if (selected.has(id)) {
      if (selected.size <= group.length) {
        return;
      }
      for (const gid of group) {
        selected.delete(gid);
      }
      if (group.includes(nextActive)) {
        nextActive = all.find(item => selected.has(item.id))?.id ?? "";
      }
    } else {
      for (const gid of group) {
        selected.add(gid);
      }
    }
    for (const item of all) {
      updateTab(item.id, current => ({
        ...current,
        active: current.id === nextActive,
        unloaded: current.id === nextActive ? false : current.unloaded,
        multiselected: selected.size > 1 && selected.has(current.id),
      }));
    }
    update();
  },
  selectRange(ids, additive) {
    const all = everyTab();
    const active = all.find(item => item.active);
    if (!active) {
      return;
    }
    const selected = new Set<string>(additive ? all.filter(item => item.active || item.multiselected).map(item => item.id) : []);
    const addWithSplit = (tid: string): void => {
      const found = all.find(item => item.id === tid);
      if (!found) return;
      if (found.splitId) {
        for (const pane of all) {
          if (pane.splitId === found.splitId) selected.add(pane.id);
        }
      } else {
        selected.add(found.id);
      }
    };
    addWithSplit(active.id);
    for (const id of ids) {
      addWithSplit(id);
    }
    for (const item of all) {
      updateTab(item.id, current => ({
        ...current,
        multiselected: selected.size > 1 && selected.has(current.id),
      }));
    }
    update();
  },
  close(id) {
    updateTab(id, () => null);
    update();
  },
  moveItems(ids, target) {
    const items = ids.flatMap((id): Item[] => {
      const found = everyTab().find(item => item.id === id);
      return found ? found.splitId ? everyTab().filter(item => item.splitId === found.splitId) : [found]
        : fixture.spaces.flatMap(data => findFolder(data.pinned, id) ?? []);
    });
    return answer(ids, items, target);
  },
  openDropped(target, data) {
    const links = data.getData("text/uri-list").split(/\r?\n/).filter(line => line && !line.startsWith("#"));
    const titles = links.length ? links : data.files.length ? [...data.files].map(file => file.name) : [data.getData("text/plain")];
    return answer([], titles.map(title => tab(title)), target);
  },
  newTab() {
    for (const item of everyTab()) {
      updateTab(item.id, current => ({ ...current, active: false, multiselected: false }));
    }
    activeSpace().tabs.unshift(tab("New Tab", { active: true }));
    update();
  },
  closeUnpinned() {
    const space = activeSpace();
    space.tabs = space.tabs.filter(item => item.active || item.multiselected || item.audible);
    update();
  },
  resetPinnedTab(id) {
    updateTab(id, current => ({ ...current, title: current.changedUrl!.title, favicon: current.changedUrl!.favicon, changedUrl: null }));
    update();
  },
  unloadTab(id) {
    updateTab(id, current => ({ ...current, unloaded: true }));
    update();
  },
  toggleFolder(id) {
    // As sidebar_ui.cc ToggleFolder.
    if (!fixture.spaces.some(data => !data.space.locked && findFolder(data.pinned, id))) {
      return;
    }
    const visit = (items: Item[]): Item[] =>
      items.map(item => {
        if (item.kind !== "folder") {
          return item;
        }
        const children = visit([...item.items]);
        if (item.id !== id) {
          return {...item, items: children};
        }
        const active = (child: Item): readonly string[] => child.kind === "folder"
          ? child.collapsed ? child.revealed : child.items.flatMap(active)
          : child.active || child.multiselected ? [child.id] : [];
        const revealed = item.collapsed ? [] : children.flatMap(active);
        return {...item, collapsed: !item.collapsed, revealed, items: children};
      });
    for (const data of fixture.spaces) {
      data.pinned = visit(data.pinned);
    }
    update();
  },
  unloadFolder(id) {
    const unload = (items: readonly Item[]): Item[] => items.map(item => (
      item.kind === "tab" ? {...item, active: false, unloaded: true}
        : {...item, revealed: [], items: unload(item.items)}));
    const visit = (items: readonly Item[]): Item[] => items.map(item => {
      if (item.kind === "tab") {
        return item;
      }
      return item.id === id ?
        {...item, collapsed: true, revealed: [], items: unload(item.items)} :
        {...item, items: visit(item.items)};
    });
    for (const data of fixture.spaces) {
      data.pinned = visit(data.pinned);
    }
    update();
  },
  switchSpace(id) {
    enterSpace(id);
    update();
  },
  settleSpace(id) {
    log.settled.push(id);
    enterSpace(id);
    if (activeSpace().space.locked) {
      log.locked.push(id);
    }
    update();
    return Promise.resolve();
  },
  // The page background stands in for the window frame.
  blendSpaces(from, to, progress) {
    log.blends.push([from, to, progress]);
    const mixStop = (index: 0 | 1 | 2) =>
      `color-mix(in srgb, ${stopColor(to, index)} ${progress * 100}%, ${stopColor(from, index)})`;
    const s0 = mixStop(0), s1 = mixStop(1), s2 = mixStop(2);
    document.body.style.background = s0 === s1 && s1 === s2
      ? s0
      : `linear-gradient(180deg, ${s0} 0%, ${s1} 50%, ${s2} 100%)`;
  },
  openSpaceMenu(id) {
    console.info(`sidebar demo: Space menu for ${id}`);
  },
  openLibrary(target?: "downloads" | "warning") {
    log.library.push({ target: target ?? "default" });
    if (target === "downloads" && fixture.downloads && fixture.downloads.badge !== "none" && !fixture.downloads.needsAnswer) {
      fixture.downloads = fixture.downloads.ring === "none" ? null : {
        ...fixture.downloads,
        badge: "none",
        justCompleted: false,
      };
      update();
    }
    console.info("sidebar demo: Library");
  },
  createNew() {
    console.info("sidebar demo: create new");
  },
};

const view = document.querySelector<HTMLElement>('[data-demo="sidebar-view"]')!;
// The answer to a question about a drag is a message from the browser. It takes
// time, also for an action that a flow puts in place of the one above.
const late = <Args extends unknown[], T>(ask?: (...args: Args) => Promise<T>) => ask && (async (...args: Args): Promise<T> => {
  const answer = await ask(...args);
  await wait(native.delay);
  return answer;
});
export const { render, moveSelected } = mountSidebar(view, new Proxy(actions, {
  get: (_, name: keyof SidebarActions) => name === "dragOffer" ? late(actions.dragOffer) : name === "dragOut" ? late(actions.dragOut) : actions[name],
}));

// The URL field stand-in shows its buttons while the pointer is anywhere in
// the column, as the sidebar's implicit hover does.
new MutationObserver(() => document.body.toggleAttribute("implicit-hover", view.hasAttribute("implicit-hover"))).observe(view, {
  attributes: true,
  attributeFilter: ["implicit-hover"],
});

export function update(): void {
  serial++;
  render(model());
}

update();

if (fixture.hover !== undefined) {
  const row = [...view.querySelectorAll<HTMLElement>('[data-open="tab"]')].find(node => node.getAttribute("aria-label") === fixture.hover)!;
  row.setAttribute("hover", "");
  view.setAttribute("implicit-hover", "");
}
