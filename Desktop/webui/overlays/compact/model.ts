// Open Desktop Compact Mode sidebar reveal overlay: data model and actions.
//
// In Compact Mode the sidebar is hidden off-screen and revealed over the page
// as an on-demand transparent WebUI overlay (ARCHITECTURE.md §3, P0-21).
// Reuses SidebarModel and SidebarActions from ../../sidebar/model.ts.

import type { SidebarActions, SidebarModel } from "../../sidebar/model.js";

export type CompactSide = "left" | "right";

export type CompactHoldReason =
  | "hover"
  | "user-show"
  | "popup"
  | "flash"
  | "renaming"
  | "dragging"
  | "empty-tab";

export interface CompactOverlayModel {
  readonly enabled: boolean;
  readonly side: CompactSide;
  // Preserved pre-compact sidebar width in CSS px (compact_mode.md B11, P0-21).
  readonly width: number;
  // Collapsed icon-only sidebar uses 62px width in Compact Mode.
  readonly collapsed: boolean;
  // True when the floating drawer should be slid into view over the page.
  readonly revealed: boolean;
  // True when pinned open by shortcut (Ctrl+Alt+S / Cmd+Option+S, zen-user-show).
  readonly held: boolean;
  readonly holdReasons: readonly CompactHoldReason[];
  // Translucent acrylic backdrop (zen.theme.acrylic-sidebar, off in release).
  readonly acrylic: boolean;
  // Window no-padding mode adjusts float distance to 10px and inner radius.
  readonly noPadding: boolean;
  // Reserve the top toolbar slot only when the toolbar lives inside the sidebar.
  readonly singleToolbar: boolean;
  // Delay before hiding after pointer leaves the drawer (default 150ms).
  readonly keepHoverMs: number;
  readonly sidebar: SidebarModel;
}

export interface CompactOverlayActions {
  readonly sidebar: SidebarActions;
  setHovered(hovered: boolean): void;
  toggleHeld(): void;
  dismiss(): void;
}
