// Open Desktop floating URL/command bar overlay: DOM renderer and input wiring.
//
// mountUrlbar() builds the floating URL bar once and returns render(model).
// Result rows are reused by id. Dynamic vertical centering and max-width follow
// ZenUIManager.mjs:380-392 (min(innerWidth / 1.5, 750)px, top = innerHeight/2 -
// max(333, height)/2).

import type { UrlbarActions, UrlbarGlyph, UrlbarModel, UrlbarResult } from "./model.js";

const kSvgNs = "http://www.w3.org/2000/svg";
const kFloatingMinHeight = 333;
const kFloatingMaxWidth = 750;
const kSearchModeAnimMs = 1000;

// Own 16x16 SVG paths (hard rule 1: no reference icons).
const kGlyphPaths: Record<UrlbarGlyph | "info", readonly string[]> = {
  search: ["M7.25 12.25a5 5 0 1 0 0-10 5 5 0 0 0 0 10Z", "M11 11l3 3"],
  globe: [
    "M8 14a6 6 0 1 0 0-12 6 6 0 0 0 0 12Z",
    "M2.25 8h11.5",
    "M8 2a9 9 0 0 1 2.4 6A9 9 0 0 1 8 14a9 9 0 0 1-2.4-6A9 9 0 0 1 8 2Z",
  ],
  close: ["M4 4l8 8", "M12 4l-8 8"],
  forward: ["M3 8h10", "M9 4l4 4-4 4"],
  folder: ["M2.25 4.5a1.5 1.5 0 0 1 1.5-1.5h2.6l1.4 1.5h4.5a1.5 1.5 0 0 1 1.5 1.5v5.5a1.5 1.5 0 0 1-1.5 1.5h-8.5a1.5 1.5 0 0 1-1.5-1.5Z"],
  sparkle: ["M8 2.25 9.4 6.6 13.75 8 9.4 9.4 8 13.75 6.6 9.4 2.25 8 6.6 6.6Z"],
  tab: ["M2.5 4.5a1.5 1.5 0 0 1 1.5-1.5h8a1.5 1.5 0 0 1 1.5 1.5v7a1.5 1.5 0 0 1-1.5 1.5H4a1.5 1.5 0 0 1-1.5-1.5Z", "M2.5 6.5h11"],
  info: ["M8 14a6 6 0 1 0 0-12 6 6 0 0 0 0 12Z", "M8 7.5v3.25", "M8 5.25h.01"],
};

function el<K extends keyof HTMLElementTagNameMap>(
  tag: K,
  name: string,
  attrs: Record<string, string> = {},
): HTMLElementTagNameMap[K] {
  const node = document.createElement(tag);
  node.dataset["open"] = name;
  for (const [k, v] of Object.entries(attrs)) {
    node.setAttribute(k, v);
  }
  return node;
}

function glyphSvg(kind: UrlbarGlyph | "info"): SVGSVGElement {
  const svg = document.createElementNS(kSvgNs, "svg");
  svg.setAttribute("viewBox", "0 0 16 16");
  svg.setAttribute("aria-hidden", "true");
  for (const d of kGlyphPaths[kind]) {
    const path = document.createElementNS(kSvgNs, "path");
    path.setAttribute("d", d);
    svg.append(path);
  }
  return svg;
}

function place(parent: Element, nodes: readonly Element[]): void {
  let next = parent.firstElementChild;
  for (const node of nodes) {
    if (node === next) {
      next = next.nextElementSibling;
    } else {
      parent.insertBefore(node, next);
    }
  }
  while (next) {
    const stale = next;
    next = next.nextElementSibling;
    stale.remove();
  }
}

interface RowRefs {
  readonly row: HTMLElement;
  readonly favicon: HTMLElement;
  readonly title: HTMLElement;
  readonly badge: HTMLElement;
  readonly separator: HTMLElement;
  readonly url: HTMLElement;
  readonly action: HTMLElement;
  readonly shortcut: HTMLElement;
}

function createRow(id: string): RowRefs {
  const row = el("div", "urlbar-row", { role: "option", "data-id": id });
  const inner = el("div", "urlbar-row-inner");
  const favicon = el("span", "urlbar-favicon", { "aria-hidden": "true" });
  const title = el("span", "urlbar-title");
  const badge = el("span", "urlbar-badge");
  badge.hidden = true;
  const separator = el("span", "urlbar-title-separator", { "aria-hidden": "true" });
  separator.textContent = "—";
  separator.hidden = true;
  const url = el("span", "urlbar-url");
  url.hidden = true;
  const action = el("span", "urlbar-action");
  action.hidden = true;
  const shortcut = el("span", "urlbar-shortcut");
  shortcut.hidden = true;
  inner.append(favicon, title, badge, separator, url, action, shortcut);
  row.append(inner);
  return { row, favicon, title, badge, separator, url, action, shortcut };
}

