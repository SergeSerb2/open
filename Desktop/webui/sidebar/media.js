// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Open Desktop sidebar: media controls & WebRTC sharing card stack.
// Adapted from Zen, commit a9b6d24f890de22ec0ea6b547d278431a2c02ed1:
//   src/zen/media/ZenMediaController.sys.mjs
//   src/zen/media/zen-media-controls.inc.xhtml
// Changes: XUL elements become HTML with data-open names; all button icons are
// our own recreated inline SVGs (hard rule 1).
const kSvgNs = "http://www.w3.org/2000/svg";
const kMaxStackedCards = 3;
const kMaxPeekLevels = 2;
// Own 16x16 SVG icons (hard rule 1: no Zen/Nucleo assets).
const kPlayPath = "M4.5 3.25 13 8l-8.5 4.75Z";
const kPausePaths = ["M4.5 3.25h2.5v9.5H4.5Z", "M9.5 3.25H12v9.5H9.5Z"];
const kPrevPaths = ["M3.5 3.5h1.5v9H3.5Z", "M12.5 3.75 5.5 8l7 4.25Z"];
const kNextPaths = ["M3.5 3.75 10.5 8l-7 4.25Z", "M11 3.5h1.5v9H11Z"];
const kVolumePaths = [
    "M2.5 6.25h2.5l3.25-2.75v9L5 9.75H2.5Z",
    "M10.75 5.75a3.25 3.25 0 0 1 0 4.5",
    "M12.5 4a5.5 5.5 0 0 1 0 8",
];
const kVolumeMutedPaths = [
    "M2.5 6.25h2.5l3.25-2.75v9L5 9.75H2.5Z",
    "M10.5 6 14 9.5M14 6 10.5 9.5",
];
const kPipPaths = [
    "M2.5 3.75h11a1 1 0 0 1 1 1v6.5a1 1 0 0 1-1 1h-11a1 1 0 0 1-1-1v-6.5a1 1 0 0 1 1-1Z",
    "M8.25 7.5h4.25v3H8.25Z",
];
const kClosePath = "M4.25 4.25 11.75 11.75M11.75 4.25 4.25 11.75";
const kFocusScreenPaths = [
    "M2.5 3.5h11a1 1 0 0 1 1 1v6.25a1 1 0 0 1-1 1h-11a1 1 0 0 1-1-1V4.5a1 1 0 0 1 1-1Z",
    "M5.5 13.25h5M8 11.75v1.5",
];
const kMicPaths = [
    "M6 3.5a2 2 0 0 1 4 0v4a2 2 0 0 1-4 0Z",
    "M4 7.5a4 4 0 0 0 8 0M8 11.5v2M5.75 13.5h4.5",
];
const kMicMutedPaths = [
    "M6 3.5a2 2 0 0 1 4 0v4a2 2 0 0 1-4 0Z",
    "M4 7.5a4 4 0 0 0 8 0M8 11.5v2M2.5 2.5 13.5 13.5",
];
const kCameraPaths = [
    "M2.25 4.75h7.5a1 1 0 0 1 1 1v4.5a1 1 0 0 1-1 1h-7.5a1 1 0 0 1-1-1v-4.5a1 1 0 0 1 1-1Z",
    "M10.75 6.75 14 4.75v6.5l-3.25-2Z",
];
const kCameraMutedPaths = [
    "M2.25 4.75h7.5a1 1 0 0 1 1 1v4.5a1 1 0 0 1-1 1h-7.5a1 1 0 0 1-1-1v-4.5a1 1 0 0 1 1-1Z",
    "M10.75 6.75 14 4.75v6.5l-3.25-2Z",
    "M2.5 2.5 13.5 13.5",
];
const kNotePath = "M6 12.25V4.25l6.5-1.5v7.5M6 12.25a1.5 1.5 0 1 1-3 0 1.5 1.5 0 0 1 3 0Zm6.5-2a1.5 1.5 0 1 1-3 0 1.5 1.5 0 0 1 3 0Z";
function el(tag, name, attrs = {}) {
    const element = document.createElement(tag);
    element.dataset["open"] = name;
    for (const [key, value] of Object.entries(attrs)) {
        element.setAttribute(key, value);
    }
    return element;
}
function glyph(paths, filled = false, cls = "") {
    const svg = document.createElementNS(kSvgNs, "svg");
    svg.setAttribute("viewBox", "0 0 16 16");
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
        svg.append(path);
    }
    return svg;
}
function formatSecondsToTime(seconds) {
    if (!seconds || !Number.isFinite(seconds)) {
        return "0:00";
    }
    const totalSeconds = Math.max(0, Math.ceil(seconds));
    const hours = Math.floor(totalSeconds / 3600);
    const minutes = Math.floor((totalSeconds % 3600) / 60).toString();
    const secs = (totalSeconds % 60).toString();
    if (hours > 0) {
        return `${hours}:${minutes.padStart(2, "0")}:${secs.padStart(2, "0")}`;
    }
    return `${minutes}:${secs.padStart(2, "0")}`;
}
export function mountMediaControls(actions) {
    const toolbar = el("section", "media-controls", {
        role: "region",
        "aria-label": "Media controls",
        hidden: "",
    });
    const cards = new Map();
    function clearCardTimer(node) {
        if (node.timer !== null) {
            window.clearInterval(node.timer);
            node.timer = null;
        }
    }
    function setProgressVisual(node, position, duration) {
        const pct = duration > 0 ? Math.max(0, Math.min(100, (position / duration) * 100)) : 0;
        node.currentTimeEl.textContent = formatSecondsToTime(position);
        node.durationEl.textContent = formatSecondsToTime(duration);
        node.progressBar.value = String(pct);
        node.progressBar.style.setProperty("--open-media-progress", `${pct}%`);
    }
    function updateOverflows(node) {
        for (const label of [node.titleEl, node.artistEl]) {
            label.removeAttribute("overflow");
            const parent = label.parentElement;
            if (parent && label.scrollWidth > parent.clientWidth) {
                label.setAttribute("overflow", "");
            }
        }
    }
    function createCardNode(key, initial) {
        const card = el("div", "media-card", {
            "data-tab-id": initial.tabId,
            "data-card-key": key,
        });
        const main = el("div", "media-main");
        const hoverSection = el("div", "media-hover-section");
        const infoContainer = el("div", "media-info-container");
        infoContainer.classList.add("show-on-hover");
        const infoVbox = el("div", "media-info", {
            role: "button",
            tabindex: "0",
        });
        const titleEl = el("span", "media-title");
        const artistEl = el("span", "media-artist");
        infoVbox.append(titleEl, artistEl);
        infoVbox.addEventListener("keydown", event => {
            if (event.key === "Enter" || event.key === " ") {
                event.preventDefault();
                event.stopPropagation();
                actions.mediaAction?.(node.data.tabId, "focus");
            }
        });
        const topButtons = el("div", "media-top-buttons");
        const pipBtn = el("button", "media-pip", {
            type: "button",
            "aria-label": "Picture-in-Picture",
        });
        pipBtn.append(glyph(kPipPaths));
        const closeBtn = el("button", "media-close", {
            type: "button",
            "aria-label": "Close media controls",
        });
        closeBtn.append(glyph([kClosePath]));
        topButtons.append(pipBtn, closeBtn);
        infoContainer.append(infoVbox, topButtons);
        const progressRow = el("div", "media-progress-row");
        progressRow.classList.add("show-on-hover");
        const currentTimeEl = el("span", "media-current-time");
        currentTimeEl.textContent = "0:00";
        const progressBar = el("input", "media-progress-bar", {
            type: "range",
            min: "0",
            max: "100",
            step: "0.1",
            value: "0",
            "aria-label": "Seek position",
        });
        const durationEl = el("span", "media-duration");
        durationEl.textContent = "0:00";
        progressRow.append(currentTimeEl, progressBar, durationEl);
        hoverSection.append(infoContainer, progressRow);
        const controlsRow = el("div", "media-controls-row");
        const focusBtn = el("button", "media-focus", {
            type: "button",
            "aria-label": "Switch to media tab",
        });
        const faviconEl = el("span", "media-favicon");
        const focusHoverIcon = el("span", "media-focus-hover-icon");
        focusHoverIcon.append(glyph(kFocusScreenPaths));
        const notes = el("span", "media-notes", { "aria-hidden": "true" });
        notes.append(glyph([kNotePath], false, "note-a"), glyph([kNotePath], false, "note-b"));
        focusBtn.append(faviconEl, focusHoverIcon, notes);
        const playbackButtons = el("div", "media-playback-buttons");
        const prevBtn = el("button", "media-prev", {
            type: "button",
            "aria-label": "Previous track",
        });
        prevBtn.append(glyph(kPrevPaths, true));
        const playPauseBtn = el("button", "media-playpause", {
            type: "button",
            "aria-label": "Play or pause",
        });
        playPauseBtn.append(glyph([kPlayPath], true, "icon-play"), glyph(kPausePaths, true, "icon-pause"));
        const nextBtn = el("button", "media-next", {
            type: "button",
            "aria-label": "Next track",
        });
        nextBtn.append(glyph(kNextPaths, true));
        playbackButtons.append(prevBtn, playPauseBtn, nextBtn);
        const muteBtn = el("button", "media-mute", {
            type: "button",
            "aria-label": "Mute audio",
        });
        muteBtn.append(glyph(kVolumePaths, false, "icon-unmuted"), glyph(kVolumeMutedPaths, false, "icon-muted"));
        const deviceButtons = el("div", "media-device-buttons");
        const micBtn = el("button", "media-mute-mic", {
            type: "button",
            "aria-label": "Mute microphone",
        });
        micBtn.append(glyph(kMicPaths, false, "icon-mic-on"), glyph(kMicMutedPaths, false, "icon-mic-off"));
        const cameraBtn = el("button", "media-mute-camera", {
            type: "button",
            "aria-label": "Turn off camera",
        });
        cameraBtn.append(glyph(kCameraPaths, false, "icon-cam-on"), glyph(kCameraMutedPaths, false, "icon-cam-off"));
        deviceButtons.append(micBtn, cameraBtn);
        controlsRow.append(focusBtn, playbackButtons, muteBtn, deviceButtons);
        main.append(hoverSection, controlsRow);
        card.append(main);
        const node = {
            element: card,
            titleEl,
            artistEl,
            currentTimeEl,
            durationEl,
            progressBar,
            focusBtn,
            faviconEl,
            prevBtn,
            playPauseBtn,
            nextBtn,
            muteBtn,
            pipBtn,
            closeBtn,
            micBtn,
            cameraBtn,
            data: initial,
            livePosition: initial.position,
            seeking: false,
            timer: null,
        };
        // Clicking card body outside buttons and progress bar focuses source tab
        // (ZenMediaController.sys.mjs:97-102).
        card.addEventListener("click", event => {
            const target = event.target;
            const btn = target.closest("button");
            if (btn) {
                event.stopPropagation();
                const tabId = node.data.tabId;
                switch (btn.dataset["open"]) {
                    case "media-focus":
                        actions.mediaAction?.(tabId, "focus");
                        return;
                    case "media-playpause":
                        actions.mediaAction?.(tabId, "toggle");
                        return;
                    case "media-prev":
                        actions.mediaAction?.(tabId, "prev");
                        return;
                    case "media-next":
                        actions.mediaAction?.(tabId, "next");
                        return;
                    case "media-mute":
                        actions.mediaAction?.(tabId, "mute");
                        return;
                    case "media-pip":
                        actions.mediaAction?.(tabId, "pip");
                        return;
                    case "media-close":
                        actions.mediaAction?.(tabId, node.data.sharing ? "close-sharing" : "close");
                        return;
                    case "media-mute-mic":
                        actions.mediaAction?.(tabId, "mute-mic");
                        return;
                    case "media-mute-camera":
                        actions.mediaAction?.(tabId, "mute-camera");
                        return;
                }
                return;
            }
            if (target.closest('[data-open="media-progress-row"]')) {
                return;
            }
            actions.mediaAction?.(node.data.tabId, "focus");
        });
        // Seek drag pauses playback and updates current time; release calls seekTo
        // and resumes (ZenMediaController.sys.mjs:365-377).
        progressBar.addEventListener("input", () => {
            if (!node.data.hasPosition || node.data.duration <= 0) {
                return;
            }
            if (!node.seeking) {
                node.seeking = true;
                actions.mediaAction?.(node.data.tabId, "pause");
            }
            const value = Number.parseFloat(progressBar.value);
            const nextTime = (value / 100) * node.data.duration;
            node.livePosition = nextTime;
            setProgressVisual(node, nextTime, node.data.duration);
        });
        progressBar.addEventListener("change", () => {
            node.seeking = false;
            if (!node.data.hasPosition || node.data.duration <= 0 || !node.data.canSeek) {
                return;
            }
            const value = Number.parseFloat(progressBar.value);
            const nextPos = (value / 100) * node.data.duration;
            node.livePosition = nextPos;
            actions.mediaSeek?.(node.data.tabId, nextPos);
        });
        return node;
    }
    function updateCardNode(node, data, index) {
        node.data = data;
        const { element } = node;
        element.dataset["tabId"] = data.tabId;
        element.classList.toggle("playing", data.playing);
        element.toggleAttribute("playing", data.playing);
        element.toggleAttribute("muted", data.muted);
        element.toggleAttribute("media-sharing", data.sharing);
        element.toggleAttribute("media-position-hidden", data.sharing || !data.hasPosition);
        element.toggleAttribute("can-pip", !data.sharing && data.canPip);
        element.toggleAttribute("pip", data.inPip);
        element.toggleAttribute("mic-muted", data.micMuted);
        element.toggleAttribute("camera-muted", data.cameraMuted);
        element.toggleAttribute("stack-overflow", index >= kMaxStackedCards);
        element.toggleAttribute("stacked-behind", index > 0);
        element.style.setProperty("--open-media-card-index", String(index));
        element.style.setProperty("--open-media-card-peek-level", String(Math.min(index, kMaxPeekLevels)));
        element.style.zIndex = String(100 - index);
        node.titleEl.textContent = data.title;
        node.artistEl.textContent = data.artist;
        node.faviconEl.toggleAttribute("blank", data.favicon === null);
        node.faviconEl.style.backgroundImage =
            data.favicon === null ? "" : `url(${JSON.stringify(data.favicon)})`;
        node.prevBtn.disabled = !data.canPrev;
        node.playPauseBtn.disabled = !data.canPlayPause;
        node.playPauseBtn.setAttribute("aria-label", data.playing ? "Pause" : "Play");
        node.nextBtn.disabled = !data.canNext;
        node.muteBtn.setAttribute("aria-label", data.muted ? "Unmute" : "Mute");
        node.progressBar.disabled = !data.canSeek;
        node.micBtn.hidden = !(data.hasMic && data.canMuteMic);
        node.micBtn.setAttribute("aria-label", data.micMuted ? "Unmute microphone" : "Mute microphone");
        node.cameraBtn.hidden = !(data.hasCamera && data.canMuteCamera);
        node.cameraBtn.setAttribute("aria-label", data.cameraMuted ? "Turn on camera" : "Turn off camera");
        clearCardTimer(node);
        if (!data.sharing && data.hasPosition && data.duration > 0) {
            if (!node.seeking) {
                node.livePosition = data.position;
                setProgressVisual(node, node.livePosition, data.duration);
            }
            if (data.playing) {
                node.timer = window.setInterval(() => {
                    if (node.seeking || !node.data.playing) {
                        return;
                    }
                    node.livePosition = Math.max(0, Math.min(node.data.duration, node.livePosition + node.data.playbackRate));
                    setProgressVisual(node, node.livePosition, node.data.duration);
                }, 1000);
            }
        }
        updateOverflows(node);
    }
    function render(state) {
        const visibleCards = (state?.barVisible ? state.cards : []).filter(c => c.visible);
        const liveKeys = new Set();
        const orderedElements = [];
        visibleCards.forEach((data, index) => {
            const key = `${data.sharing ? "sharing" : "media"}-${data.tabId}`;
            liveKeys.add(key);
            let node = cards.get(key);
            if (!node) {
                node = createCardNode(key, data);
                cards.set(key, node);
            }
            updateCardNode(node, data, index);
            orderedElements.push(node.element);
        });
        for (const [key, node] of cards) {
            if (!liveKeys.has(key)) {
                clearCardTimer(node);
                node.element.remove();
                cards.delete(key);
            }
        }
        // Place in order without unnecessarily detaching existing nodes.
        let next = toolbar.firstElementChild;
        for (const elNode of orderedElements) {
            if (elNode === next) {
                next = next.nextElementSibling;
            }
            else {
                toolbar.insertBefore(elNode, next);
            }
        }
        while (next) {
            const stale = next;
            next = next.nextElementSibling;
            stale.remove();
        }
        const showBar = visibleCards.length > 0;
        const wasHidden = toolbar.hidden;
        toolbar.hidden = !showBar;
        const stackedCount = Math.min(visibleCards.length, kMaxStackedCards);
        toolbar.style.setProperty("--open-media-stack-behind", String(Math.max(Math.min(stackedCount - 1, kMaxPeekLevels), 0)));
        if (showBar && (wasHidden || !toolbar.style.getPropertyValue("--open-media-collapsed-height"))) {
            window.requestAnimationFrame(() => {
                const front = orderedElements[0];
                if (front && !toolbar.hidden) {
                    const height = front.getBoundingClientRect().height;
                    if (height > 0) {
                        toolbar.style.setProperty("--open-media-collapsed-height", `${height}px`);
                    }
                    for (const node of cards.values()) {
                        updateOverflows(node);
                    }
                }
            });
        }
    }
    return { element: toolbar, render };
}
