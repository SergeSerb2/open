// Open Desktop floating URL/command bar overlay demo.
//
//   ?theme=light (default) | dark
//   ?state=newtab (default) | focus | commands | spaces | notification
//
// Fixtures match the Zen 1.26b capture states (P0-22, P0-23). All site favicons
// and glyphs are our own simple geometric SVG data URIs (hard rule 1).
import { mountUrlbar } from "./render.js";
const kOptions = {
    theme: ["light", "dark"],
    state: ["newtab", "focus", "commands", "spaces", "notification"],
};
// Own simple geometric placeholder favicons (hard rule 1: no copied brand art).
function siteIcon(bg, letter, fg = "#ffffff") {
    const svg = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16">` +
        `<rect width="16" height="16" rx="3.5" fill="${bg}"/>` +
        `<text x="8" y="11.5" text-anchor="middle" font-family="sans-serif" font-size="10" font-weight="700" fill="${fg}">${letter}</text>` +
        `</svg>`;
    return `data:image/svg+xml,${encodeURIComponent(svg)}`;
}
const kTopSites = [
    {
        id: "site-wikipedia",
        kind: "top-site",
        title: "Wikipedia",
        url: "wikipedia.org",
        actionLabel: null,
        favicon: siteIcon("#f3f3f3", "W", "#111111"),
        glyph: null,
        badge: null,
        shortcut: null,
        selected: false,
    },
    {
        id: "site-youtube",
        kind: "top-site",
        title: "YouTube",
        url: "youtube.com",
        actionLabel: null,
        favicon: siteIcon("#e02424", "Y"),
        glyph: null,
        badge: null,
        shortcut: null,
        selected: false,
    },
    {
        id: "site-reddit",
        kind: "top-site",
        title: "Reddit",
        url: "reddit.com",
        actionLabel: null,
        favicon: siteIcon("#ff4500", "R"),
        glyph: null,
        badge: null,
        shortcut: null,
        selected: false,
    },
    {
        id: "site-addons",
        kind: "top-site",
        title: "Add-ons for Browser",
        url: "addons.mozilla.org",
        actionLabel: null,
        favicon: siteIcon("#7c3aed", "A"),
        glyph: null,
        badge: null,
        shortcut: null,
        selected: false,
    },
];
const kAllCommands = [
    {
        id: "cmd-close-tab",
        kind: "action",
        title: "Close Tab",
        url: null,
        actionLabel: null,
        favicon: null,
        glyph: "close",
        badge: null,
        shortcut: "Ctrl+W",
        selected: true,
    },
    {
        id: "cmd-reopen-closed-tab",
        kind: "action",
        title: "Reopen Closed Tab",
        url: null,
        actionLabel: null,
        favicon: null,
        glyph: "tab",
        badge: null,
        shortcut: "Ctrl+Shift+T",
        selected: false,
    },
    {
        id: "cmd-toggle-compact",
        kind: "action",
        title: "Toggle Compact Mode",
        url: null,
        actionLabel: null,
        favicon: null,
        glyph: "sparkle",
        badge: null,
        shortcut: "Ctrl+S",
        selected: false,
    },
    {
        id: "cmd-copy-url",
        kind: "action",
        title: "Copy Current URL",
        url: null,
        actionLabel: null,
        favicon: null,
        glyph: "globe",
        badge: null,
        shortcut: "Ctrl+Shift+C",
        selected: false,
    },
];
const kAllSpaces = [
    {
        id: "space-work",
        kind: "space",
        title: "Focus on",
        url: null,
        actionLabel: null,
        favicon: null,
        glyph: "forward",
        badge: { text: "Work", icon: "💼", accentColor: null },
        shortcut: null,
        selected: false,
    },
    {
        id: "space-travel",
        kind: "space",
        title: "Focus on",
        url: null,
        actionLabel: null,
        favicon: null,
        glyph: "forward",
        badge: { text: "Travel", icon: "✈️", accentColor: "#0f766e" },
        shortcut: null,
        selected: false,
    },
];
const kFixtures = {
    newtab: () => ({
        open: true,
        newtab: true,
        value: "",
        selection: { start: 0, end: 0 },
        searchMode: null,
        selectedIndex: -1,
        notification: null,
    }),
    focus: () => ({
        open: true,
        newtab: false,
        value: "http://127.0.0.1:45199/home.html",
        selection: { start: 0, end: 32 },
        searchMode: null,
        selectedIndex: -1,
        notification: null,
    }),
    commands: () => ({
        open: true,
        newtab: true,
        value: "Close",
        selection: { start: 5, end: 5 },
        searchMode: { kind: "actions", label: "Actions" },
        selectedIndex: 0,
        notification: null,
    }),
    spaces: () => ({
        open: true,
        newtab: true,
        value: "Work",
        selection: { start: 4, end: 4 },
        searchMode: { kind: "spaces", label: "Spaces" },
        selectedIndex: -1,
        notification: null,
    }),
    notification: () => ({
        open: true,
        newtab: true,
        value: "",
        selection: { start: 0, end: 0 },
        searchMode: null,
        selectedIndex: -1,
        notification: {
            title: "Paste and Go?",
            description: "https://example.com/article",
            buttons: [{ id: "go", label: "Open" }],
        },
    }),
};
function isParam(name) {
    return Object.hasOwn(kOptions, name);
}
const params = new URLSearchParams(location.search);
for (const name of params.keys()) {
    if (!isParam(name)) {
        throw new Error(`urlbar demo: unknown parameter "${name}"; use theme or state`);
    }
}
function read(name) {
    const allowed = kOptions[name];
    const value = params.get(name) ?? allowed[0];
    if (!allowed.includes(value)) {
        throw new Error(`urlbar demo: unknown ${name} "${value}"; use ${allowed.join(", ")}`);
    }
    return value;
}
document.documentElement.setAttribute("scheme", read("theme"));
const state = kFixtures[read("state")]();
function computeResults() {
    const q = state.value.trim().toLowerCase();
    let list;
    if (state.searchMode?.kind === "actions") {
        list = q.length === 0 ? kAllCommands : kAllCommands.filter(c => c.title.toLowerCase().includes(q));
        if (q === "close") {
            // Matches Zen's fresh session (no closed tab yet -> only "Close Tab").
            list = kAllCommands.slice(0, 1);
        }
    }
    else if (state.searchMode?.kind === "spaces") {
        list = q.length === 0 ? kAllSpaces : kAllSpaces.filter(s => s.badge.text.toLowerCase().includes(q));
    }
    else if (q.length === 0 || q === "http://127.0.0.1:45199/home.html") {
        list = kTopSites;
    }
    else {
        const matchedSites = kTopSites.filter(s => s.title.toLowerCase().includes(q) || (s.url?.toLowerCase().includes(q) ?? false));
        const matchedCmds = q.length > 2 ? kAllCommands.filter(c => c.title.toLowerCase().includes(q)) : [];
        list = [...matchedCmds, ...matchedSites];
    }
    return list.map((item, idx) => ({ ...item, selected: idx === state.selectedIndex }));
}
function toModel() {
    return {
        open: state.open,
        floating: true,
        newtab: state.newtab,
        value: state.value,
        placeholder: "Search...",
        selection: state.selection,
        searchMode: state.searchMode,
        results: computeResults(),
        notification: state.notification,
        acrylic: true,
    };
}
const actions = {
    setQuery(value) {
        state.value = value;
        state.selection = null;
        state.selectedIndex = state.searchMode?.kind === "actions" && value.trim().length > 1 ? 0 : -1;
        update();
    },
    selectResult(index) {
        state.selectedIndex = index;
        state.selection = null;
        update();
    },
    pickResult(id) {
        console.info(`urlbar demo: picked ${id}`);
        state.open = false;
        update();
    },
    submit(value) {
        console.info(`urlbar demo: submitted "${value}" (newtab=${state.newtab})`);
        state.open = false;
        update();
    },
    toggleCommandsMode() {
        state.searchMode = state.searchMode ? null : { kind: "actions", label: "Actions" };
        state.selectedIndex = -1;
        state.selection = null;
        update();
    },
    enterSpacesMode(initialQuery) {
        state.searchMode = { kind: "spaces", label: "Spaces" };
        state.value = initialQuery;
        state.selectedIndex = -1;
        state.selection = null;
        update();
    },
    clearSearchMode() {
        state.searchMode = null;
        state.selectedIndex = -1;
        state.selection = null;
        update();
    },
    dismiss() {
        state.open = false;
        update();
    },
    clickNotificationButton(id) {
        console.info(`urlbar demo: notification button "${id}"`);
        state.notification = null;
        update();
    },
};
const host = document.querySelector('[data-demo="overlay-host"]');
const render = mountUrlbar(host, actions);
function update() {
    render(toModel());
}
// Reopen on Ctrl/Cmd+T or Ctrl/Cmd+L inside the interactive demo.
window.addEventListener("keydown", event => {
    if ((event.ctrlKey || event.metaKey) && !event.altKey && !event.shiftKey) {
        const k = event.key.toLowerCase();
        if (k === "t") {
            event.preventDefault();
            state.open = !state.open;
            state.newtab = true;
            state.value = "";
            state.searchMode = null;
            state.selectedIndex = -1;
            update();
        }
        else if (k === "l") {
            event.preventDefault();
            state.open = true;
            state.newtab = false;
            state.value = "http://127.0.0.1:45199/home.html";
            state.selection = { start: 0, end: state.value.length };
            state.searchMode = null;
            state.selectedIndex = -1;
            update();
        }
    }
});
update();
