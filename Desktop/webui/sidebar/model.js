// Open Desktop sidebar: the data the browser sends to the sidebar WebUI.
//
// One snapshot describes the whole sidebar of one window. The browser sends
// a new snapshot after every change, and render.ts projects it onto the DOM
// (ARCHITECTURE.md §3: privileged WebUI on the tab strip model).
//
// Fields marked "mojom" exist in Desktop/src/open/sidebar.mojom today:
// Row { id, name, active }. Every other field must be added to the mojom
// (see README.md, "Mojom fields to add").
export {};
