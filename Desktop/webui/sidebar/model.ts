// Open Desktop sidebar: the data the browser sends to the sidebar WebUI.
//
// One snapshot describes the whole sidebar of one window. The browser sends
// a new snapshot after every change, and render.ts projects it onto the DOM
// (ARCHITECTURE.md §3: privileged WebUI on the tab strip model).
//
// sidebar.ts converts the generated sidebar.mojom types to this renderer
// model. The standalone demo uses the same model without a Mojo runtime.

export interface Tab {
  readonly kind: "tab";
  // mojom Row.id: stable tab id (OpenTabData::Id).
  readonly id: string;
  // mojom Row.name: title, or the URL when the title is empty.
  readonly title: string;
  // mojom Row.active: the window's active tab.
  readonly active: boolean;
  // Favicon as a URL the WebUI can load (chrome://favicon2/…); null shows
  // the blank icon tile.
  readonly favicon: string | null;
  // Discarded or not yet loaded: drawn at half opacity.
  readonly unloaded: boolean;
  // Pinned tab that navigated away from its pinned URL. Shows the reset-pin
  // box, whose hover shows the pinned page's icon and reset action.
  readonly changedUrl: { readonly favicon: string | null; readonly title: string } | null;
  // Part of the multi-selection.
  readonly multiselected: boolean;
  // Playing sound (blocks "Clear" from closing every tab).
  readonly audible: boolean;
  // Audio muted on the tab.
  readonly muted?: boolean;
  readonly splitId?: string | null;
  // Live Folder managed item sublabel (zen-show-sublabel).
  readonly sublabel?: string | null;
  // An outside agent uses this tab.
  readonly agent?: boolean;
  // It opened behind the person's page, and nobody has looked at it.
  readonly unread?: boolean;
  // The top Peek of this tab: a badge with the favicon of its page.
  readonly peek?: { readonly favicon: string | null; readonly title: string } | null;
}

export interface LiveFolderState {
  readonly type: string;
  readonly url: string;
  readonly icon: string | null;
  readonly error: string | null;
  readonly loading: boolean;
  readonly lastFetchedMs: number;
  readonly intervalMs: number;
  readonly maxItems: number;
  readonly timeRangeMs: number;
}

export interface Folder {
  readonly kind: "folder";
  readonly id: string;
  readonly name: string;
  readonly collapsed: boolean;
  readonly revealed: readonly string[];
  // Tabs and nested folders, in order.
  readonly items: readonly Item[];
  // Present for Live Folders (RSS / GitHub feeds).
  readonly liveFolder?: LiveFolderState | null;
}

export type Item = Tab | Folder;

export interface Space {
  readonly locked?: boolean;
  readonly id: string;
  readonly name: string;
  // An emoji or a single character; null shows the first letter of the name.
  readonly icon: string | null;
  // An outside agent works in this Space. Paused: the person took over a tab.
  readonly agent?: { readonly name: string; readonly paused: boolean } | null;
}

export interface MediaCard {
  readonly tabId: string;
  readonly title: string;
  readonly artist: string;
  readonly favicon: string | null;
  readonly playing: boolean;
  readonly muted: boolean;
  readonly visible: boolean;
  readonly sharing: boolean;
  readonly canPip: boolean;
  readonly inPip: boolean;
  readonly canPlayPause: boolean;
  readonly canPrev: boolean;
  readonly canNext: boolean;
  readonly canSeek: boolean;
  readonly hasPosition: boolean;
  readonly position: number;
  readonly duration: number;
  readonly playbackRate: number;
  readonly hasMic: boolean;
  readonly hasCamera: boolean;
  readonly canMuteMic: boolean;
  readonly canMuteCamera: boolean;
  readonly micMuted: boolean;
  readonly cameraMuted: boolean;
}

export interface MediaBarState {
  readonly barVisible: boolean;
  readonly cards: readonly MediaCard[];
}

export interface DownloadProgress {
  readonly ring: "none" | "running" | "paused";
  readonly badge: "none" | "done" | "warning";
  // 0..1 when total bytes are known; negative when any active download has
  // unknown size.
  readonly progress: number;
  readonly activeCount: number;
  // Estimated seconds left across active downloads; negative when unknown.
  readonly remainingSeconds: number;
  readonly filename: string;
  readonly needsAnswer: boolean;
  readonly completeSeq: number;
  readonly justCompleted: boolean;
  readonly eventSeq: number;
  readonly eventKind: "none" | "started" | "finished" | "failed" | "needs-answer";
  readonly eventFilename: string;
}

export type Stops = readonly [string, string, string];

// Three vertical window-fill stops (top, middle, bottom) per color scheme, as
// CSS colors, plus primary accent and weave opacity (0..1). The browser
// resolves them, so the sidebar and the window frame paint the same values.
export interface SpaceTheme {
  readonly light: Stops;
  readonly dark: Stops;
  readonly accentLight: string;
  readonly accentDark: string;
  readonly texture: number;
}

// The list of one Space for the pager.
export interface SpacePage {
  readonly id: string;
  // null: the default theme.
  readonly theme: SpaceTheme | null;
  // Spaces with the same key show the same Essentials.
  readonly essentials: string;
  // The tab a switch to this Space selects; its row looks selected already.
  readonly resumeTab: string | null;
  // Unused for the active Space: SidebarModel has its rows.
  readonly pinned: readonly Item[];
  readonly tabs: readonly Tab[];
}

