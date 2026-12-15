// Generated-binding types matching Desktop/src/open/overlays.mojom for standalone
// tsrs typechecking. Real Chromium builds check against gen/open/overlays.mojom-webui.ts.

export interface SolidRect {
  x: number;
  y: number;
  width: number;
  height: number;
}

export enum ResultKind {
  kHistory = 0,
  kBookmark = 1,
  kSearch = 2,
  kSwitchTab = 3,
  kAction = 4,
  kSpace = 5,
  kTopSite = 6,
  kExtension = 7,
  kFolder = 8,
}

export enum SearchMode {
  kNone = 0,
  kCommands = 1,
  kSpaces = 2,
}

export interface UrlbarResult {
  id: string;
  kind: ResultKind;
  title: string;
  url: string | null;
  tabId: string | null;
  shortcut: string | null;
  badge: string | null;
  icon: string | null;
  favicon: string | null;
  selected: boolean;
}

export interface UrlbarModel {
  notification: {revision: number; title: string; description: string; buttons: string[]} | null;
  anchor: SolidRect | null;
  singleToolbar: boolean;
  acrylic: boolean;
  showSpaces: boolean;
  newtab: boolean;
  value: string;
  start: number;
  end: number;
  mode: SearchMode;
  results: UrlbarResult[];
}

export interface UrlbarPageRemote {}

export class UrlbarPageCallbackRouter {
  $: { bindNewPipeAndPassRemote(): UrlbarPageRemote };
  update: { addListener(cb: (model: UrlbarModel) => void): number };
}

export interface UrlbarHandlerRemote {
  observe(page: UrlbarPageRemote): void;
  pickResult(id: string): void;
  selectResult(id: string): void;
  focusField(start: number, end: number): void;
  clearSearchMode(): void;
  searchSpaces(): void;
  clickNotification(revision: number, index: number): void;
  dismiss(): void;
  setSolidRects(rects: SolidRect[]): void;
}

export class UrlbarHandler {
  static getRemote(): UrlbarHandlerRemote;
}

export enum Hold {
  kHover = 0,
  kUserShow = 1,
  kPopup = 2,
  kFlash = 3,
  kRenaming = 4,
  kDragging = 5,
  kEmptyTab = 6,
}

export interface CompactOverlayModel {
  width: number;
  collapsed: boolean;
  right: boolean;
  singleToolbar: boolean;
  holds: Hold[];
}

export interface CompactOverlayPageRemote {}

export class CompactOverlayPageCallbackRouter {
  $: { bindNewPipeAndPassRemote(): CompactOverlayPageRemote };
  update: { addListener(cb: (model: CompactOverlayModel) => void): number };
}

export interface CompactOverlayHandlerRemote {
  observe(page: CompactOverlayPageRemote): void;
  setHovered(hovered: boolean): void;
  setHold(reason: Hold, enabled: boolean): void;
  toggleHeld(): void;
  dismiss(): void;
  hidden(): void;
  setSolidRects(rects: SolidRect[]): void;
}

export class CompactOverlayHandler {
  static getRemote(): CompactOverlayHandlerRemote;
}

export interface ToastSegment {
  text?: string;
  shortcut?: string;
}

export enum ToastPhase {
  kEntering = 0,
  kReusing = 1,
  kExiting = 2,
}

export interface ToastItem {
  id: string;
  segments: ToastSegment[];
  timeoutMs: number;
  revision: number;
  phase: ToastPhase;
}

export interface ToastPageRemote {}

export class ToastPageCallbackRouter {
  $: { bindNewPipeAndPassRemote(): ToastPageRemote };
  update: { addListener(cb: (toasts: ToastItem[]) => void): number };
}

export interface ToastHandlerRemote {
  observe(page: ToastPageRemote): void;
  setHovered(id: string, hovered: boolean): void;
  dismissComplete(id: string, revision: number): void;
  setSolidRects(rects: SolidRect[]): void;
}

export class ToastHandler {
  static getRemote(): ToastHandlerRemote;
}

export interface ShareRow {
  depth: number;
  label: string;
  folder: boolean;
}

