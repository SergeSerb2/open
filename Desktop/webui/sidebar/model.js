// Open Desktop sidebar: the data the browser sends to the sidebar WebUI.
//
// One snapshot describes the whole sidebar of one window. The browser sends
// a new snapshot after every change, and render.ts projects it onto the DOM
// (ARCHITECTURE.md §3: privileged WebUI on the tab strip model).
//
// sidebar.ts converts the generated sidebar.mojom types to this renderer
// model. The standalone demo uses the same model without a Mojo runtime.
export {};
