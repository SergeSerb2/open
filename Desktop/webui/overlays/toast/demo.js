// Open Desktop toast notification overlay demo.
//
//   ?theme=light (default) | dark
//   ?state=copy (default) | shortcut | button | zoom | description | left | archive
//
// Fixtures match Zen 1.26b toast captures (copy URL, P0-25 shortcut-blocked,
// Compact Mode background-tab opened with Switch button).
import { mountToasts } from "./render.js";
const kOptions = {
    theme: ["light", "dark"],
    state: ["copy", "shortcut", "button", "zoom", "description", "left", "archive"],
};
const kFixtures = {
    copy: () => ({
        side: "right",
        toasts: [
            {
                id: "copy-url",
                segments: [{ kind: "text", text: "Copied current URL!" }],
                description: null,
                button: null,
                timeoutMs: 3000,
                revision: 1,
                phase: "visible",
            },
        ],
    }),
    shortcut: () => ({
        side: "right",
        toasts: [
            {
                id: "shortcut-blocked",
                segments: [
                    { kind: "shortcut", keys: "Ctrl+Shift+D" },
                    { kind: "text", text: " again to Pin Tab" },
                ],
                description: null,
                button: null,
                timeoutMs: 3000,
                revision: 1,
                phase: "visible",
            },
        ],
    }),
    button: () => ({
        side: "right",
        toasts: [
            {
                id: "background-tab-opened",
                segments: [{ kind: "text", text: "New background tab opened!" }],
                description: null,
                button: { id: "switch-tab", label: "Switch to tab", icon: "open-tab" },
                timeoutMs: 2000,
                revision: 1,
                phase: "visible",
            },
        ],
    }),
    zoom: () => ({
        side: "right",
        toasts: [
            {
                id: "zoom-changed",
                segments: [{ kind: "text", text: "110%" }],
                description: null,
                button: null,
                timeoutMs: 2000,
                revision: 1,
                phase: "visible",
            },
        ],
    }),
    description: () => ({
        side: "right",
        toasts: [
            {
                id: "space-routed",
                segments: [{ kind: "text", text: "Tab opened in Work" }],
                description: "Matched Space Routing rule",
                button: null,
                timeoutMs: 2500,
                revision: 1,
                phase: "visible",
            },
        ],
    }),
    archive: () => ({
        side: "right",
        toasts: [
            {
                id: "archived",
                segments: [{ kind: "text", text: "3 unused tabs moved to the Archive in the Library." }],
                description: null,
                button: { id: "action", label: "Undo", icon: "undo" },
                timeoutMs: 12000,
                revision: 1,
                phase: "visible",
            },
        ],
    }),
    left: () => ({
        side: "left",
        toasts: [
            {
                id: "background-tab-opened",
                segments: [{ kind: "text", text: "New background tab opened!" }],
                description: null,
                button: { id: "switch-tab", label: "Switch to tab", icon: "open-tab" },
                timeoutMs: 2000,
                revision: 1,
                phase: "visible",
            },
        ],
    }),
};
function isParam(name) {
    return Object.hasOwn(kOptions, name);
}
const params = new URLSearchParams(location.search);
for (const name of params.keys()) {
    if (!isParam(name)) {
        throw new Error(`toast demo: unknown parameter "${name}"; use theme or state`);
    }
}
function read(name) {
    const allowed = kOptions[name];
    const value = params.get(name) ?? allowed[0];
    if (!allowed.includes(value)) {
        throw new Error(`toast demo: unknown ${name} "${value}"; use ${allowed.join(", ")}`);
    }
    return value;
}
document.documentElement.setAttribute("scheme", read("theme"));
let currentModel = kFixtures[read("state")]();
function mutateToasts(fn) {
    currentModel = { ...currentModel, toasts: fn(currentModel.toasts) };
    render(currentModel);
}
const actions = {
    clickButton(toastId, buttonId) {
        console.info(`toast demo: clicked button "${buttonId}" on "${toastId}"`);
        mutateToasts(items => items.map(t => (t.id === toastId ? { ...t, phase: "exiting" } : t)));
    },
    setHovered(toastId, hovered) {
        console.info(`toast demo: hover(${toastId})=${hovered}`);
    },
    dismissComplete(toastId) {
        mutateToasts(items => items.filter(t => t.id !== toastId));
    },
};
const host = document.querySelector('[data-demo="overlay-host"]');
const render = mountToasts(host, actions);
// Interactive demo hotkeys: 'r' triggers reuse pulse, 'e' triggers enter, 'x' exits.
window.addEventListener("keydown", event => {
    if (event.key === "r") {
        mutateToasts(items => items.map(t => ({ ...t, revision: t.revision + 1, phase: "reusing" })));
    }
    else if (event.key === "e") {
        currentModel = kFixtures[read("state")]();
        mutateToasts(items => items.map(t => ({ ...t, phase: "entering" })));
    }
    else if (event.key === "x") {
        mutateToasts(items => items.map(t => ({ ...t, phase: "exiting" })));
    }
});
render(currentModel);
