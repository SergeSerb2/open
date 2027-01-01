// Generated-binding types matching Desktop/src/open/sidebar.mojom for standalone
// tsrs typechecking. Real Chromium builds check against gen/open/sidebar.mojom-webui.ts.

export interface ChangedUrl {
  faviconUrl: string | null;
  title: string;
}

export interface Peek {
  title: string;
  faviconUrl: string | null;
}

export interface Row {
  id: string;
  name: string;
  active: boolean;
  faviconUrl: string | null;
  changedUrl: ChangedUrl | null;
  unloaded: boolean;
  multiselected: boolean;
  audible: boolean;
  muted: boolean;
  splitId: string | null;
  sublabel: string | null;
  agent: boolean;
  unread: boolean;
  peek: Peek | null;
}

export interface Folder {
  id: string;
  name: string;
  collapsed: boolean;
  revealed: string[];
  items: Item[];
  isLiveFolder: boolean;
  liveType: string | null;
  liveUrl: string | null;
  liveIcon: string | null;
  liveError: string | null;
  liveLoading: boolean;
  liveLastFetchedMs: number;
  liveIntervalMs: number;
  liveMaxItems: number;
  liveTimeRangeMs: number;
}

export interface MediaCard {
  tabId: string;
  title: string;
  artist: string;
  faviconUrl: string | null;
  playing: boolean;
  muted: boolean;
  visible: boolean;
  sharing: boolean;
  canPip: boolean;
  inPip: boolean;
  canPlayPause: boolean;
  canPrev: boolean;
  canNext: boolean;
  canSeek: boolean;
  hasPosition: boolean;
  position: number;
  duration: number;
  playbackRate: number;
  hasMic: boolean;
  hasCamera: boolean;
  canMuteMic: boolean;
  canMuteCamera: boolean;
  micMuted: boolean;
  cameraMuted: boolean;
}

export interface Item {
  row?: Row;
  folder?: Folder;
}

export interface SpaceAgent {
  name: string;
  paused: boolean;
}

export interface Space {
  id: string;
  name: string;
  icon: string | null;
  lockEnabled: boolean;
  locked: boolean;
  agent: SpaceAgent | null;
}

export enum DownloadRing {
  kNone = 0,
  kRunning = 1,
  kPaused = 2,
}

export enum DownloadBadge {
  kNone = 0,
  kDone = 1,
  kWarning = 2,
}

export enum DownloadEventKind {
  kNone = 0,
  kStarted = 1,
  kFinished = 2,
  kFailed = 3,
  kNeedsAnswer = 4,
}

export interface DownloadProgress {
  ring: DownloadRing;
  badge: DownloadBadge;
  progress: number;
  activeCount: number;
  remainingSeconds: number;
  filename: string;
  needsAnswer: boolean;
  completeSeq: number;
  justCompleted: boolean;
  eventSeq: number;
  eventKind: DownloadEventKind;
  eventFilename: string;
}

export interface SidebarModel {
  urlbarNewtab: boolean;
  revealFolder: string | null;
  revision: number;
  serial: number;
  essentials: Row[];
  spaces: Space[];
  activeSpaceId: string;
  lockSupported: boolean;
  canLock: boolean;
  authPending: boolean;
  authError: boolean;
  pinned: Item[];
  tabs: Row[];
  foldersAvailable: boolean;
  canRename: boolean;
  calendarTabs: string[];
  calendarPills: string[];
  calendarAnchor: string;
  calendarPrompt: boolean;
  calendarReminderMinutes: number;
  calendarContexts: Record<string, string>;
  calendarReminders: Record<string, string>;
  mediaBarVisible: boolean;
  mediaCards: MediaCard[];
  showNewTab: boolean;
  newTabTop: boolean;
  loading: boolean;
  notice: string;
  integrationOffer: string;
  updateReady: boolean;
  updateOverdue: boolean;
  downloads: DownloadProgress | null;
}

export interface SpaceTheme {
  light: number[];
  dark: number[];
  accentLight: number;
  accentDark: number;
  texture: number;
}

export interface SpacePage {
  id: string;
  theme: SpaceTheme | null;
  essentials: string;
  resumeTab: string | null;
  pinned: Item[] | null;
  tabs: Row[] | null;
}

export interface EssentialsGroup {
  id: string;
  rows: Row[];
}

export interface SidebarRegion {
  id: string;
  x: number;
  y: number;
  width: number;
  height: number;
  visible: boolean;
}

export enum Kind {
  kNormal = 0,
  kPinned = 1,
  kEssential = 2,
}

export interface MoveTarget {
  section: Kind;
  space: string | null;
  folder: string | null;
  neighbor: string | null;
  before: boolean;
}

export interface DragPicture {
  x: number;
  y: number;
  grabX: number;
  grabY: number;
  width: number;
  height: number;
}

export interface DragOffer {
  ids: string[];
  folder: boolean;
  split: boolean;
}

export interface SidebarPageRemote {}

