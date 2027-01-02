// Open Desktop sidebar: projects a SidebarModel snapshot onto the DOM.
//
// mountSidebar() builds the fixed parts once (pager, media controls, footer)
// and returns a render function. drag.ts moves the rows. Every Space has its own page (header, pinned
// and normal sections) that stays mounted in the pager (space-pager.ts). Each
// render reuses the row element of every tab and folder by id and writes only
// what changed, so the nodes under the pointer, the keyboard focus and the
// scroll offsets survive title and order changes.
// Elements carry data-open names and state attributes (design-system.md §6);
// sidebar.css styles them.
import { setIcon } from "./favicon.js";
import { TabDrag } from "./drag.js";
import { folderIcon, updateFolderIcon } from "./folder-icon.js";
import { mountMediaControls } from "./media.js";
import { place, SpacePager } from "./space-pager.js";
const kSvgNs = "http://www.w3.org/2000/svg";
const reducedMotion = matchMedia("(prefers-reduced-motion: reduce)");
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
const kCheckPath = "M3.25 8.5 6.5 11.75 12.75 4.75";
const kDoneCheckMs = 900;
const kFolderHoverShowMs = 400;
const kFolderHoverHideMs = 200;
function createDownloadRing() {
    const svg = document.createElementNS(kSvgNs, "svg");
    svg.setAttribute("viewBox", "0 0 24 24");
    svg.setAttribute("aria-hidden", "true");
    svg.dataset["open"] = "library-ring";
    for (const name of ["library-ring-track", "library-ring-arc"]) {
        const circle = document.createElementNS(kSvgNs, "circle");
        circle.setAttribute("cx", "12");
        circle.setAttribute("cy", "12");
        circle.setAttribute("r", "11");
        circle.dataset["open"] = name;
        svg.append(circle);
    }
    return svg;
}
function formatRemaining(seconds) {
    if (seconds < 60) {
        const count = Math.max(1, Math.round(seconds));
        return `${count} ${count === 1 ? "second" : "seconds"} left`;
    }
    if (seconds < 3600) {
        const count = Math.round(seconds / 60);
        return `${count} ${count === 1 ? "minute" : "minutes"} left`;
    }
    const count = Math.round(seconds / 3600);
    return `${count} ${count === 1 ? "hour" : "hours"} left`;
}
function formatLibraryLabel(dl) {
    if (!dl) {
        return "Library";
    }
    if (dl.ring === "running") {
        const count = dl.activeCount === 1 ? "1 download" : `${dl.activeCount} downloads`;
        const time = dl.remainingSeconds >= 0 ? `, ${formatRemaining(dl.remainingSeconds)}` : "";
        return `Library, ${count}${time}`;
    }
    if (dl.ring === "paused") {
        const count = dl.activeCount === 1 ? "1 download" : `${dl.activeCount} downloads`;
        return `Library, ${count} paused`;
    }
    if (dl.badge === "done") {
        return dl.filename ? `Library, download finished: ${dl.filename}` : "Library, download finished";
    }
    if (dl.badge === "warning") {
        const reason = dl.needsAnswer ? "download needs attention" : "download failed";
        return dl.filename ? `Library, ${reason}: ${dl.filename}` : `Library, ${reason}`;
    }
    return "Library";
}
function formatDownloadAnnouncement(dl) {
    switch (dl.eventKind) {
        case "started":
            return dl.eventFilename ? `Download started: ${dl.eventFilename}` : "Download started";
        case "finished":
            return dl.eventFilename ? `Download finished: ${dl.eventFilename}` : "Download finished";
        case "failed":
            return dl.eventFilename ? `Download failed: ${dl.eventFilename}` : "Download failed";
        case "needs-answer":
            return dl.eventFilename ? `Download needs attention: ${dl.eventFilename}` : "Download needs attention";
        default:
            return "";
    }
}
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
// A write of the same value would still count as a change of the element.
function setText(element, text) {
    if (element.textContent !== text) {
        element.textContent = text;
    }
}
function setAttr(element, name, value) {
    if (element.getAttribute(name) !== value) {
        element.setAttribute(name, value);
    }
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
function sameTabRow(prev, data, kind, separate, selected, resumes) {
    const changedUrl = data.changedUrl;
    const peek = data.peek ?? null;
    const hasChangedUrl = changedUrl !== null;
    const hasPeek = peek !== null;
    return prev.id === data.id &&
        prev.title === data.title &&
        prev.active === data.active &&
        prev.favicon === data.favicon &&
        prev.unloaded === data.unloaded &&
        prev.hasChangedUrl === hasChangedUrl &&
        (!changedUrl || (prev.changedUrlFavicon === changedUrl.favicon &&
            prev.changedUrlTitle === changedUrl.title)) &&
        prev.multiselected === data.multiselected &&
        prev.audible === data.audible &&
        prev.muted === Boolean(data.muted) &&
        prev.splitId === (data.splitId ?? null) &&
        prev.sublabel === (data.sublabel ?? null) &&
        prev.agent === Boolean(data.agent) &&
        prev.unread === Boolean(data.unread) &&
        prev.hasPeek === hasPeek &&
        (!peek || (prev.peekFavicon === peek.favicon && prev.peekTitle === peek.title)) &&
        prev.kind === kind &&
        prev.separate === separate &&
        prev.selected === selected &&
        prev.resumes === resumes;
}
function saveDrawnTab(target, data, kind, separate, selected, resumes) {
    const changedUrl = data.changedUrl;
    const peek = data.peek ?? null;
    const hasChangedUrl = changedUrl !== null;
    const hasPeek = peek !== null;
    if (target) {
        target.id = data.id;
        target.title = data.title;
        target.active = data.active;
        target.favicon = data.favicon;
        target.unloaded = data.unloaded;
        target.hasChangedUrl = hasChangedUrl;
        target.changedUrlFavicon = changedUrl ? changedUrl.favicon : null;
        target.changedUrlTitle = changedUrl ? changedUrl.title : "";
        target.multiselected = data.multiselected;
        target.audible = data.audible;
        target.muted = Boolean(data.muted);
        target.splitId = data.splitId ?? null;
        target.sublabel = data.sublabel ?? null;
        target.agent = Boolean(data.agent);
        target.unread = Boolean(data.unread);
        target.hasPeek = hasPeek;
        target.peekFavicon = peek ? peek.favicon : null;
        target.peekTitle = peek ? peek.title : "";
        target.kind = kind;
        target.separate = separate;
        target.selected = selected;
        target.resumes = resumes;
        return target;
    }
    return {
        id: data.id,
        title: data.title,
        active: data.active,
        favicon: data.favicon,
        unloaded: data.unloaded,
        hasChangedUrl,
        changedUrlFavicon: changedUrl ? changedUrl.favicon : null,
        changedUrlTitle: changedUrl ? changedUrl.title : "",
        multiselected: data.multiselected,
        audible: data.audible,
        muted: Boolean(data.muted),
        splitId: data.splitId ?? null,
        sublabel: data.sublabel ?? null,
        agent: Boolean(data.agent),
        unread: Boolean(data.unread),
        hasPeek,
        peekFavicon: peek ? peek.favicon : null,
        peekTitle: peek ? peek.title : "",
        kind,
        separate,
        selected,
        resumes,
    };
}
function updateTab(tab, data, kind, duplicate, selected, resumes) {
    toggle(tab, "essential", kind === "essential");
    toggle(tab, "pinned", kind !== "normal");
    toggle(tab, "selected", selected);
    toggle(tab, "resumes", resumes);
    toggle(tab, "multiselected", data.multiselected);
    toggle(tab, "unloaded", data.unloaded);
    const muted = Boolean(data.muted);
    toggle(tab, "audible", data.audible);
    toggle(tab, "muted", muted);
    toggle(tab, "agent", !!data.agent);
    toggle(tab, "unread", !!data.unread);
    find(tab, "tab-audio").setAttribute("aria-label", muted ? "Unmute tab" : "Mute tab");
    const sublabel = data.sublabel || (data.changedUrl ? resetHint(duplicate) : "");
    toggle(tab, "custom-sublabel", Boolean(data.sublabel));
    toggle(tab, "changed-url", kind === "pinned" && data.changedUrl !== null);
    toggle(tab, "show-sublabel", data.changedUrl === null && Boolean(data.sublabel));
    tab.setAttribute("aria-selected", String(data.active));
    tab.setAttribute("aria-label", data.title + (data.peek ? `, Peek: ${data.peek.title}` : "") +
        (data.agent ? ", used by an agent" : "") + (data.unread ? ", new" : ""));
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
            return "Sign in to GitHub";
        case "offline":
            return "Offline. Try again.";
        case "github-no-filter":
            return "No filter set, nothing will be fetched.";
        default:
            return "Failed to update. Try again.";
    }
}
function createLiveFolderStateRow(state, message, actionLabel) {
    const box = el("div", "live-folder-state", { "data-state": state, role: "status" });
    if (actionLabel && !message) {
        const btn = el("button", "live-folder-state-action", { type: "button" });
        btn.textContent = actionLabel;
        box.append(btn);
        return box;
    }
    const text = el("span", "live-folder-state-text");
    text.textContent = message;
    box.append(text);
    if (actionLabel) {
        const btn = el("button", "live-folder-state-action", { type: "button" });
        btn.textContent = actionLabel;
        box.append(btn);
    }
    return box;
}
function descendantTabs(items) {
    return items.flatMap(item => item.kind === "tab" ? [item] : descendantTabs(item.items));
}
function findActiveTab(items) {
    for (const item of items) {
        if (item.kind === "tab") {
            if (item.active)
                return item.id;
        }
        else {
            const nested = findActiveTab(item.items);
            if (nested)
                return nested;
        }
    }
    return "";
}
function findFolder(items, id) {
    for (const item of items) {
        if (item.kind !== "folder")
            continue;
        if (item.id === id)
            return item;
        const nested = findFolder(item.items, id);
        if (nested)
            return nested;
    }
    return null;
}
// A Space without an icon shows the first letter of its name.
function spaceIcon(space) {
    return space.icon ?? [...space.name.trim()][0]?.toUpperCase() ?? "";
}
function createSpaceButton(id) {
    const button = el("button", "space-button", { "data-id": id });
    button.append(el("span", "space-button-icon"));
    return button;
}
function updateSpaceButton(button, space, active) {
    toggle(button, "active", active);
    toggle(button, "locked", !!space.locked);
    toggle(button, "agent", !!space.agent);
    setAttr(button, "aria-label", space.name + (space.locked ? ", locked" : "") +
        (space.agent ? `, ${space.agent.name} works here` : ""));
    setAttr(button, "aria-pressed", String(active));
    setText(button.firstElementChild, spaceIcon(space));
}
// Firefox fades a tab label only when it overflows (textoverflow); a Space
// list gets its scrollbar and end space only when it overflows. Reads come
// first, so a long list costs one layout.
function markOverflow(rows, lists) {
    const labels = [...rows].map(row => find(row, "tab-label-container"));
    const wide = labels.map(label => label.scrollWidth > label.clientWidth);
    const tall = [...lists].map(list => [list, list.scrollHeight > list.clientHeight]);
    labels.forEach((label, index) => {
        const overflowing = wide[index];
        if (label.hasAttribute("overflowing") !== overflowing) {
            toggle(label, "overflowing", overflowing);
        }
    });
    for (const [list, overflowing] of tall) {
        if (list.hasAttribute("overflowing") !== overflowing) {
            toggle(list, "overflowing", overflowing);
        }
    }
}
function createSpaceView(id) {
    const header = el("div", "space-header");
    const icon = el("span", "space-icon", { "aria-hidden": "true" });
    const name = el("span", "space-name");
    const spaceActions = el("button", "space-actions", { "aria-label": "Space options", tabindex: "-1" });
    spaceActions.append(glyph([kDotsPath]));
    header.append(icon, name, spaceActions);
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
    const status = el("div", "space-lock-status");
    const message = el("span", "space-lock-message", { role: "status" });
    const unlock = el("button", "space-unlock");
    unlock.append(glyph(["M5 7V5a3 3 0 0 1 6 0v2", "M3 7h10v7H3Z", "M8 10v1"]));
    unlock.append("Unlock");
    status.append(message, unlock);
    const agent = el("div", "space-agent");
    const agentText = el("span", "space-agent-text", { role: "status" });
    const agentContinue = el("button", "agent-continue");
    agentContinue.textContent = "Continue";
    const agentStop = el("button", "agent-stop");
    agentStop.textContent = "Stop";
    agent.append(agentText, agentContinue, agentStop);
    const space = el("div", "space", { "data-id": id });
    space.append(header, scroll);
    const page = el("div", "space-page");
    page.append(space);
    return {
        page, space, icon, name, scroll, pinned, pinnedList, separator, clear, tabs, tabList, newTab,
        status, message, unlock, agent, agentText, agentContinue, rows: undefined, revealed: undefined,
        essentialsHeight: undefined,
    };
}
// The colors of a themed Space for everything inside `element`.
function setTheme(element, theme) {
    toggle(element, "space-theme", theme !== null);
    if (theme) {
        element.style.setProperty("--open-accent", `light-dark(${theme.accentLight}, ${theme.accentDark})`);
    }
    else {
        element.style.removeProperty("--open-accent");
    }
}
// An overflowing switcher button and its gap (ZenSpaceManager
// onWindowResize: half of the full size, plus the separation).
const kMinSpaceButton = 19;
// Every unpinned tab can close unless it is selected, multiselected or
// playing sound (ZenSpaceManager #getClosableTabs).
function canCloseAll(tabs) {
    return tabs.every(tab => !tab.active && !tab.multiselected && !tab.audible);
}
// SidebarStore::Notice
const kNotices = {
    "disk-full": "Sidebar changes are not saved. The disk is full.",
    "no-access": "Sidebar changes are not saved. Open cannot write to its profile folder.",
    "backup-failed": "Sidebar changes are not saved. The safety copy cannot be written.",
    "write-failed": "Sidebar changes are not saved. The sidebar file cannot be written.",
    "recovered": "Open recovered missing sidebar items and kept your other changes.",
    "inconsistent": "Sidebar changes are not saved. The last good sidebar is safe on disk.",
    "unknown-version": "This version of Open cannot read your sidebar format. The file is unchanged.",
    "unreadable": "Open cannot read your sidebar file. The file stays as it is, and you cannot change the sidebar now.",
    "importing": "Open is adding your imported tabs. You can change the sidebar when they are here.",
    "lost": "Your saved sidebar was damaged. Open kept the damaged file and started a new sidebar.",
};
const kIntegrationOffers = {
    "google_calendar": "Show your next meeting here?",
    "github": "Show your GitHub pull requests and issues here?",
};
export function mountSidebar(sidebar, actions) {
    sidebar.dataset["open"] = "sidebar";
    const pager = new SpacePager({
        settle: async (id) => actions.settleSpace?.(id),
        blend: (from, to, progress) => actions.blendSpaces?.(from, to, progress),
    });
    const mediaControls = mountMediaControls(actions);
    const update = el("button", "update-ready", { hidden: "" });
    update.append("Update ready", el("span", "update-action"));
    update.lastElementChild.textContent = "Restart";
    const library = el("button", "library", { "aria-label": "Library" });
    const libraryIcon = glyph(kLibraryPaths, "0 0 20 20", true);
    libraryIcon.dataset["open"] = "library-icon";
    const libraryCheck = glyph([kCheckPath], "0 0 16 16", false);
    libraryCheck.dataset["open"] = "library-check";
    const libraryRing = createDownloadRing();
    const libraryDot = el("span", "library-dot", { "aria-hidden": "true" });
    library.append(libraryIcon, libraryCheck, libraryRing, libraryDot);
    const switcher = el("div", "space-switcher", { role: "toolbar", "aria-label": "Spaces" });
    const createNew = el("button", "create-new", { "aria-label": "Create new" });
    createNew.append(glyph([kPlusPath]));
    const footer = el("div", "sidebar-footer");
    footer.append(library, switcher, createNew);
    const downloadStatus = el("div", "download-status", {
        role: "status",
        "aria-live": "polite",
        "aria-atomic": "true",
    });
    const notice = el("div", "store-notice", { role: "status" });
    const noticeText = el("span", "store-notice-text");
    notice.append(noticeText);
    const offer = el("div", "integration-offer", { role: "region", "aria-label": "Integration offer" });
    const offerText = el("span", "integration-offer-text");
    const offerActions = el("div", "integration-offer-actions");
    const offerAccept = el("button", "integration-offer-accept", { type: "button" });
    offerAccept.textContent = "Turn On";
    const offerDismiss = el("button", "integration-offer-dismiss", { type: "button" });
    offerDismiss.textContent = "Not Now";
    offerActions.append(offerAccept, offerDismiss);
    offer.append(offerText, offerActions);
    const folderPreview = el("aside", "folder-preview", {
        role: "region",
        "aria-label": "Folder tabs",
        hidden: "",
    });
    sidebar.append(pager.themes, pager.element, mediaControls.element, notice, offer, update, footer, downloadStatus, folderPreview);
    const splitRows = new Map();
    const tabRows = new Map();
    const folderRows = new Map();
    const seenLiveFolders = new Set();
    const shimmerTimers = new Map();
    const spaceButtons = new Map();
    const views = new Map();
    const essentials = new Map();
    // What each row shows.
    const drawn = new WeakMap();
    let drawnMedia = "";
    let drawnDownloads = "";
    let doneCheckTimer;
    let doneCheckActive = false;
    let lastCompleteSeq = 0;
    let lastAnnouncedSeq = 0;
    let current = null;
    function applyDownloadAttrs(dl) {
        const ring = dl?.ring ?? "none";
        const badge = dl?.badge ?? "none";
        const checking = ring === "none" && badge === "done" && doneCheckActive;
        const indeterminate = ring !== "none" && (dl?.progress ?? -1) < 0;
        if (ring === "none") {
            library.removeAttribute("data-dl-ring");
        }
        else {
            setAttr(library, "data-dl-ring", ring);
        }
        toggle(library, "data-dl-indeterminate", indeterminate);
        toggle(library, "data-dl-check", checking);
        const shownBadge = badge === "done" && checking ? "none" : badge;
        if (shownBadge === "none") {
            library.removeAttribute("data-dl-badge");
        }
        else {
            setAttr(library, "data-dl-badge", shownBadge);
        }
        if (checking) {
            library.style.setProperty("--dl-progress", "1");
        }
        else if (ring !== "none" && !indeterminate && dl) {
            const clamped = Math.max(0, Math.min(1, dl.progress));
            library.style.setProperty("--dl-progress", String(clamped));
        }
        else if (library.style.getPropertyValue("--dl-progress")) {
            library.style.removeProperty("--dl-progress");
        }
        const label = formatLibraryLabel(dl);
        setAttr(library, "aria-label", label);
        if (label === "Library") {
            library.removeAttribute("title");
        }
        else {
            setAttr(library, "title", label);
        }
    }
    function updateDownloads(dl) {
        const key = JSON.stringify(dl ?? null);
        if (key === drawnDownloads) {
            return;
        }
        drawnDownloads = key;
        if (dl && dl.eventSeq > lastAnnouncedSeq && dl.eventKind !== "none") {
            lastAnnouncedSeq = dl.eventSeq;
            const text = formatDownloadAnnouncement(dl);
            if (text) {
                setText(downloadStatus, text);
            }
        }
        const ring = dl?.ring ?? "none";
        const badge = dl?.badge ?? "none";
        if (ring === "none" && badge === "done" && dl && dl.justCompleted && dl.completeSeq > lastCompleteSeq) {
            lastCompleteSeq = dl.completeSeq;
            doneCheckActive = true;
            window.clearTimeout(doneCheckTimer);
            doneCheckTimer = window.setTimeout(() => {
                doneCheckTimer = undefined;
                doneCheckActive = false;
                applyDownloadAttrs(current?.downloads ?? null);
            }, kDoneCheckMs);
        }
        else if (ring !== "none" || badge !== "done") {
            if (doneCheckTimer !== undefined) {
                window.clearTimeout(doneCheckTimer);
                doneCheckTimer = undefined;
            }
            doneCheckActive = false;
            if (dl && dl.completeSeq > lastCompleteSeq) {
                lastCompleteSeq = dl.completeSeq;
            }
        }
        applyDownloadAttrs(dl);
    }
    // Zen's implicit sidebar hover: URL field buttons and "Clear" show while
    // the pointer is anywhere in the sidebar.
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
    // Before the click handler, so the click that ends a drag stops there.
    const drag = new TabDrag({
        sidebar, pager: pager.element, switcher,
        page: () => {
            const { space, scroll } = views.get(current.activeSpaceId);
            return { id: current.activeSpaceId, space, header: space.firstElementChild, scroll };
        },
        essentials: () => essentials.get(shownPages.find(page => page.id === current.activeSpaceId).essentials),
        model: () => current,
        layoutEssentials: () => layoutEssentials(shownPages),
    }, actions);
    let folderHoverShowTimer;
    let folderHoverHideTimer;
    let previewFolderId = "";
    function isDragging() {
        return drag.active || document.documentElement.hasAttribute("dragging-tab");
    }
    function hideFolderPreview() {
        window.clearTimeout(folderHoverShowTimer);
        window.clearTimeout(folderHoverHideTimer);
        folderHoverShowTimer = undefined;
        folderHoverHideTimer = undefined;
        previewFolderId = "";
        folderPreview.hidden = true;
        folderPreview.replaceChildren();
    }
    function scheduleHideFolderPreview() {
        window.clearTimeout(folderHoverHideTimer);
        if (!previewFolderId) {
            return;
        }
        folderHoverHideTimer = window.setTimeout(() => {
            folderHoverHideTimer = undefined;
            hideFolderPreview();
        }, kFolderHoverHideMs);
    }
    function showFolderPreview(folderId) {
        if (isDragging() || !current) {
            hideFolderPreview();
            return;
        }
        const folder = findFolder(current.pinned, folderId);
        const folderEl = folderRows.get(folderId);
        if (!folder || !folder.collapsed || !folderEl || !folderEl.isConnected ||
            folderEl.closest('[data-open="space-page"][inert]')) {
            hideFolderPreview();
            return;
        }
        const tabs = descendantTabs(folder.items);
        if (tabs.length === 0) {
            hideFolderPreview();
            return;
        }
        previewFolderId = folderId;
        folderPreview.dataset["folderId"] = folderId;
        const nodes = tabs.map(tab => {
            const item = el("button", "folder-preview-item", {
                type: "button",
                "data-id": tab.id,
            });
            toggle(item, "selected", tab.active);
            const icon = el("span", "folder-preview-icon");
            setIcon(icon, tab.favicon);
            const title = el("span", "folder-preview-title");
            title.textContent = tab.title;
            item.append(icon, title);
            item.addEventListener("click", event => {
                event.stopPropagation();
                hideFolderPreview();
                actions.activate(tab.id, event.altKey);
            });
            return item;
        });
        folderPreview.replaceChildren(...nodes);
        folderPreview.hidden = false;
        const label = find(folderEl, "folder-label");
        const anchor = label.getBoundingClientRect();
        const host = sidebar.getBoundingClientRect();
        const height = folderPreview.offsetHeight;
        const below = anchor.bottom - host.top + 4;
        const top = below + height <= host.height - 8
            ? below
            : Math.max(8, anchor.top - host.top - height - 4);
        folderPreview.style.top = `${Math.round(top)}px`;
    }
    folderPreview.addEventListener("pointerenter", () => {
        window.clearTimeout(folderHoverHideTimer);
        folderHoverHideTimer = undefined;
    });
    folderPreview.addEventListener("pointerleave", () => {
        scheduleHideFolderPreview();
    });
    sidebar.addEventListener("pointerover", event => {
        const label = event.target.closest('[data-open="folder-label"]');
        if (!label || label.contains(event.relatedTarget) || event.buttons || isDragging()) {
            return;
        }
        const folderEl = label.closest('[data-open="folder"]');
        if (!folderEl || !folderEl.hasAttribute("collapsed") ||
            folderEl.closest('[data-open="space-page"][inert]')) {
            return;
        }
        const folderId = folderEl.dataset["id"];
        if (!folderId) {
            return;
        }
        window.clearTimeout(folderHoverHideTimer);
        folderHoverHideTimer = undefined;
        if (previewFolderId === folderId) {
            return;
        }
        window.clearTimeout(folderHoverShowTimer);
        folderHoverShowTimer = window.setTimeout(() => {
            folderHoverShowTimer = undefined;
            showFolderPreview(folderId);
        }, kFolderHoverShowMs);
    });
    sidebar.addEventListener("pointerout", event => {
        const label = event.target.closest('[data-open="folder-label"]');
        if (!label || label.contains(event.relatedTarget)) {
            return;
        }
        window.clearTimeout(folderHoverShowTimer);
        folderHoverShowTimer = undefined;
        const next = event.relatedTarget;
        if (next && folderPreview.contains(next)) {
            return;
        }
        scheduleHideFolderPreview();
    });
    sidebar.addEventListener("pointerdown", event => {
        if (!event.target.closest('[data-open="folder-preview"]')) {
            hideFolderPreview();
        }
    }, true);
    sidebar.addEventListener("dragstart", hideFolderPreview, true);
    sidebar.addEventListener("scroll", event => {
        if (previewFolderId && !folderPreview.contains(event.target)) {
            hideFolderPreview();
        }
    }, true);
    // A toggled-off row is still the next range anchor. Chromium itself
    // requires its anchor to be a member of the selection.
    let rangeAnchor = "";
    let lastActiveTab = "";
    function activateRow(id, event) {
        const accel = accelHeld(event);
        if (event.altKey) {
            actions.activate(id, true);
        }
        else if (!event.shiftKey) {
            rangeAnchor = id;
            actions.activate(id, false, accel);
        }
        else {
            // The pager also keeps the other Spaces and Essentials groups mounted.
            // Collapsed folders only mount revealed rows, so non-inert tabs are the
            // exact visible rows of the active Space in sidebar order.
            const rows = [...pager.element.querySelectorAll('[data-open="tab"]')]
                .filter(row => !row.closest("[inert]"));
            const ids = rows.map(row => row.dataset["id"]);
            const end = ids.indexOf(id);
            if (end < 0) {
                return;
            }
            let start = ids.indexOf(rangeAnchor);
            if (start < 0) {
                start = rows.findIndex(row => row.getAttribute("aria-selected") === "true");
            }
            const range = start < 0 ? [id] : start <= end ?
                ids.slice(start, end + 1) : ids.slice(end, start + 1).reverse();
            actions.selectRange(range, accel);
        }
    }
    sidebar.addEventListener("mousedown", event => {
        if (event.shiftKey && !event.target.closest("input")) {
            event.preventDefault();
        }
    });
    // Every action is a button (the folder label is role="button"); a click
    // elsewhere on a tab row activates the tab.
    sidebar.addEventListener("click", event => {
        const target = event.target;
        const button = target.closest('button, [data-open="folder-label"]');
        const tabId = (target.closest('[data-open="tab"]') ??
            target.closest('[data-open="split"]')?.querySelector('[data-open="tab"]'))?.dataset["id"] ?? "";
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
            case "live-folder-state-action": {
                const folderId = button.closest('[data-open="folder"]').dataset["id"];
                return actions.retryLiveFolder?.(folderId);
            }
            case "folder-label": {
                hideFolderPreview();
                return actions.toggleFolder(button.closest('[data-open="folder"]').dataset["id"]);
            }
            case "new-tab": return actions.newTab();
            case "clear-tabs": return actions.closeUnpinned();
            case "space-unlock": return actions.requestSpaceUnlock?.();
            case "agent-stop": return actions.stopAgent?.(current.activeSpaceId);
            case "agent-continue": return actions.continueAgent?.(current.activeSpaceId);
            case "space-actions": return actions.openSpaceMenu(current.activeSpaceId);
            case "space-button": return actions.switchSpace(button.dataset["id"]);
            case "library": {
                const dl = current?.downloads;
                if (dl?.needsAnswer) {
                    return actions.openLibrary("warning");
                }
                const openDownloads = Boolean(dl && (dl.ring !== "none" || dl.badge !== "none"));
                return actions.openLibrary(openDownloads ? "downloads" : undefined);
            }
            case "update-ready": return actions.restartToUpdate?.();
            case "create-new": return actions.createNew();
            case "integration-offer-accept":
                if (current?.integrationOffer)
                    actions.respondIntegrationOffer?.(current.integrationOffer, true);
                return;
            case "integration-offer-dismiss":
                if (current?.integrationOffer)
                    actions.respondIntegrationOffer?.(current.integrationOffer, false);
                return;
        }
        if (tabId) {
            activateRow(tabId, event);
        }
    });
    // Enter or Space activates a focused tab or toggles a folder;
    // Right arrow opens a collapsed folder.
    sidebar.addEventListener("keydown", event => {
        const target = event.target;
        if (event.key === "ArrowRight" && target.matches('[data-open="folder-label"]')) {
            const folder = target.closest('[data-open="folder"]');
            if (folder?.hasAttribute("collapsed")) {
                event.preventDefault();
                hideFolderPreview();
                actions.toggleFolder(folder.dataset["id"]);
            }
            return;
        }
        if (event.key !== "Enter" && event.key !== " ") {
            return;
        }
        if (target.matches('[data-open="tab"]')) {
            event.preventDefault();
            activateRow(target.dataset["id"], event);
        }
        else if (target.matches('[data-open="folder-label"]')) {
            event.preventDefault();
            hideFolderPreview();
            actions.toggleFolder(target.closest('[data-open="folder"]').dataset["id"]);
        }
    });
    // Middle click closes a tab.
    sidebar.addEventListener("auxclick", event => {
        const target = event.target;
        const row = target.closest('[data-open="tab"]') ??
            target.closest('[data-open="split"]')?.querySelector('[data-open="tab"]');
        if (event.button === 1 && row) {
            event.preventDefault();
            actions.close(row.dataset["id"]);
        }
    });
    // Every page leaves room for the Essentials over it.
    function layoutEssentials(pages) {
        const heights = new Map();
        for (const [key, group] of essentials) {
            heights.set(key, group.offsetHeight);
        }
        for (const { id, essentials: key } of pages) {
            const view = views.get(id);
            const height = heights.get(key) ?? 0;
            if (view.essentialsHeight !== height) {
                view.essentialsHeight = height;
                view.space.style.setProperty("--open-essentials-height", `${height}px`);
            }
        }
    }
    // Batches all geometry reads across Essentials height, label/list overflow,
    // selected-row reveal, and Space switcher before applying DOM writes so one
    // render triggers a single layout pass instead of sequential forced reflows.
    function syncLayout(pass) {
        const heights = new Map();
        for (const [key, group] of essentials) {
            heights.set(key, group.offsetHeight);
        }
        const essentialWrites = [];
        const deltaByView = new Map();
        for (const { id, essentials: key } of pass.pages) {
            const view = views.get(id);
            const height = heights.get(key) ?? 0;
            const prevHeight = view.essentialsHeight ?? 0;
            if (height !== prevHeight) {
                deltaByView.set(view, height - prevHeight);
            }
            if (view.essentialsHeight !== height) {
                essentialWrites.push({ view, height });
            }
        }
        const labelWrites = [];
        if (pass.overflowRows) {
            for (const row of pass.overflowRows) {
                const label = find(row, "tab-label-container");
                const overflowing = label.scrollWidth > label.clientWidth;
                if (label.hasAttribute("overflowing") !== overflowing) {
                    labelWrites.push({ label, overflowing });
                }
            }
        }
        const listWrites = [];
        const revealWrites = [];
        if (pass.checkLists || pass.doReveal) {
            for (const view of views.values()) {
                const { scroll } = view;
                const deltaH = deltaByView.get(view) ?? 0;
                const effectiveHeight = Math.max(0, scroll.clientHeight - deltaH);
                if (pass.checkLists) {
                    const overflowing = scroll.scrollHeight > effectiveHeight;
                    if (scroll.hasAttribute("overflowing") !== overflowing) {
                        listWrites.push({ scroll, overflowing });
                    }
                }
                if (pass.doReveal && effectiveHeight > 0) {
                    const row = scroll.querySelector('[data-open="tab"]:is([aria-selected="true"], [resumes])');
                    const id = row?.dataset["id"] ?? "";
                    if (id !== view.revealed) {
                        let distance = 0;
                        let behavior = "instant";
                        if (row) {
                            const list = scroll.getBoundingClientRect();
                            const { top, bottom } = row.getBoundingClientRect();
                            distance = Math.min(top - list.top, Math.max(bottom - list.bottom + deltaH, 0));
                            const smooth = !pass.revealStill && !view.page.inert;
                            const near = Math.abs(distance) < effectiveHeight;
                            behavior = smooth && near ? "smooth" : "instant";
                        }
                        revealWrites.push({ view, id, distance, behavior });
                    }
                }
            }
        }
        let switcherOverflow = false;
        let switcherOverflowChanged = false;
        let switcherScrollDelta = 0;
        let activeSpaceButton = null;
        if (pass.doSwitcher) {
            switcherOverflow = spaceButtons.size * kMinSpaceButton > switcher.clientWidth;
            switcherOverflowChanged = switcher.hasAttribute("icons-overflow") !== switcherOverflow;
            activeSpaceButton = switcher.querySelector("[active]");
            if (!switcherOverflowChanged && activeSpaceButton) {
                const { left, right } = switcher.getBoundingClientRect();
                const box = activeSpaceButton.getBoundingClientRect();
                switcherScrollDelta = Math.min(box.left - left, Math.max(box.right - right, 0));
            }
        }
        for (const { view, height } of essentialWrites) {
            view.essentialsHeight = height;
            view.space.style.setProperty("--open-essentials-height", `${height}px`);
        }
        for (const { label, overflowing } of labelWrites) {
            toggle(label, "overflowing", overflowing);
        }
        for (const { scroll, overflowing } of listWrites) {
            toggle(scroll, "overflowing", overflowing);
        }
        for (const { view, id, distance, behavior } of revealWrites) {
            view.revealed = id;
            if (distance) {
                view.scroll.scrollBy({ top: distance, behavior });
            }
        }
        if (pass.doSwitcher) {
            if (switcherOverflowChanged) {
                toggle(switcher, "icons-overflow", switcherOverflow);
                if (activeSpaceButton) {
                    const { left, right } = switcher.getBoundingClientRect();
                    const box = activeSpaceButton.getBoundingClientRect();
                    switcherScrollDelta = Math.min(box.left - left, Math.max(box.right - right, 0));
                }
            }
            if (switcherScrollDelta) {
                switcher.scrollLeft += switcherScrollDelta;
            }
        }
    }
    // A wheel without a horizontal axis reaches every icon too.
    switcher.addEventListener("wheel", event => {
        if (!event.deltaX) {
            switcher.scrollLeft += event.deltaY;
        }
    }, { passive: true });
    const lists = () => [...views.values()].map(view => view.scroll);
    let shownPages = [];
    // A sidebar that collapses, expands or is dragged changes width on every
    // frame. Measure the labels once, when the width settles.
    let settled;
    const resized = new ResizeObserver(() => {
        clearTimeout(settled);
        settled = setTimeout(() => markOverflow(tabRows.values(), lists()), 100);
        syncLayout({
            pages: shownPages,
            overflowRows: null,
            checkLists: false,
            doReveal: !drag.active,
            revealStill: true,
            doSwitcher: true,
        });
    });
    resized.observe(sidebar);
    function draw(model) {
        const initial = current === null;
        const switched = current?.activeSpaceId !== model.activeSpaceId;
        const recounted = current?.spaces.length !== model.spaces.length;
        const activeTab = model.essentials.find(tab => tab.active)?.id ||
            findActiveTab(model.pinned) ||
            model.tabs.find(tab => tab.active)?.id || "";
        if (switched || (activeTab !== lastActiveTab && activeTab !== rangeAnchor)) {
            rangeAnchor = "";
        }
        lastActiveTab = activeTab;
        current = model;
        const pages = model.spaces.map(({ id }) => model.pages?.find(page => page.id === id) ??
            { id, theme: null, essentials: "", resumeTab: null, pinned: [], tabs: [] });
        shownPages = pages;
        const changedRows = new Set();
        // The tab that the page being filled resumes.
        let resumeTab = null;
        const tabRow = (data, kind) => {
            let row = tabRows.get(data.id);
            if (!row) {
                row = createTab(data.id);
                tabRows.set(data.id, row);
            }
            const separate = row === hoveredPin && duplicate;
            const selected = data.active && !model.urlbarNewtab;
            const resumes = data.id === resumeTab;
            const prev = drawn.get(row);
            if (!prev || !sameTabRow(prev, data, kind, separate, selected, resumes)) {
                drawn.set(row, saveDrawnTab(prev, data, kind, separate, selected, resumes));
                updateTab(row, data, kind, separate, selected, resumes);
                changedRows.add(row);
            }
            return row;
        };
        const folderRow = (data) => {
            let row = folderRows.get(data.id);
            if (!row) {
                row = createFolder(data.id);
                folderRows.set(data.id, row);
            }
            const revealed = data.collapsed
                ? descendantTabs(data.items).filter(tab => data.revealed.includes(tab.id))
                : [];
            const active = revealed.length > 0;
            toggle(row, "collapsed", data.collapsed);
            toggle(row, "has-active", active);
            const label = find(row, "folder-label");
            setAttr(label, "aria-expanded", String(!data.collapsed));
            const svg = find(row, "folder-icon").firstElementChild;
            setAttr(svg, "state", data.collapsed ? "close" : "open");
            setAttr(svg, "active", String(data.collapsed && active));
            updateFolderIcon(svg, data.liveFolder);
            const live = data.liveFolder ?? null;
            toggle(row, "live-folder", live !== null);
            toggle(row, "live-loading", Boolean(live?.loading));
            const nameEl = find(row, "folder-name");
            setText(nameEl, data.name || (live?.loading ? "Loading…" : ""));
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
                    setAttr(nameEl, "live-folder-animation", "true");
                }
                else if (!shimmerTimers.has(data.id)) {
                    nameEl.removeAttribute("live-folder-animation");
                }
            }
            else {
                nameEl.removeAttribute("live-folder-animation");
            }
            const resetBtn = find(row, "folder-reset");
            // An open folder says what is wrong in its first row.
            if (live?.error && data.collapsed) {
                const tip = liveFolderErrorTooltip(live.error);
                setAttr(resetBtn, "live-folder-action", data.id);
                setAttr(resetBtn, "data-error", live.error);
                setAttr(resetBtn, "aria-label", tip);
                setAttr(resetBtn, "title", tip);
            }
            else {
                resetBtn.removeAttribute("live-folder-action");
                resetBtn.removeAttribute("data-error");
                setAttr(resetBtn, "aria-label", "Unload Folder Tabs");
                resetBtn.removeAttribute("title");
            }
            const items = data.collapsed ? revealed : data.items;
            const children = grouped(items, pinnedItem);
            if (live && !data.collapsed) {
                if (live.error === "github-no-auth") {
                    children.unshift(createLiveFolderStateRow("signed-out", "", "Sign in to GitHub"));
                }
                else if (live.error === "offline") {
                    children.unshift(createLiveFolderStateRow("offline", "Offline", "Retry"));
                }
                else if (live.error && items.length === 0) {
                    children.unshift(createLiveFolderStateRow("error", "Could not update", "Retry"));
                }
                else if (!live.loading && !live.error && live.lastFetchedMs > 0 && items.length === 0) {
                    const emptyMsg = live.type === "github:pull-requests"
                        ? "No open pull requests"
                        : live.type === "github:issues"
                            ? "No open issues"
                            : "No items yet";
                    children.push(createLiveFolderStateRow("empty", emptyMsg));
                }
            }
            place(row.querySelector(':scope > [data-open="folder-items"]'), children);
            return row;
        };
        const pinnedItem = (item) => (item.kind === "tab" ? tabRow(item, "pinned") : folderRow(item));
        function grouped(items, renderItem, essential = false) {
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
                if (!groups.has(group)) {
                    nodes.push(group);
                    groups.set(group, []);
                }
                groups.get(group).push(row);
            }
            for (const [group, rows] of groups) {
                toggle(group, "essential", essential);
                setAttr(group, "data-count", String(rows.length));
                place(group, rows);
            }
            return nodes;
        }
        const activePage = pages.find(page => page.id === model.activeSpaceId);
        const liveSpaces = new Set(model.spaces.map(space => space.id));
        for (const [id, view] of views) {
            if (!liveSpaces.has(id)) {
                view.page.remove();
                views.delete(id);
            }
        }
        // One group per container that a Space shows.
        const keys = new Set(pages.map(page => page.essentials));
        for (const key of essentials.keys()) {
            if (!keys.has(key)) {
                essentials.delete(key);
            }
        }
        for (const key of keys) {
            let group = essentials.get(key);
            if (!group) {
                group = el("section", "essentials", { role: "tablist", "aria-label": "Essentials" });
                essentials.set(key, group);
                resized.observe(group);
            }
            const shown = key === activePage.essentials;
            const users = shown ? [activePage] : pages.filter(page => page.essentials === key);
            const page = users[0];
            resumeTab = !shown && users.every(user => user.resumeTab === page.resumeTab) ? page.resumeTab : null;
            place(group, grouped(shown ? model.essentials : model.otherEssentials?.get(key) ?? [], tab => tabRow(tab, "essential"), true));
            toggle(group, "inert", !shown);
            setTheme(group, page.theme);
        }
        model.spaces.forEach((space, index) => {
            const page = pages[index];
            const active = page === activePage;
            let view = views.get(space.id);
            if (!view) {
                view = createSpaceView(space.id);
                views.set(space.id, view);
            }
            if (active || view.rows !== page) {
                const pinned = active ? model.pinned : page.pinned;
                const tabs = active ? model.tabs : page.tabs;
                view.rows = active ? null : page;
                resumeTab = active ? null : page.resumeTab;
                place(view.pinnedList, grouped(pinned, pinnedItem));
                place(view.tabList, grouped(tabs, tab => tabRow(tab, "normal")));
                // Zen hides the separator when the Space has no normal tab
                // (ZenSpaceManager updateShouldHideSeparator).
                toggle(view.pinned, "hide-separator", tabs.length === 0);
                toggle(view.separator, "inert", tabs.length === 0);
                toggle(view.pinned, "empty", pinned.length === 0);
                toggle(view.clear, "can-close", canCloseAll(tabs));
            }
            toggle(view.newTab, "hidden", model.showNewTab === false);
            toggle(view.newTab, "in-urlbar", active && !!model.urlbarNewtab);
            place(view.tabs, model.newTabTop === false ? [view.tabList, view.newTab] : [view.newTab, view.tabList]);
            toggle(view.page, "inert", !active);
            toggle(view.space, "active", active);
            if (initial && active) {
                view.space.setAttribute("no-light", "");
            }
            else if (!active && view.space.hasAttribute("no-light")) {
                view.space.removeAttribute("no-light");
            }
            toggle(view.space, "locked", !!space.locked);
            toggle(view.scroll, "inert", !!space.locked);
            place(view.space, [view.space.firstElementChild, ...(space.agent ? [view.agent] : []),
                ...(space.locked ? [view.status] : []), view.scroll]);
            if (space.agent) {
                const { name, paused } = space.agent;
                toggle(view.agent, "paused", paused);
                setText(view.agentText, paused ? "You have control" : name);
                setAttr(view.agentText, "title", paused ? `${name} waits until you continue` : `${name} works in this Space`);
                toggle(view.agentContinue, "hidden", !paused);
            }
            setText(view.message, !space.locked ? "" : active && model.authError
                ? "Couldn’t verify your identity. Try again."
                : active && model.authPending ? "Waiting for verification…" : "This Space is locked");
            toggle(view.unlock, "disabled", active && !!model.authPending);
            setText(view.name, space.name);
            setText(view.icon, spaceIcon(space));
            setTheme(view.space, page.theme);
        });
        setTheme(mediaControls.element, activePage.theme);
        setTheme(footer, activePage.theme);
        toggle(sidebar, "loading", !!model.loading);
        setAttr(sidebar, "aria-busy", String(!!model.loading));
        setText(noticeText, kNotices[model.notice ?? ""] ?? "");
        toggle(notice, "shown", !!noticeText.textContent);
        const offerService = model.integrationOffer ?? "";
        const offerCopy = kIntegrationOffers[offerService] ?? "";
        setText(offerText, offerCopy);
        setAttr(offer, "data-service", offerService);
        toggle(offer, "shown", Boolean(offerCopy));
        setTheme(offer, activePage.theme);
        setTheme(update, activePage.theme);
        toggle(update, "hidden", !model.update);
        toggle(update, "overdue", model.update === "overdue");
        if (hoveredPin && (!sidebar.contains(hoveredPin) || !hoveredPin.hasAttribute("changed-url"))) {
            hoveredPin = null;
        }
        const media = JSON.stringify(model.media);
        if (media !== drawnMedia) {
            drawnMedia = media;
            mediaControls.render(model.media);
        }
        updateDownloads(model.downloads);
        place(switcher, model.spaces.map(item => {
            let button = spaceButtons.get(item.id);
            if (!button) {
                button = createSpaceButton(item.id);
                spaceButtons.set(item.id, button);
            }
            updateSpaceButton(button, item, item.id === model.activeSpaceId);
            return button;
        }));
        setAttr(switcher, "space-count", String(model.spaces.length));
        pager.update(pages.map(page => {
            const view = views.get(page.id);
            return { id: page.id, element: view.page, body: view.space, theme: page.theme, essentials: page.essentials };
        }), essentials, model.activeSpaceId);
        for (const cache of [splitRows, tabRows, folderRows, spaceButtons]) {
            for (const [id, row] of cache) {
                if (!sidebar.contains(row)) {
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
        syncLayout({
            pages,
            overflowRows: changedRows.size ? [...changedRows].filter(row => sidebar.contains(row)) : null,
            checkLists: true,
            doReveal: !drag.active,
            revealStill: switched || reducedMotion.matches,
            doSwitcher: switched || recounted,
        });
        if (previewFolderId) {
            if (switched || isDragging()) {
                hideFolderPreview();
            }
            else {
                showFolderPreview(previewFolderId);
            }
        }
    }
    return {
        render: model => {
            const focused = document.activeElement?.closest("[role=tab]");
            const selected = () => sidebar.querySelector("[aria-selected=true]");
            const before = selected()?.dataset["id"];
            drag.render(() => draw(model));
            if (focused) {
                // The focus goes with the selection. Otherwise it stays, also when the
                // row got a new place. The page may still be out of view; the pager
                // brings it in.
                const now = selected();
                (focused.isConnected && now?.dataset["id"] === before ? focused : now)?.focus({ preventScroll: true });
            }
        },
        moveSelected: down => void drag.step(down),
    };
}
