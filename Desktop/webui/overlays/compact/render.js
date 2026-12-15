// Open Desktop Compact Mode sidebar reveal overlay: DOM renderer.
//
// Wraps the existing sidebar renderer (../../sidebar/render.js) inside the
// floating Compact Mode drawer and backdrop card. Tracks pointer hover with
// Zen's keep-hover delay (compact_mode.md B5, B6) so moving off the drawer
// keeps it open for 150ms before sliding back off-screen.
import { mountSidebar } from "../../sidebar/render.js";
function el(tag, name, attrs = {}) {
    const node = document.createElement(tag);
    node.dataset["open"] = name;
    for (const [k, v] of Object.entries(attrs)) {
        node.setAttribute(k, v);
    }
    return node;
}
export function mountCompactOverlay(host, actions, sidebarEl = document.createElement("aside")) {
    host.dataset["open"] = "compact-overlay";
    const drawer = el("div", "compact-drawer");
    const card = el("div", "compact-card", { role: "complementary", "aria-label": "Compact sidebar" });
    const backdrop = el("div", "compact-backdrop", { "aria-hidden": "true" });
    const toolbarSlot = el("div", "compact-toolbar-slot");
    const sidebarSlot = el("div", "compact-sidebar-slot");
    sidebarSlot.append(sidebarEl);
    card.append(backdrop, toolbarSlot, sidebarSlot);
    drawer.append(card);
    host.append(drawer);
    const renderSidebar = mountSidebar(sidebarEl, actions.sidebar);
    let current = null;
    let leaveTimer = null;
    const cancelLeave = () => {
        if (leaveTimer !== null) {
            window.clearTimeout(leaveTimer);
            leaveTimer = null;
        }
    };
    drawer.addEventListener("pointerenter", () => {
        cancelLeave();
        actions.setHovered(true);
    });
    drawer.addEventListener("pointerleave", () => {
        cancelLeave();
        const delay = current?.keepHoverMs ?? 150;
        leaveTimer = window.setTimeout(() => {
            leaveTimer = null;
            actions.setHovered(false);
        }, delay);
    });
    const render = (model) => {
        current = model;
        host.hidden = !model.enabled;
        drawer.setAttribute("side", model.side);
        drawer.style.setProperty("--open-compact-width", `${model.width}px`);
        drawer.toggleAttribute("collapsed", model.collapsed);
        drawer.toggleAttribute("revealed", model.revealed);
        drawer.toggleAttribute("held", model.held);
        drawer.toggleAttribute("acrylic", model.acrylic);
        drawer.toggleAttribute("no-padding", model.noPadding);
        drawer.toggleAttribute("single-toolbar", model.singleToolbar);
        if (model.holdReasons.length > 0) {
            drawer.setAttribute("hold-reasons", model.holdReasons.join(" "));
        }
        else {
            drawer.removeAttribute("hold-reasons");
        }
        renderSidebar(model.sidebar);
    };
    return { render, toolbarSlot };
}