export interface SidebarModel {
  // Counts the models of this sidebar.
  readonly serial: number;
  // Essentials of the active Space's profile container, in grid order.
  readonly essentials: readonly Tab[];
  // Every Space of the window, in switcher order.
  readonly spaces: readonly Space[];
  readonly activeSpaceId: string;
  readonly authPending?: boolean;
  readonly authError?: boolean;
  // The active Space's pinned items (tabs and folders) and normal tabs, in
  // order. Folders hold pinned tabs only.
  readonly pinned: readonly Item[];
  readonly tabs: readonly Tab[];
  // Media and WebRTC sharing control cards at the bottom of the sidebar.
  readonly media?: MediaBarState;
  // One entry per Space. An entry that did not change is the same object as
  // in the last model, so its page is left alone.
  readonly pages?: readonly SpacePage[];
  // The Essentials of the keys that the active Space does not show.
  readonly otherEssentials?: ReadonlyMap<string, readonly Tab[]>;
  // The URL field makes a new tab: New Tab shows the selection.
  readonly urlbarNewtab?: boolean;
  readonly showNewTab?: boolean;
  readonly newTabTop?: boolean;
  // The lists are not complete yet.
  readonly loading?: boolean;
  // Why the sidebar is not saved or cannot change, or empty.
  readonly notice?: string;
  // Quiet one-time offer for a visited integration service, or empty.
  readonly integrationOffer?: string;
  readonly update?: "ready" | "overdue";
  readonly downloads?: DownloadProgress | null;
}

// mojom MoveTarget: a place in the sidebar. Without a neighbor the browser
// selects the default position.
export interface MoveTarget {
  readonly section: "essential" | "pinned" | "normal";
  // null for Essentials, which belong to no Space.
  readonly space: string | null;
  readonly folder: string | null;
  readonly neighbor: string | null;
  readonly before: boolean;
}

// Why the browser refuses, or null. Every move sends a model, also when nothing
// changed: `shown` is the serial of the first one that has the result.
export interface MoveAnswer {
  readonly error: string | null;
  readonly shown: number;
}

// mojom DragOffer: the tab drag that the browser runs, for a sidebar that the
// pointer entered.
export interface DragOffer {
  readonly ids: readonly string[];
  readonly folder: boolean;
  readonly split: boolean;
}

// The dragged row on screen, for the picture that the browser draws.
export interface DragPicture {
  // The pointer in the page, and its offset in the row.
  readonly x: number;
  readonly y: number;
  readonly grabX: number;
  readonly grabY: number;
  readonly width: number;
  readonly height: number;
}

// User actions the sidebar sends back to the browser. The browser validates
// every id against the window (sidebar_ui.cc Find()).
export interface SidebarActions {
  activate(tabId: string, toggleSplit?: boolean, toggleSelection?: boolean): void; // mojom Sidebar.Activate
  selectRange(ids: string[], additive: boolean): void; // mojom Sidebar.SelectRange
  close(tabId: string): void; // mojom Sidebar.Close
  // mojom Sidebar.MoveItems: any set of tabs, or one folder.
  moveItems(ids: readonly string[], target: MoveTarget): Promise<MoveAnswer>;
  // mojom Sidebar.OpenDropped: links, text or files from outside. The browser
  // reads them from its own copy of the drop.
  openDropped(target: MoveTarget, data: DataTransfer): Promise<MoveAnswer>;
  // mojom Sidebar.DragOut: the pointer left the sidebar, and the browser takes
  // the drag over. Resolves at its end: the items stay, they moved, or they
  // fell on this page. The event of that drop can still be on its way.
  dragOut?(ids: readonly string[], picture: DragPicture): Promise<"back" | "moved" | "dropped">;
  // mojom Sidebar.GetDrag: null when this window cannot take the drag.
  dragOffer?(): Promise<DragOffer | null>;
  newTab(): void;
  closeUnpinned(): void;
  resetPinnedTab(tabId: string, duplicate: boolean): void;
  unloadTab(tabId: string): void; // pinned tab reset button
  toggleFolder(folderId: string): void;
  unloadFolder(folderId: string): void;
  switchSpace(spaceId: string): void;
  // mojom Sidebar.SettleSpace: a swipe came to rest on this Space.
  settleSpace?(spaceId: string): Promise<void>;
  // mojom Sidebar.BlendSpaces: the window frame follows the colors.
  blendSpaces?(from: string, to: string, progress: number): void;
  requestSpaceUnlock?(): void;
  // mojom Sidebar.StopAgent and ContinueAgent.
  stopAgent?(spaceId: string): void;
  continueAgent?(spaceId: string): void;
  openSpaceMenu(spaceId: string): void;
  openLibrary(target?: "downloads" | "warning"): void;
  restartToUpdate?(): void;
  createNew(): void;
  toggleMute?(tabId: string): void;
  mediaAction?(tabId: string, action: string): void;
  mediaSeek?(tabId: string, positionSeconds: number): void;
  retryLiveFolder?(folderId: string): void;
  respondIntegrationOffer?(service: string, accept: boolean): void;
}
