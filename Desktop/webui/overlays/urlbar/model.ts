// Open Desktop floating URL/command bar overlay: data model and actions.
//
// The browser creates this transparent WebUI on demand when the floating URL
// bar opens (new tab Ctrl/Cmd+T or focus Ctrl/Cmd+L) and tears it down on
// dismiss (ARCHITECTURE.md §3). Input outside the solid bar passes through to
// the page.

export type UrlbarSearchModeKind = "actions" | "spaces";

export interface UrlbarSearchMode {
  readonly kind: UrlbarSearchModeKind;
  // Pill label shown before the input ("Actions" or "Spaces").
  readonly label: string;
}

export type UrlbarResultKind =
  | "top-site"
  | "history"
  | "bookmark"
  | "search"
  | "switch-tab"
  | "action"
  | "space"
  | "extension"
  | "folder";

// Own vector glyphs drawn by render.ts when a result has no favicon URL.
export type UrlbarGlyph = "search" | "globe" | "close" | "forward" | "folder" | "sparkle" | "tab";

export interface UrlbarResultBadge {
  readonly text: string;
  // Optional emoji/char prefix or image URL.
  readonly icon: string | null;
  // Space accent color override (CSS color string), or null to inherit.
  readonly accentColor: string | null;
}

export interface UrlbarResult {
  readonly id: string;
  readonly kind: UrlbarResultKind;
  readonly title: string;
  // Secondary URL text shown after the em-dash separator, if any.
  readonly url: string | null;
  // Action cue on the right (e.g. "Switch to Tab"), if any.
  readonly actionLabel: string | null;
  // Favicon URL (chrome://favicon2/… or data URI), or null to use glyph.
  readonly favicon: string | null;
  readonly glyph: UrlbarGlyph | null;
  // Optional tinted Space/extension pill (.urlbarView-prettyName).
  readonly badge: UrlbarResultBadge | null;
  // Optional keyboard shortcut pill (.urlbarView-shortcutContent).
  readonly shortcut: string | null;
  readonly selected: boolean;
}

export interface UrlbarNotificationButton {
  readonly id: string;
  readonly label: string;
}

export interface UrlbarNotification {
  readonly title: string;
  readonly description: string | null;
  readonly buttons: readonly UrlbarNotificationButton[];
}

export interface UrlbarSelection {
  readonly start: number;
  readonly end: number;
}

export interface UrlbarModel {
  readonly open: boolean;
  readonly floating: boolean;
  // Opened via new-tab shortcut (Cmd/Ctrl+T); submitting navigates in a new tab.
  readonly newtab: boolean;
  readonly value: string;
  readonly placeholder: string;
  // Text selection range to apply when the browser populates the input (e.g. Cmd/Ctrl+L).
  readonly selection: UrlbarSelection | null;
  readonly searchMode: UrlbarSearchMode | null;
  readonly results: readonly UrlbarResult[];
  readonly notification: UrlbarNotification | null;
  // Translucent backdrop blur when acrylic URL bar is enabled.
  readonly acrylic: boolean;
}

export interface UrlbarActions {
  setQuery(value: string): void;
  selectResult(index: number): void;
  pickResult(id: string): void;
  submit(value: string): void;
  toggleCommandsMode(): void;
  enterSpacesMode(initialQuery: string): void;
  clearSearchMode(): void;
  dismiss(): void;
  clickNotificationButton(id: string): void;
}
