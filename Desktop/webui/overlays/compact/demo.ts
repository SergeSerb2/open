// Open Desktop Compact Mode sidebar reveal demo.
//
//   ?theme=light (default) | dark
//   ?state=reveal (default) | hidden | right | acrylic
//
// Interactive: hover the window edge to reveal (250ms spring) and move away to
// hide (150ms keep-hover + 150ms ease); press Ctrl+Alt+S to pin/unpin (P0-21).

import { mountCompactOverlay } from "./render.js";
import type { CompactOverlayActions, CompactOverlayModel } from "./model.js";
import type { SidebarModel, Tab } from "../../sidebar/model.js";

const kOptions = {
  theme: ["light", "dark"],
  state: ["reveal", "hidden", "right", "acrylic"],
} as const;
type Param = keyof typeof kOptions;
type State = (typeof kOptions.state)[number];

let nextId = 0;
function makeTab(title: string, active = false): Tab {
  return {
    kind: "tab",
    id: `tab-${++nextId}`,
    title,
    active,
    favicon: null,
    unloaded: false,
    changedUrl: null,
    multiselected: false,
    audible: false,
  };
}

function isParam(name: string): name is Param {
  return Object.hasOwn(kOptions, name);
}

const params = new URLSearchParams(location.search);
for (const name of params.keys()) {
  if (!isParam(name)) {
    throw new Error(`compact demo: unknown parameter "${name}"; use theme or state`);
  }
}

function read<P extends Param>(name: P): (typeof kOptions)[P][number] {
  const allowed: readonly string[] = kOptions[name];
  const value = params.get(name) ?? allowed[0]!;
  if (!allowed.includes(value)) {
    throw new Error(`compact demo: unknown ${name} "${value}"; use ${allowed.join(", ")}`);
  }
  return value as (typeof kOptions)[P][number];
}

document.documentElement.setAttribute("scheme", read("theme"));
const initialState: State = read("state");

let tabs: Tab[] = [
  makeTab("Notes — Ben Capture", false),
  makeTab("Home — Ben Capture", true),
];

const demoState = {
  side: (initialState === "right" ? "right" : "left") as "left" | "right",
  hovered: false,
  held: initialState !== "hidden",
  acrylic: initialState === "acrylic",
};

function sidebarModel(): SidebarModel {
  return {
    essentials: [],
    spaces: [{ id: "space", name: "Space", icon: null }],
    activeSpaceId: "space",
    pinned: [],
    tabs,
  };
}

function toModel(): CompactOverlayModel {
  const holdReasons: ("hover" | "user-show")[] = [];
  if (demoState.hovered) {
    holdReasons.push("hover");
  }
  if (demoState.held) {
    holdReasons.push("user-show");
  }
  return {
    enabled: true,
    side: demoState.side,
    width: 186,
    collapsed: false,
    revealed: demoState.hovered || demoState.held,
    held: demoState.held,
    holdReasons,
    acrylic: demoState.acrylic,
    noPadding: false,
    singleToolbar: true,
    keepHoverMs: 150,
    sidebar: sidebarModel(),
  };
}

const actions: CompactOverlayActions = {
  sidebar: {
    activate(tabId) {
      tabs = tabs.map(t => ({ ...t, active: t.id === tabId }));
      update();
    },
    close(tabId) {
      tabs = tabs.filter(t => t.id !== tabId);
      update();
    },
    async dropLink(tabId, url) {
      if (!/^https?:\/\//.test(url)) {
        return false;
      }
      tabs = tabs.map(t => (t.id === tabId ? { ...t, title: url } : t));
      update();
      return true;
    },
    newTab() {
      tabs = [makeTab("New Tab", true), ...tabs.map(t => ({ ...t, active: false }))];
      update();
    },
    closeUnpinned() {
      tabs = tabs.filter(t => t.active || t.multiselected || t.audible);
      update();
    },
    resetPinnedTab() {},
    unloadTab() {},
    toggleFolder() {},
    unloadFolder() {},
    switchSpace() {},
    openSpaceMenu() {},
    openLibrary() {},
    createNew() {},
  },
  setHovered(hovered) {
    demoState.hovered = hovered;
    update();
  },
  toggleHeld() {
    demoState.held = !demoState.held;
    update();
  },
  dismiss() {
    demoState.hovered = false;
    demoState.held = false;
    update();
  },
};

const host = document.querySelector<HTMLElement>('[data-demo="overlay-host"]')!;
const { render, toolbarSlot } = mountCompactOverlay(host, actions);

const template = document.getElementById("demo-toolbar-template") as HTMLTemplateElement;
toolbarSlot.append(template.content.cloneNode(true));

function update(): void {
  render(toModel());
}

// Ctrl+Alt+S / Cmd+Option+S toggles pinned sidebar in Compact Mode (P0-21).
window.addEventListener("keydown", event => {
  if ((event.ctrlKey || event.metaKey) && event.altKey && !event.shiftKey && event.key.toLowerCase() === "s") {
    event.preventDefault();
    actions.toggleHeld();
  }
});

update();