function updateRow(refs: RowRefs, item: UrlbarResult, index: number): void {
  refs.row.dataset["index"] = String(index);
  refs.row.setAttribute("kind", item.kind);
  refs.row.toggleAttribute("selected", item.selected);
  refs.row.setAttribute("aria-selected", String(item.selected));

  // Favicon or built-in SVG glyph.
  refs.favicon.replaceChildren();
  if (item.favicon !== null) {
    const img = document.createElement("img");
    img.src = item.favicon;
    img.alt = "";
    refs.favicon.append(img);
  } else {
    const g: UrlbarGlyph = item.glyph ?? (item.kind === "search" ? "search" : "globe");
    refs.favicon.append(glyphSvg(g));
  }

  // Dynamic action/space rows render bold titles (ZenUBActionsProvider.sys.mjs:514).
  if (item.kind === "action" || item.kind === "space" || item.kind === "extension") {
    const strong = document.createElement("strong");
    strong.textContent = item.title;
    refs.title.replaceChildren(strong);
  } else {
    refs.title.textContent = item.title;
  }

  // Optional Space/extension badge (.urlbarView-prettyName).
  if (item.badge !== null) {
    refs.badge.hidden = false;
    refs.badge.replaceChildren();
    if (item.badge.accentColor !== null) {
      refs.badge.style.setProperty("--open-badge-accent", item.badge.accentColor);
    } else {
      refs.badge.style.removeProperty("--open-badge-accent");
    }
    const isImage =
      item.badge.icon !== null &&
      (item.badge.icon.endsWith(".svg") ||
        item.badge.icon.endsWith(".png") ||
        item.badge.icon.startsWith("data:"));
    if (isImage && item.badge.icon !== null) {
      const img = document.createElement("img");
      img.src = item.badge.icon;
      img.alt = "";
      refs.badge.append(img);
      const span = document.createElement("span");
      span.textContent = item.badge.text;
      refs.badge.append(span);
    } else {
      const span = document.createElement("span");
      span.textContent = item.badge.icon ? `${item.badge.icon}  ${item.badge.text}` : item.badge.text;
      refs.badge.append(span);
    }
  } else {
    refs.badge.hidden = true;
    refs.badge.replaceChildren();
  }

  // Optional URL + em-dash separator.
  const hasUrl = item.url !== null && item.url.length > 0;
  refs.separator.hidden = !hasUrl;
  refs.url.hidden = !hasUrl;
  refs.url.textContent = item.url ?? "";

  // Optional switch-to-tab / action cue on the right.
  if (item.actionLabel !== null) {
    refs.action.hidden = false;
    refs.action.replaceChildren(document.createTextNode(item.actionLabel), glyphSvg("forward"));
  } else {
    refs.action.hidden = true;
    refs.action.replaceChildren();
  }

  // Optional shortcut pill.
  if (item.shortcut !== null && item.shortcut.length > 0) {
    refs.shortcut.hidden = false;
    refs.shortcut.textContent = item.shortcut;
  } else {
    refs.shortcut.hidden = true;
    refs.shortcut.textContent = "";
  }
}

interface ViewsActions extends Pick<UrlbarActions, "pickResult" | "clearSearchMode" | "dismiss" | "clickNotificationButton"> {
  selectResult(id: string): void;
  focusField(start: number, end: number): void;
}

