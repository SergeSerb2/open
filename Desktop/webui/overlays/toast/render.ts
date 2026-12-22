// Open Desktop toast notification overlay: DOM renderer.
//
// mountToasts() builds the corner container once and returns render(model).
// Existing toast nodes are reused by id so re-triggering the same message
// pulses in place (ui.md B6, ZenToasts.mjs:48-69).

import type { ToastActions, ToastButtonIcon, ToastItem, ToastModel } from "./model.js";

const kSvgNs = "http://www.w3.org/2000/svg";

// Own 16x16 SVG icons for toast action buttons (hard rule 1: no Nucleo icons).
const kButtonIcons: Record<ToastButtonIcon, readonly string[]> = {
  "open-tab": [
    "M2.5 3.5a1.5 1.5 0 0 1 1.5-1.5h8a1.5 1.5 0 0 1 1.5 1.5v9a1.5 1.5 0 0 1-1.5 1.5H4a1.5 1.5 0 0 1-1.5-1.5Z",
    "M2.5 6h11",
    "M6.5 9.5h3",
  ],
  share: ["M8 2.5v7.5", "M5 5.5 8 2.5l3 3", "M3.5 9.5v3a1.5 1.5 0 0 0 1.5 1.5h6a1.5 1.5 0 0 0 1.5-1.5v-3"],
  undo: ["M4 6.5h6a3.5 3.5 0 1 1 0 7H6.5", "M6.5 4 4 6.5 6.5 9"],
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

function buttonGlyph(icon: ToastButtonIcon): SVGSVGElement {
  const svg = document.createElementNS(kSvgNs, "svg");
  svg.setAttribute("viewBox", "0 0 16 16");
  svg.setAttribute("aria-hidden", "true");
  for (const d of kButtonIcons[icon]) {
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

interface ToastRefs {
  readonly root: HTMLElement;
  readonly label: HTMLElement;
  readonly description: HTMLElement;
  button: HTMLButtonElement | null;
  revision: number;
}

function createToast(id: string): ToastRefs {
  const root = el("div", "toast", { role: "status", "aria-live": "polite", "data-id": id });
  const body = el("div", "toast-body");
  const label = el("span", "toast-label");
  const description = el("span", "toast-description");
  body.append(label, description);
  root.append(body);
  return { root, label, description, button: null, revision: -1 };
}

function updateToast(refs: ToastRefs, item: ToastItem): void {
  // Restart reuse animation if the browser bumped revision on an existing toast.
  if (item.phase === "reusing" && refs.revision !== item.revision) {
    refs.root.removeAttribute("phase");
    void refs.root.offsetWidth;
  }
  refs.revision = item.revision;
  refs.root.setAttribute("phase", item.phase);

  // Render label text and inline shortcut badges.
  const nodes: Node[] = [];
  for (const seg of item.segments) {
    if (seg.kind === "text") {
      nodes.push(document.createTextNode(seg.text));
    } else {
      const span = el("span", "toast-shortcut");
      span.textContent = seg.keys;
      nodes.push(span);
    }
  }
  refs.label.replaceChildren(...nodes);
  refs.description.textContent = item.description ?? "";

  if (item.button !== null) {
    if (!refs.button) {
      refs.button = el("button", "toast-button", { type: "button" });
      refs.root.append(refs.button);
    }
    refs.button.dataset["buttonId"] = item.button.id;
    refs.button.setAttribute("aria-label", item.button.label);
    refs.button.replaceChildren(buttonGlyph(item.button.icon));
    if (item.button.icon === "undo") {
      refs.button.append(item.button.label);
    }
    refs.root.setAttribute("has-button", "");
  } else if (refs.button) {
    refs.button.remove();
    refs.button = null;
    refs.root.removeAttribute("has-button");
  }
}

export function mountToasts(host: HTMLElement, actions: ToastActions): (model: ToastModel) => void {
  host.dataset["open"] = "toast-overlay";

  const container = el("div", "toast-container");
  host.append(container);

  const cache = new Map<string, ToastRefs>();

  container.addEventListener("pointerenter", event => {
    const toast = (event.target as Element).closest<HTMLElement>('[data-open="toast"]');
    if (event.target === toast && toast?.dataset["id"]) {
      actions.setHovered(toast.dataset["id"], true);
    }
  }, true);

  container.addEventListener("pointerleave", event => {
    const toast = (event.target as Element).closest<HTMLElement>('[data-open="toast"]');
    if (event.target === toast && toast?.dataset["id"]) {
      actions.setHovered(toast.dataset["id"], false);
    }
  }, true);

  container.addEventListener("click", event => {
    const button = (event.target as Element).closest<HTMLButtonElement>('[data-open="toast-button"]');
    const toast = button?.closest<HTMLElement>('[data-open="toast"]');
    if (button?.dataset["buttonId"] && toast?.dataset["id"]) {
      actions.clickButton?.(toast.dataset["id"], button.dataset["buttonId"]);
    }
  });

  container.addEventListener("animationend", event => {
    if (event.animationName === "open-toast-exit") {
      const toast = (event.target as Element).closest<HTMLElement>('[data-open="toast"]');
      if (toast?.dataset["id"]) {
        const refs = cache.get(toast.dataset["id"]);
        if (refs?.root === toast) {
          actions.dismissComplete(toast.dataset["id"], refs.revision);
        }
      }
    }
  });

  return function render(model: ToastModel): void {
    container.setAttribute("side", model.side);

    const liveIds = new Set<string>();
    const elements: HTMLElement[] = [];
    for (const item of model.toasts) {
      let refs = cache.get(item.id);
      if (!refs) {
        refs = createToast(item.id);
        cache.set(item.id, refs);
      }
      liveIds.add(item.id);
      updateToast(refs, item);
      elements.push(refs.root);
    }
    place(container, elements);
    for (const id of cache.keys()) {
      if (!liveIds.has(id)) {
        cache.delete(id);
      }
    }
  };
}