export class SidebarPageCallbackRouter {
  $: { bindNewPipeAndPassRemote(): SidebarPageRemote };
  showSidebar: { addListener(cb: (model: SidebarModel) => void): number };
  setImplicitHover: { addListener(cb: (hovered: boolean) => void): number };
  setPresentation: { addListener(cb: (card: boolean, concealed: boolean) => void): number };
  setFrameGeometry: { addListener(cb: (top: number, height: number) => void): number };
  editSpace: { addListener(cb: (space: Space | null) => void): number };
  beginTabEdit: { addListener(cb: (id: string, newFolder: boolean) => void): number };
  editTab: {
    addListener(
      cb: (id: string, text: string, commit: boolean) => Promise<{ accepted: boolean }>,
    ): number;
  };
  getRowBounds: {
    addListener(cb: () => Promise<{ rows: SidebarRegion[] | null }>): number;
  };
  moveSelected: { addListener(cb: (down: boolean) => void): number };
  showSpaces: {
    addListener(cb: (pages: SpacePage[], essentials: EssentialsGroup[] | null) => void): number;
  };
}

export enum DragEnd {
  kBack = 0,
  kMoved = 1,
  kDropped = 2,
}

export enum SidebarHold {
  kPopup = 0,
  kRenaming = 1,
  kDragging = 2,
}

export interface SidebarRemote {
  observe(page: SidebarPageRemote): void;
  rendered(revision: number): void;
  setHold(hold: SidebarHold, enabled: boolean): void;
  dismiss(): void;
  activate(id: string, toggleSelection: boolean): void;
  selectRange(ids: string[], additive: boolean): void;
  toggleSplit(id: string): void;
  close(id: string): void;
  dropLink(id: string, url: string): Promise<{ accepted: boolean }>;
  setKind(id: string, kind: Kind): Promise<{ accepted: boolean }>;
  move(id: string, spaceId: string): void;
  moveItems(
    ids: string[],
    target: MoveTarget,
  ): Promise<{ error: string | null, shown: number }>;
  openDropped(target: MoveTarget): Promise<{ error: string | null, shown: number }>;
  dragOut(ids: string[], picture: DragPicture): Promise<{ end: DragEnd }>;
  getDrag(): Promise<{ offer: DragOffer | null }>;
  newTab(): void;
  dismissUrlbar(): void;
  closeUnpinned(): void;
  resetPinnedTab(id: string, duplicate: boolean): void;
  unloadTab(id: string): void;
  toggleFolder(id: string): Promise<{ accepted: boolean }>;
  unloadFolder(id: string): void;
  createFolder(tabs: string[], name: string, parent: string | null): void;
  renameFolder(id: string, name: string): void;
  moveToFolder(tab: string, folder: string | null): void;
  switchSpace(id: string): void;
  swipeSpace(direction: number): void;
  settleSpace(id: string): Promise<void>;
  blendSpaces(from: string, to: string, progress: number): void;
  toggleSpaceLock(id: string): void;
  lockSpacesNow(): void;
  requestSpaceUnlock(): void;
  stopAgent(spaceId: string): void;
  continueAgent(spaceId: string): void;
  openSpaceMenu(id: string): void;
  openSpaceColorPicker(id: string, anchorX: number, anchorY: number): void;
  restartToUpdate(): void;
  openLibrary(): Promise<{ accepted: boolean }>;
  createNew(): void;
  createSpace(name: string, icon: string | null, color: number): void;
  renameSpace(id: string, name: string): void;
  renameTab(id: string, text: string): Promise<{ accepted: boolean }>;
  calendar(id: string, action: string): void;
  respondIntegrationOffer(service: string, accept: boolean): void;
  integrationOfferShown(service: string): void;
  fetchAgenda(id: string, dates: string, zone: string): Promise<{ status: string; html: string }>;
  openEvent(id: string, eventId: string): void;
  openMeeting(id: string, meetingUrl: string): void;
  notifyCalendarEvent(
    id: string,
    eventKey: string,
    title: string,
    body: string,
    eventId: string,
    meetingUrl: string,
    startMs: number,
  ): void;
  setPill(id: string, enabled: boolean): void;
  unloadOtherSpaces(): void;
  importFile(source: string, json: string): Promise<{ accepted: boolean }>;
  exportSpace(): Promise<{ json: string }>;
  openTabMenu(id: string, x: number, y: number): void;
  toggleMute(id: string): void;
  mediaAction(tabId: string, action: string): void;
  mediaSeek(tabId: string, positionSeconds: number): void;
  createLiveFolder(
    type: string,
    url: string,
    name: string,
  ): Promise<{ folderId: string | null }>;
  refreshLiveFolder(id: string): void;
  updateLiveFolder(
    id: string,
    url: string | null,
    intervalMs: number,
    maxItems: number,
    timeRangeMs: number,
  ): void;
  retryLiveFolder(id: string): void;
  deleteFolder(id: string): void;
}

export class Sidebar {
  static getRemote(): SidebarRemote;
}

export enum GlanceAction {
  kClose = 0,
  kExpand = 1,
  kSplit = 2,
}

export interface GlanceRemote {
  run(action: GlanceAction): void;
}

export class Glance {
  static getRemote(): GlanceRemote;
}