export function mountUrlbar(host: HTMLElement, actions: UrlbarActions | ViewsActions): (model: UrlbarModel) => void {
  host.dataset["open"] = "urlbar-overlay";

  const bar = el("section", "urlbar", {
    role: "combobox",
    "aria-expanded": "true",
    "aria-haspopup": "listbox",
  });
  const background = el("div", "urlbar-background", { "aria-hidden": "true" });

  const inputContainer = el("div", "urlbar-input-container");
  const icon = el("span", "urlbar-icon", { "aria-hidden": "true" });
  icon.append(glyphSvg("search"));
  const modePill = el("span", "urlbar-search-mode");
  modePill.hidden = true;
  const input = el("input", "urlbar-input", {
    type: "text",
    autocomplete: "off",
    spellcheck: "false",
    "aria-autocomplete": "list",
  });
  inputContainer.append(icon, modePill, input);

  const view = el("div", "urlbar-view");
  const resultsList = el("div", "urlbar-results", { role: "listbox" });
  view.append(resultsList);

  const notification = el("div", "urlbar-notification");
  notification.hidden = true;
  const notifIcon = el("span", "urlbar-notification-icon", { "aria-hidden": "true" });
  notifIcon.append(glyphSvg("info"));
  const notifText = el("div", "urlbar-notification-text");
  const notifTitle = el("p", "urlbar-notification-title");
  const notifDesc = el("p", "urlbar-notification-description");
  notifText.append(notifTitle, notifDesc);
  const notifButtons = el("div", "urlbar-notification-buttons");
  notification.append(notifIcon, notifText, notifButtons);

  bar.append(background, inputContainer, view, notification);
  host.append(bar);

  const rowCache = new Map<string, RowRefs>();
  let current: UrlbarModel | null = null;
  let lastSearchModeKey: string | null = null;
  let searchModeTimer: number | null = null;

  // Dynamic floating geometry (ZenUIManager.mjs:381-392).
  const positionBar = (): void => {
    const height = Math.max(kFloatingMinHeight, bar.getBoundingClientRect().height);
    bar.style.setProperty("--open-urlbar-top", `${window.innerHeight / 2 - height / 2}px`);
    bar.style.setProperty("--open-urlbar-width", `${Math.min(window.innerWidth / 1.5, kFloatingMaxWidth)}px`);
  };
  window.addEventListener("resize", positionBar);
  new ResizeObserver(positionBar).observe(bar);

  if ("focusField" in actions) {
    input.readOnly = true;
    input.tabIndex = -1;
    // Mouse capture can end outside the input, including over popup chrome.
    document.addEventListener("mouseup", () =>
      actions.focusField(input.selectionStart!, input.selectionEnd!));
    modePill.addEventListener("click", () => actions.clearSearchMode());
    resultsList.addEventListener("mousemove", event => {
      const row = (event.target as Element).closest<HTMLElement>('[data-open="urlbar-row"]');
      if (row?.dataset["id"] && !row.hasAttribute("selected")) {
        actions.selectResult(row.dataset["id"]);
      }
    });
  }

  input.addEventListener("input", () => {
    if (!("setQuery" in actions)) return;
    const val = input.value;
    // Backtick + space enters Spaces search mode (urlbar.md B17, P0-23).
    if (current !== null && current.searchMode === null && val.startsWith("` ")) {
      actions.enterSpacesMode(val.slice(2));
      return;
    }
    actions.setQuery(val);
  });

  input.addEventListener("keydown", event => {
    if (!("submit" in actions) || current === null) {
      return;
    }
    const count = current.results.length;
    const selectedIndex = current.results.findIndex(r => r.selected);

    if (event.key === "Escape") {
      event.preventDefault();
      actions.dismiss();
      return;
    }
    if (event.key === "Tab" && !event.ctrlKey && !event.altKey && !event.shiftKey && !event.metaKey && input.value === "") {
      // Unmodified Tab on empty input toggles Commands search mode (urlbar.md B16, P0-22).
      event.preventDefault();
      actions.toggleCommandsMode();
      return;
    }
    if (event.key === "Backspace" && input.value === "" && current.searchMode !== null) {
      event.preventDefault();
      actions.clearSearchMode();
      return;
    }
    if (event.key === "ArrowDown" || (event.ctrlKey && !event.altKey && !event.metaKey && event.key.toLowerCase() === "n")) {
      if (count > 0) {
        event.preventDefault();
        actions.selectResult((selectedIndex + 1) % count);
      }
      return;
    }
    if (event.key === "ArrowUp" || (event.ctrlKey && !event.altKey && !event.metaKey && event.key.toLowerCase() === "p")) {
      if (count > 0) {
        event.preventDefault();
        actions.selectResult(selectedIndex <= 0 ? count - 1 : selectedIndex - 1);
      }
      return;
    }
    if (event.key === "Enter") {
      event.preventDefault();
      const picked = selectedIndex >= 0 ? current.results[selectedIndex] : undefined;
      if (picked) {
        actions.pickResult(picked.id);
      } else {
        actions.submit(input.value);
      }
    }
  });

  resultsList.addEventListener("click", event => {
    const row = (event.target as Element).closest<HTMLElement>('[data-open="urlbar-row"]');
    if (row && row.dataset["id"]) {
      actions.pickResult(row.dataset["id"]);
    }
  });

  notifButtons.addEventListener("click", event => {
    const btn = (event.target as Element).closest<HTMLButtonElement>("button[data-id]");
    if (btn && btn.dataset["id"]) {
      actions.clickNotificationButton(btn.dataset["id"]);
    }
  });

  return function render(model: UrlbarModel): void {
    const wasOpen = current?.open ?? false;
    const lastNotification = current?.notification;
    current = model;

    bar.hidden = !model.open;
    bar.toggleAttribute("open", model.open);
    bar.toggleAttribute("floating", model.floating);
    bar.toggleAttribute("newtab", model.newtab);
    bar.toggleAttribute("acrylic", model.acrylic);
    bar.toggleAttribute("no-results", model.results.length === 0);
    bar.toggleAttribute("has-notification", model.notification !== null);
    bar.setAttribute("aria-expanded", String(model.open));

    // Search mode pill and glow/pulse animation on mode transitions.
    const nextModeKey = model.searchMode ? `${model.searchMode.kind}:${model.searchMode.label}` : null;
    if (model.searchMode !== null) {
      modePill.hidden = false;
      modePill.textContent = model.searchMode.label;
      modePill.setAttribute("mode", model.searchMode.kind);
    } else {
      modePill.hidden = true;
      modePill.textContent = "";
      modePill.removeAttribute("mode");
    }

    if (wasOpen && nextModeKey !== lastSearchModeKey && nextModeKey !== null) {
      if (searchModeTimer !== null) {
        window.clearTimeout(searchModeTimer);
      }
      bar.removeAttribute("animate-searchmode");
      void bar.offsetWidth;
      bar.setAttribute("animate-searchmode", "");
      searchModeTimer = window.setTimeout(() => {
        bar.removeAttribute("animate-searchmode");
        searchModeTimer = null;
      }, kSearchModeAnimMs);
    }
    lastSearchModeKey = nextModeKey;

    input.placeholder = model.placeholder;
    if (input.value !== model.value) {
      input.value = model.value;
    }
    if (!input.readOnly && model.open && document.activeElement !== input) {
      input.focus({ preventScroll: true });
    }
    if (model.open && model.selection !== null) {
      input.setSelectionRange(model.selection.start, model.selection.end);
    }

    // Results list (hidden when empty: zen-omnibox.css:714).
    view.hidden = model.results.length === 0;
    const liveIds = new Set<string>();
    const rowElements: HTMLElement[] = [];
    model.results.forEach((item, index) => {
      let refs = rowCache.get(item.id);
      if (!refs) {
        refs = createRow(item.id);
        rowCache.set(item.id, refs);
      }
      liveIds.add(item.id);
      updateRow(refs, item, index);
      rowElements.push(refs.row);
    });
    place(resultsList, rowElements);
    for (const id of rowCache.keys()) {
      if (!liveIds.has(id)) {
        rowCache.delete(id);
      }
    }

    // Scroll selected row into view smoothly (UrlbarView-mjs.patch:30).
    const selectedEl = resultsList.querySelector<HTMLElement>('[data-open="urlbar-row"][selected]');
    if (selectedEl && wasOpen) {
      selectedEl.scrollIntoView({ behavior: "smooth", block: "nearest" });
    }

    // Optional bottom notification strip.
    if (model.notification && (notification.hidden ||
        model.notification.buttons[0]?.id !== lastNotification?.buttons[0]?.id ||
        model.notification.title !== lastNotification?.title ||
        model.notification.description !== lastNotification?.description)) {
      notification.hidden = false;
      notifTitle.textContent = model.notification.title;
      notifDesc.textContent = model.notification.description ?? "";
      const btns = model.notification.buttons.map(b => {
        const btn = document.createElement("button");
        btn.type = "button";
        btn.dataset["id"] = b.id;
        btn.textContent = b.label;
        return btn;
      });
      notifButtons.replaceChildren(...btns);
      requestAnimationFrame(() => {
        if (current?.notification) notification.setAttribute("shown", "");
      });
    } else if (!model.notification && lastNotification) {
      notification.removeAttribute("shown");
      void Promise.allSettled(notification.getAnimations().map(a => a.finished)).then(() => {
        if (!current?.notification) notification.hidden = true;
      });
    }

    positionBar();
  };
}
