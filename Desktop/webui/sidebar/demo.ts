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
// Any other value or parameter throws.
//
// Clicks change the fixture and render again, as browser snapshots would.

import { mountSidebar } from "./render.js";
import type { Item, SidebarActions, SidebarModel, Space, Tab } from "./model.js";

const kOptions = {
  theme: ["light", "dark"],
  state: ["default", "essentials", "pinned", "pinned-changed", "hover", "essentials-selected", "peek", "folders", "spaces"],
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
  };
}

interface SpaceData {
  readonly space: Space;
  pinned: Item[];
  tabs: Tab[];
}

interface Fixture {
  essentials: Tab[];
  spaces: SpaceData[];
  activeSpaceId: string;
  // Title of the row drawn hovered (static stand-in for :hover).
  hover?: string;
}

function oneSpace(pinned: Item[], tabs: Tab[], essentials: Tab[] = []): Fixture {
  return { essentials, spaces: [{ space: { id: "space", name: "Space", icon: null }, pinned, tabs }], activeSpaceId: "space" };
}

const kFixtures: Record<State, () => Fixture> = {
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
    throw new Error(`sidebar demo: unknown parameter "${name}"; use theme or state`);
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

const fixture = kFixtures[state]();

function activeSpace(): SpaceData {
  return fixture.spaces.find(data => data.space.id === fixture.activeSpaceId)!;
}

function allTabs(items: readonly Item[]): Tab[] {
  return items.flatMap(item => (item.kind === "tab" ? [item] : allTabs(item.items)));
}

function model(): SidebarModel {
  const space = activeSpace();
  return {
    essentials: fixture.essentials,
    spaces: fixture.spaces.map(data => data.space),
    activeSpaceId: fixture.activeSpaceId,
    pinned: space.pinned,
    tabs: space.tabs,
  };
}

// Replaces one tab wherever it is (Essentials, pinned, folders, tabs).
function updateTab(id: string, change: (tab: Tab) => Tab | null): void {
  const visit = (items: readonly Item[]): Item[] =>
    items.flatMap<Item>(item => {
      if (item.kind === "folder") {
        return [{ ...item, items: visit(item.items) }];
      }
      const next = item.id === id ? change(item) : item;
      return next ? [next] : [];
    });
  fixture.essentials = visit(fixture.essentials) as Tab[];
  for (const data of fixture.spaces) {
    data.pinned = visit(data.pinned);
    data.tabs = visit(data.tabs) as Tab[];
  }
}

function everyTab(): Tab[] {
  return [...fixture.essentials, ...fixture.spaces.flatMap(data => [...allTabs(data.pinned), ...data.tabs])];
}

const actions: SidebarActions = {
  activate(id) {
    for (const item of everyTab()) {
      updateTab(item.id, current => ({ ...current, active: current.id === id, unloaded: current.id === id ? false : current.unloaded, multiselected: false }));
    }
    update();
  },
  close(id) {
    updateTab(id, () => null);
    update();
  },
  async dropLink(id, url) {
    if (!/^https?:\/\//.test(url)) {
      return false;
    }
    updateTab(id, current => ({ ...current, title: url, favicon: null, unloaded: false }));
    update();
    return true;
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
    fixture.activeSpaceId = id;
    update();
  },
  openSpaceMenu(id) {
    console.info(`sidebar demo: Space menu for ${id}`);
  },
  openLibrary() {
    console.info("sidebar demo: Library");
  },
  createNew() {
    console.info("sidebar demo: create new");
  },
};

const view = document.querySelector<HTMLElement>('[data-demo="sidebar-view"]')!;
const render = mountSidebar(view, actions);

// The URL field stand-in shows its buttons while the pointer is anywhere in
// the column, as the sidebar's implicit hover does.
new MutationObserver(() => document.body.toggleAttribute("implicit-hover", view.hasAttribute("implicit-hover"))).observe(view, {
  attributes: true,
  attributeFilter: ["implicit-hover"],
});

function update(): void {
  render(model());
}

update();

if (fixture.hover !== undefined) {
  const row = [...view.querySelectorAll<HTMLElement>('[data-open="tab"]')].find(node => node.getAttribute("aria-label") === fixture.hover)!;
  row.setAttribute("hover", "");
  view.setAttribute("implicit-hover", "");
}
