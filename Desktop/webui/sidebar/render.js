// Open Desktop sidebar: projects a SidebarModel snapshot onto the DOM.
//
// mountSidebar() builds the fixed parts once (Essentials grid, Space header,
// pinned and normal sections, footer) and returns a render function. Each
// render reuses the row element of every tab and folder by id, so the nodes
// under the pointer and the keyboard focus survive title and order changes.
// Elements carry data-open names and state attributes (design-system.md §6);
// sidebar.css styles them.
import { folderIcon, updateFolderIcon } from "./folder-icon.js";
import { mountMediaControls } from "./media.js";
const kSvgNs = "http://www.w3.org/2000/svg";
function accelHeld(event) {
    return navigator.platform.includes("Mac") ? event.metaKey : event.ctrlKey;
}
function resetHint(duplicate) {
    return duplicate ? "Separate from pinned tab" : "Back to pinned url";
}
// Own glyphs (hard rule 1: no reference icons). 16px boxes.
const kPlusPath = "M8 2.75v10.5M2.75 8h10.5";
const kDotsPath = "M3 8h.01M8 8h.01M13 8h.01";
const kDartPath = "M8 2.5v8M4.5 7.5 8 11l3.5-3.5M4 13.5h8";
// Own 16x16 speaker glyphs for tab audio indicator (hard rule 1: no reference icons).
const kTabAudioPaths = [
    "M2.5 6h2.75l3.25-2.75v9.5L5.25 10H2.5Z",
    "M10.75 5.5a3.5 3.5 0 0 1 0 5",
    "M12.75 3.75a6 6 0 0 1 0 8.5",
];
const kTabAudioMutedPaths = [
    "M2.5 6h2.75l3.25-2.75v9.5L5.25 10H2.5Z",
    "M10.5 5.75 14 9.25M14 5.75 10.5 9.25",
];
// Own 16x16 warning triangle glyph for Live Folder fetch errors (hard rule 1).
const kErrorPaths = [
    "M8 2.5 14 13H2Z",
    "M8 6.25v3.25",
    "M8 11.25h.01",
];
const kLibraryPaths = [
    "M4.5 9.5h10.5a1.5 1.5 0 0 1 1.5 1.5v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-6a1.5 1.5 0 0 1 1.5-1.5Zm2.5 2.75a.75.75 0 0 0 0 1.5h5.5a.75.75 0 0 0 0-1.5Z",
    "M6 2.5l.9 2.6 2.6.9-2.6.9L6 9.5l-.9-2.6-2.6-.9 2.6-.9Z",
    "M10.25 2.75a1.25 1.25 0 1 0 2.5 0a1.25 1.25 0 1 0-2.5 0Z",
    "M13 5.25v3.5l3-1.75Z",
];
function el(tag, name, attrs = {}) {
    const element = document.createElement(tag);
    element.dataset["open"] = name;
    for (const [key, value] of Object.entries(attrs)) {
        element.setAttribute(key, value);
    }
    return element;
}
function glyph(paths, viewBox = "0 0 16 16", filled = false, cls = "") {
    const svg = document.createElementNS(kSvgNs, "svg");
    svg.setAttribute("viewBox", viewBox);
    svg.setAttribute("aria-hidden", "true");
    if (filled) {
        svg.setAttribute("filled", "");
    }
    if (cls) {
        svg.setAttribute("class", cls);
    }
    for (const d of paths) {
        const path = document.createElementNS(kSvgNs, "path");
        path.setAttribute("d", d);
        path.setAttribute("fill-rule", "evenodd");
        svg.append(path);
    }
    return svg;
}
function toggle(element, name, on) {
    element.toggleAttribute(name, on);
}
function find(root, name) {
    return root.querySelector(`:scope [data-open="${name}"]`);
}
// Puts `nodes` as the children of `parent`, in order, moving existing nodes
// and dropping the rest.
function place(parent, nodes) {
    let next = parent.firstElementChild;
    for (const node of nodes) {
        if (node === next) {
            next = next.nextElementSibling;
        }
        else {
            parent.insertBefore(node, next);
        }
    }
    while (next) {
        const stale = next;
        next = next.nextElementSibling;
        stale.remove();
    }
}
// Favicons are backgrounds, so a tab without one draws the blank tile and
// no broken-image frame.
function setIcon(icon, url) {
    toggle(icon, "blank", url === null);
    icon.style.backgroundImage = url === null ? "" : `url(${JSON.stringify(url)})`;
}
// One structure for every tab kind; sidebar.css shows the parts each kind
// uses (Essentials: icon only; pinned: reset button; normal: close button).
function createTab(id) {
    const tab = el("div", "tab", { role: "tab", "data-id": id });
    const content = el("div", "tab-content");
    const resetPin = el("button", "tab-reset-pin", { "aria-label": "Back to pinned page", tabindex: "-1" });
    resetPin.append(el("span", "tab-original-icon"));
    const audio = el("button", "tab-audio", { type: "button", "aria-label": "Mute tab", tabindex: "-1" });
    audio.append(glyph(kTabAudioPaths, "0 0 16 16", false, "icon-playing"), glyph(kTabAudioMutedPaths, "0 0 16 16", false, "icon-muted"));
    const label = el("span", "tab-label-container");
    label.append(el("span", "tab-label"), el("span", "tab-sublabel"));
    content.append(resetPin, el("span", "tab-icon"), audio, label, el("button", "tab-close", { "aria-label": "Close tab", tabindex: "-1" }), el("button", "tab-reset", { "aria-label": "Unload tab", tabindex: "-1" }));
    tab.append(el("div", "tab-background"), content);
    return tab;
}
function updateTab(tab, data, kind, duplicate) {
    toggle(tab, "essential", kind === "essential");
    toggle(tab, "pinned", kind !== "normal");
    toggle(tab, "selected", data.active);
    toggle(tab, "multiselected", data.multiselected);
    toggle(tab, "unloaded", data.unloaded);
    const muted = Boolean(data.muted);
    toggle(tab, "audible", data.audible);
    toggle(tab, "muted", muted);
    find(tab, "tab-audio").setAttribute("aria-label", muted ? "Unmute tab" : "Mute tab");
    const sublabel = data.sublabel || (data.changedUrl ? resetHint(duplicate) : "");
    toggle(tab, "custom-sublabel", Boolean(data.sublabel));
    toggle(tab, "changed-url", kind === "pinned" && data.changedUrl !== null);
    toggle(tab, "show-sublabel", data.changedUrl === null && Boolean(data.sublabel));
    tab.setAttribute("aria-selected", String(data.active));
    tab.setAttribute("aria-label", data.peek ? `${data.title}, Peek: ${data.peek.title}` : data.title);
    tab.tabIndex = data.active ? 0 : -1;
    const icon = find(tab, "tab-icon");
    setIcon(icon, data.favicon);
    if (data.peek) {
        if (!icon.firstElementChild) {
            icon.append(el("span", "tab-peek"));
        }
        setIcon(icon.firstElementChild, data.peek.favicon);
    }
    else {
        icon.replaceChildren();
    }
    setIcon(find(tab, "tab-original-icon"), data.changedUrl?.favicon ?? null);
    find(tab, "tab-label").textContent = data.title;
    find(tab, "tab-sublabel").textContent = sublabel;
    // The selected Essential glows with its own favicon (sidebar.css).
    if (kind === "essential" && data.favicon !== null) {
        tab.style.setProperty("--open-essential-icon", `url(${JSON.stringify(data.favicon)})`);
    }
    else {
        tab.style.removeProperty("--open-essential-icon");
    }
}
function createFolder(id) {
    const folder = el("div", "folder", { "data-id": id, role: "group" });
    const label = el("div", "folder-label", { role: "button", tabindex: "-1" });
    const icon = el("span", "folder-icon");
    icon.append(folderIcon());
    const reset = el("button", "folder-reset", { "aria-label": "Unload Folder Tabs" });
    const errorIcon = glyph(kErrorPaths);
    errorIcon.setAttribute("class", "live-folder-error-icon");
    reset.append(errorIcon);
    label.append(icon, el("span", "folder-name"));
    folder.append(label, reset, el("div", "folder-items"));
    return folder;
}
function liveFolderErrorTooltip(error) {
    switch (error) {
        case "github-no-auth":
            return "Sign back in to GitHub.";
        case "github-no-filter":
            return "No filter set, nothing will be fetched.";
        default:
            return "Failed to update. Try again.";
    }
}
function descendantTabs(items) {
    return items.flatMap(item => item.kind === "tab" ? [item] : descendantTabs(item.items));
}
function createSpaceButton(id) {
    return el("button", "space-button", { "data-id": id });
}
function updateSpaceButton(button, space, active) {
    toggle(button, "active", active);
    toggle(button, "no-icon", space.icon === null);
    toggle(button, "locked", !!space.locked);
    button.setAttribute("aria-label", space.locked ? space.name + ", locked" : space.name);
    button.setAttribute("aria-pressed", String(active));
    button.textContent = space.icon ?? "";
}
// Firefox fades a tab label only when it overflows (textoverflow); the
// Space list gets its scrollbar and end space only when it overflows.
function markOverflow(root) {
    for (const label of root.querySelectorAll('[data-open="tab-label-container"]')) {
        toggle(label, "overflowing", label.scrollWidth > label.clientWidth);
    }
    for (const list of root.querySelectorAll('[data-open="space-scroll"]')) {
        toggle(list, "overflowing", list.scrollHeight > list.clientHeight);
    }
}
// Every unpinned tab can close unless it is selected, multiselected or
// playing sound (ZenSpaceManager #getClosableTabs).
function canCloseAll(tabs) {
    return tabs.every(tab => !tab.active && !tab.multiselected && !tab.audible);
}
export function mountSidebar(sidebar, actions) {
    sidebar.dataset["open"] = "sidebar";
    const essentials = el("section", "essentials", { role: "tablist", "aria-label": "Essentials" });
    const header = el("div", "space-header");
    const spaceIcon = el("span", "space-icon", { "aria-hidden": "true" });
    const spaceName = el("span", "space-name");
    const spaceActions = el("button", "space-actions", { "aria-label": "Space options", tabindex: "-1" });
    spaceActions.append(glyph([kDotsPath]));
    header.append(spaceIcon, spaceName, spaceActions);
    const pinnedList = el("div", "pinned-list", { role: "tablist", "aria-label": "Pinned tabs" });
    const clear = el("button", "clear-tabs", { "aria-label": "Close all unpinned tabs" });
    const clearLabel = el("span", "clear-tabs-label");
    clearLabel.textContent = "Clear";
    clear.append(glyph([kDartPath]), clearLabel);
    const separator = el("div", "separator");
    separator.append(el("div", "separator-line"), clear);
    const pinned = el("div", "pinned-tabs");
    pinned.append(pinnedList, separator);
    const newTab = el("button", "new-tab");
    const newTabLabel = document.createElement("span");
    newTabLabel.textContent = "New Tab";
    newTab.append(glyph([kPlusPath]), newTabLabel);
    const tabList = el("div", "tab-list", { role: "tablist", "aria-label": "Tabs" });
    const tabs = el("div", "tabs");
    tabs.append(newTab, tabList);
    // Pinned and normal sections scroll together under the header
    // (zen-workspace > arrowscrollbox).
    const scroll = el("div", "space-scroll");
    scroll.append(pinned, tabs);
    const space = el("div", "space", { active: "" });
    const status = el("div", "space-lock-status");
    const message = el("span", "space-lock-message", { role: "status" });
    const unlock = el("button", "space-unlock");
    unlock.append(glyph(["M5 7V5a3 3 0 0 1 6 0v2", "M3 7h10v7H3Z", "M8 10v1"]));
    unlock.append("Unlock");
    status.append(message, unlock);
    space.append(header, scroll);
    const mediaControls = mountMediaControls(actions);
    const library = el("button", "library", { "aria-label": "Library" });
    library.append(glyph(kLibraryPaths, "0 0 20 20", true));
    const switcher = el("div", "space-switcher", { role: "toolbar", "aria-label": "Spaces" });
    const createNew = el("button", "create-new", { "aria-label": "Create new" });
    createNew.append(glyph([kPlusPath]));
    const footer = el("div", "sidebar-footer");
    footer.append(library, switcher, createNew);
    sidebar.append(essentials, space, mediaControls.element, footer);
    const splitRows = new Map();
    const tabRows = new Map();
    const folderRows = new Map();
    const seenLiveFolders = new Set();
    const shimmerTimers = new Map();
    const spaceButtons = new Map();
    let current = null;
    // Zen's implicit sidebar hover: URL field buttons and "Clear" show while
    // the pointer is anywhere in the sidebar.
    sidebar.addEventListener("pointerenter", () => sidebar.setAttribute("implicit-hover", ""));
    sidebar.addEventListener("pointerleave", () => sidebar.removeAttribute("implicit-hover"));
    // A snapshot can update the hovered row while the modifier is still down.
    let hoveredPin = null;
    let duplicate = false;
    function updateHint(event) {
        if (!hoveredPin)
            return;
        duplicate = !!event && accelHeld(event);
        if (hoveredPin.matches("[changed-url]:not([custom-sublabel])")) {
            find(hoveredPin, "tab-sublabel").textContent = resetHint(duplicate);
        }
    }
    sidebar.addEventListener("mouseover", event => {
        const button = event.target.closest('[data-open="tab-reset-pin"]');
        if (button) {
            hoveredPin = button.closest('[data-open="tab"]');
            updateHint(event);
        }
    });
    sidebar.addEventListener("mouseout", event => {
        if (event.target.closest('[data-open="tab-reset-pin"]')) {
            updateHint();
            hoveredPin = null;
        }
    });
    window.addEventListener("keydown", updateHint);
    window.addEventListener("keyup", updateHint);
    window.addEventListener("blur", () => updateHint());
    // Every action is a button (the folder label is role="button"); a click
    // elsewhere on a tab row activates the tab.
    sidebar.addEventListener("click", event => {
        const target = event.target;
        const button = target.closest('button, [data-open="folder-label"]');
        const tabId = target.closest('[data-open="tab"]')?.dataset["id"] ?? "";
        switch (button?.dataset["open"]) {
            case "tab-audio": return actions.toggleMute?.(tabId);
            case "tab-close": return actions.close(tabId);
            case "tab-reset":
                if (!accelHeld(event))
                    actions.unloadTab(tabId);
                return;
            case "tab-reset-pin": return actions.resetPinnedTab(tabId, accelHeld(event));
            case "folder-reset": {
                const folderId = button.closest('[data-open="folder"]').dataset["id"];
                if (button.hasAttribute("live-folder-action")) {
                    return actions.retryLiveFolder?.(folderId);
                }
                return actions.unloadFolder(folderId);
            }
            case "folder-label": return actions.toggleFolder(button.closest('[data-open="folder"]').dataset["id"]);
            case "new-tab": return actions.newTab();
            case "clear-tabs": return actions.closeUnpinned();
            case "space-unlock": return actions.requestSpaceUnlock?.();
            case "space-actions": return actions.openSpaceMenu(current.activeSpaceId);
            case "space-button": return actions.switchSpace(button.dataset["id"]);
            case "library": return actions.openLibrary();
            case "create-new": return actions.createNew();
        }
        if (tabId) {
            actions.activate(tabId, event.altKey);
        }
    });
    // Enter or Space activates a focused tab or toggles a folder.
    sidebar.addEventListener("keydown", event => {
        if (event.key !== "Enter" && event.key !== " ") {
            return;
        }
        const target = event.target;
        if (target.matches('[data-open="tab"]')) {
            event.preventDefault();
            actions.activate(target.dataset["id"]);
        }
        else if (target.matches('[data-open="folder-label"]')) {
            event.preventDefault();
            actions.toggleFolder(target.closest('[data-open="folder"]').dataset["id"]);
        }
    });
    // A link dropped on a tab row loads in that tab (prototype sidebar.ts).
    sidebar.addEventListener("dragover", event => {
        const types = event.dataTransfer.types;
        if (event.target.closest('[data-open="tab"]') && (types.includes("text/uri-list") || types.includes("text/plain"))) {
            event.preventDefault();
            event.dataTransfer.dropEffect = "copy";
        }
    });
    sidebar.addEventListener("drop", async (event) => {
        const row = event.target.closest('[data-open="tab"]');
        if (!row) {
            return;
        }
        event.preventDefault();
        const data = event.dataTransfer;
        const link = data.types.includes("text/uri-list") ? data.getData("URL") : data.getData("text/plain").trim();
        if (!(await actions.dropLink(row.dataset["id"], link))) {
            console.error("Dropped URL or tab is invalid");
        }
    });
    // Middle click closes a tab.
    sidebar.addEventListener("auxclick", event => {
        const row = event.target.closest('[data-open="tab"]');
        if (event.button === 1 && row) {
            event.preventDefault();
            actions.close(row.dataset["id"]);
        }
    });
    new ResizeObserver(() => markOverflow(sidebar)).observe(sidebar);
    let slide;
    return function render(model) {
        if (current && current.activeSpaceId !== model.activeSpaceId) {
            slide?.cancel();
            const from = model.spaces.findIndex(item => item.id === current.activeSpaceId);
            const to = model.spaces.findIndex(item => item.id === model.activeSpaceId);
            if (from >= 0 && to >= 0 && !model.spaces[to].locked &&
                !matchMedia("(prefers-reduced-motion: reduce)").matches) {
                // Move only the new list. Never retain the contents of a locked Space.
                slide = scroll.animate([{ opacity: .4, translate: to > from ? "12px" : "-12px" }, {}], { duration: 195, easing: "cubic-bezier(.2,.8,.27,1)" });
            }
        }
        current = model;
        const liveSplits = new Set();
        const liveTabs = new Set();
        const liveFolders = new Set();
        const tabRow = (data, kind) => {
            let row = tabRows.get(data.id);
            if (!row) {
                row = createTab(data.id);
                tabRows.set(data.id, row);
            }
            liveTabs.add(data.id);
            updateTab(row, data, kind, row === hoveredPin && duplicate);
            return row;
        };
        const folderRow = (data) => {
            let row = folderRows.get(data.id);
            if (!row) {
                row = createFolder(data.id);
                folderRows.set(data.id, row);
            }
            liveFolders.add(data.id);
            const revealed = data.collapsed
                ? descendantTabs(data.items).filter(tab => data.revealed.includes(tab.id))
                : [];
            const active = revealed.length > 0;
            toggle(row, "collapsed", data.collapsed);
            toggle(row, "has-active", active);
            const label = find(row, "folder-label");
            label.setAttribute("aria-expanded", String(!data.collapsed));
            const svg = find(row, "folder-icon").firstElementChild;
            svg.setAttribute("state", data.collapsed ? "close" : "open");
            svg.setAttribute("active", String(data.collapsed && active));
            updateFolderIcon(svg, data.liveFolder);
            const live = data.liveFolder ?? null;
            toggle(row, "live-folder", live !== null);
            toggle(row, "live-loading", Boolean(live?.loading));
            const nameEl = find(row, "folder-name");
            nameEl.textContent = data.name || (live?.loading ? "Loading…" : "");
            if (live) {
                if (!seenLiveFolders.has(data.id)) {
                    seenLiveFolders.add(data.id);
                    nameEl.setAttribute("live-folder-animation", "true");
                    const existingTimer = shimmerTimers.get(data.id);
                    if (existingTimer !== undefined) {
                        window.clearTimeout(existingTimer);
                    }
                    shimmerTimers.set(data.id, window.setTimeout(() => {
                        shimmerTimers.delete(data.id);
                        if (!row.hasAttribute("live-loading")) {
                            nameEl.removeAttribute("live-folder-animation");
                        }
                    }, 1000));
                }
                if (live.loading) {
                    nameEl.setAttribute("live-folder-animation", "true");
                }
                else if (!shimmerTimers.has(data.id)) {
                    nameEl.removeAttribute("live-folder-animation");
                }
            }
            else {
                nameEl.removeAttribute("live-folder-animation");
            }
            const resetBtn = find(row, "folder-reset");
            if (live?.error) {
                const tip = liveFolderErrorTooltip(live.error);
                resetBtn.setAttribute("live-folder-action", data.id);
                resetBtn.setAttribute("data-error", live.error);
                resetBtn.setAttribute("aria-label", tip);
                resetBtn.setAttribute("title", tip);
            }
            else {
                resetBtn.removeAttribute("live-folder-action");
                resetBtn.removeAttribute("data-error");
                resetBtn.setAttribute("aria-label", "Unload Folder Tabs");
                resetBtn.removeAttribute("title");
            }
            const items = data.collapsed ? revealed : data.items;
            place(row.querySelector(':scope > [data-open="folder-items"]'), grouped(items, pinnedItem));
            return row;
        };
        const pinnedItem = (item) => (item.kind === "tab" ? tabRow(item, "pinned") : folderRow(item));
        function grouped(items, renderItem) {
            const nodes = [];
            const groups = new Map();
            for (const item of items) {
                const row = renderItem(item);
                if (item.kind !== "tab" || !item.splitId) {
                    nodes.push(row);
                    continue;
                }
                let group = splitRows.get(item.splitId);
                if (!group) {
                    group = el("div", "split", { role: "group", "aria-label": "Split View" });
                    splitRows.set(item.splitId, group);
                }
                liveSplits.add(item.splitId);
                if (!groups.has(group)) {
                    nodes.push(group);
                    groups.set(group, []);
                }
                groups.get(group).push(row);
            }
            for (const [group, rows] of groups) {
                place(group, rows);
            }
            return nodes;
        }
        place(essentials, model.essentials.map(tab => tabRow(tab, "essential")));
        place(pinnedList, grouped(model.pinned, pinnedItem));
        place(tabList, grouped(model.tabs, tab => tabRow(tab, "normal")));
        if (hoveredPin && (!sidebar.contains(hoveredPin) || !hoveredPin.hasAttribute("changed-url"))) {
            hoveredPin = null;
        }
        newTab.hidden = model.showNewTab === false;
        const desiredOrder = model.newTabTop === false ? [tabList, newTab] : [newTab, tabList];
        if (tabs.firstElementChild !== desiredOrder[0]) {
            tabs.replaceChildren(...desiredOrder);
        }
        mediaControls.render(model.media);
        // Zen hides the separator when the Space has no normal tab
        // (ZenSpaceManager updateShouldHideSeparator).
        toggle(pinned, "hide-separator", model.tabs.length === 0);
        separator.inert = model.tabs.length === 0;
        toggle(pinned, "empty", model.pinned.length === 0);
        toggle(clear, "can-close", canCloseAll(model.tabs));
        const active = model.spaces.find(item => item.id === model.activeSpaceId);
        space.dataset["id"] = active.id;
        toggle(space, "locked", !!active.locked);
        scroll.inert = !!active.locked;
        if (active.locked) {
            if (!status.parentElement)
                scroll.before(status);
        }
        else {
            status.remove();
        }
        message.textContent = !active.locked ? "" : model.authError
            ? "Couldn’t verify your identity. Try again."
            : model.authPending ? "Waiting for verification…" : "This Space is locked";
        toggle(unlock, "disabled", !!model.authPending);
        spaceName.textContent = active.name;
        spaceIcon.textContent = active.icon ?? "";
        toggle(spaceIcon, "no-icon", active.icon === null);
        const liveSpaces = new Set();
        place(switcher, model.spaces.map(item => {
            let button = spaceButtons.get(item.id);
            if (!button) {
                button = createSpaceButton(item.id);
                spaceButtons.set(item.id, button);
            }
            liveSpaces.add(item.id);
            updateSpaceButton(button, item, item.id === model.activeSpaceId);
            return button;
        }));
        switcher.setAttribute("space-count", String(model.spaces.length));
        for (const [cache, live] of [[splitRows, liveSplits], [tabRows, liveTabs], [folderRows, liveFolders], [spaceButtons, liveSpaces]]) {
            for (const id of cache.keys()) {
                if (!live.has(id)) {
                    cache.delete(id);
                    if (cache === folderRows) {
                        seenLiveFolders.delete(id);
                        const timer = shimmerTimers.get(id);
                        if (timer !== undefined) {
                            window.clearTimeout(timer);
                            shimmerTimers.delete(id);
                        }
                    }
                }
            }
        }
        markOverflow(sidebar);
    };
}