export interface PageSurfaceModel {
  loading: boolean;
  longLoad: boolean;
  top: number;
  left: number;
  width: number;
  height: number;
  shareType: string;
  title: string;
  author: string;
  rows: ShareRow[];
  failed: boolean;
}

export interface PageSurfacePageRemote {}

export class PageSurfacePageCallbackRouter {
  $: { bindNewPipeAndPassRemote(): PageSurfacePageRemote };
  update: { addListener(cb: (model: PageSurfaceModel) => void): number };
}

export interface PageSurfaceHandlerRemote {
  observe(page: PageSurfacePageRemote): void;
  setSolidRects(rects: SolidRect[]): void;
  acceptShare(): void;
}

export class PageSurfaceHandler {
  static getRemote(): PageSurfaceHandlerRemote;
}

export interface PanelItem {
  id: string;
  label: string;
  detail: string;
  selected: boolean;
}

export interface PanelModel {
  kind: string;
  section: string;
  title: string;
  query: string;
  layout: string;
  right: boolean;
  customizing: boolean;
  closedTabs: boolean;
  copied: boolean;
  backEnabled: boolean;
  platform: string;
  accent: string;
  message: string;
  busy: boolean;
  intro: boolean;
  maxHeight: number;
  downloads: PanelItem[];
  navigation: PanelItem[];
  items: PanelItem[];
  payload: string;
}

export interface PanelPageRemote {}

export class PanelPageCallbackRouter {
  $: { bindNewPipeAndPassRemote(): PanelPageRemote };
  update: { addListener(cb: (model: PanelModel) => void): number };
  readRendered: {
    addListener(cb: () => { rendered: boolean; anchorPosition: string }): number;
  };
}

export interface PanelHandlerRemote {
  observe(page: PanelPageRemote): void;
  setSolidRects(rects: SolidRect[]): void;
  dismiss(): void;
  selectSection(section: string): void;
  customize(enabled: boolean): void;
  setHidden(section: string, hidden: boolean): void;
  filter(query: string): void;
  activate(id: string): void;
  selectLayout(layout: string): void;
  advance(essentials: number[]): void;
  back(): void;
  command(action: string, payload: string): Promise<{ result: string }>;
  readMediaData(path: string, maxDim: number): Promise<{ dataUrl: string | null }>;
}

export class PanelHandler {
  static getRemote(): PanelHandlerRemote;
}

export enum MenuItemKind {
  kAction = 0,
  kSubmenu = 1,
  kSeparator = 2,
}

export interface ContextMenuItem {
  id: string;
  kind: MenuItemKind;
  label: string;
  badge: string | null;
  enabled: boolean;
  children: ContextMenuItem[];
}

export interface ContextMenuModel {
  x: number;
  y: number;
  items: ContextMenuItem[];
}

export interface ContextMenuPageRemote {}

export class ContextMenuPageCallbackRouter {
  $: { bindNewPipeAndPassRemote(): ContextMenuPageRemote };
  update: { addListener(cb: (model: ContextMenuModel) => void): number };
}

export interface ContextMenuHandlerRemote {
  observe(page: ContextMenuPageRemote): void;
  rendered(): void;
  runItem(id: string): void;
  dismiss(): void;
  setSolidRects(rects: SolidRect[]): void;
}

export class ContextMenuHandler {
  static getRemote(): ContextMenuHandlerRemote;
}

export interface SiteModel {
  x: number;
  y: number;
  right: boolean;
  mac: boolean;
  domain: string;
  state: string;
  defaults: string;
}
export interface SitePageRemote {}
export class SitePageCallbackRouter {
  $: {bindNewPipeAndPassRemote(): SitePageRemote};
  update: {addListener(cb: (model: SiteModel) => void): number};
}
export interface SiteHandlerRemote {
  observe(page: SitePageRemote): void;
  setSolidRects(rects: SolidRect[]): void;
  dismiss(): void;
  action(action: string, id: string): void;
  edit(id: string): Promise<{accepted: boolean}>;
  save(style: string, shared: boolean): Promise<{saved: string|null}>;
  pick(x: number, y: number, level: number): Promise<{selection: string|null}>;
  preview(selector: string, visible: boolean): void;
  capture(): Promise<{image: string|null}>;
}
export class SiteHandler {
  static getRemote(): SiteHandlerRemote;
}
