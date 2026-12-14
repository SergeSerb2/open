// Open Desktop toast notification overlay: data model and actions.
//
// Transparent on-demand WebUI overlay positioned at the top corner opposite
// the sidebar (ARCHITECTURE.md §3, ui.md B6, P0-25). Input outside a toast
// passes through to the page.

export type ToastSegment =
  | { readonly kind: "text"; readonly text: string }
  | { readonly kind: "shortcut"; readonly keys: string };

export type ToastButtonIcon = "open-tab" | "share" | "undo";

export interface ToastButton {
  readonly id: string;
  readonly label: string;
  readonly icon: ToastButtonIcon;
}

export type ToastPhase = "entering" | "visible" | "reusing" | "exiting";

export interface ToastItem {
  // Stable message ID: re-showing the same id reuses and pulses the toast.
  readonly id: string;
  readonly segments: readonly ToastSegment[];
  readonly description: string | null;
  readonly button: ToastButton | null;
  // Auto-hide delay in milliseconds (default 2000ms; 3000ms for copy/shortcut).
  readonly timeoutMs: number;
  // Monotonic counter incremented when the same toast id is re-shown.
  readonly revision: number;
  readonly phase: ToastPhase;
}

export interface ToastModel {
  // "right" when the sidebar is on the left; "left" when sidebar is on right.
  readonly side: "right" | "left";
  readonly toasts: readonly ToastItem[];
}

export interface ToastActions {
  clickButton?(toastId: string, buttonId: string): void;
  setHovered(toastId: string, hovered: boolean): void;
  dismissComplete(toastId: string, revision: number): void;
}
