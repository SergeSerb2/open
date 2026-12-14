/* Protocol v1 chrome-context dispatcher for Zen 1.26b (injected via Marionette). */

(function installOpenZenShim() {
  if (window.__openZenShim) {
    return window.__openZenShim;
  }

  const { SessionStore } = ChromeUtils.importESModule(
    "moz-src:///browser/components/sessionstore/SessionStore.sys.mjs"
  );
  const { ContextualIdentityService } = ChromeUtils.importESModule(
    "moz-src:///toolkit/components/contextualidentity/ContextualIdentityService.sys.mjs"
  );
  const { AddonManager } = ChromeUtils.importESModule(
    "resource://gre/modules/AddonManager.sys.mjs"
  );
  const { ZenKeyboardShortcuts } = ChromeUtils.importESModule(
    "resource:///modules/zen/kbs/ZenKeyboardShortcuts.sys.mjs"
  );
  const { ExtensionParent } = ChromeUtils.importESModule(
    "resource://gre/modules/ExtensionParent.sys.mjs"
  );
  const { UrlbarShared } = ChromeUtils.importESModule(
    "chrome://browser/content/urlbar/UrlbarShared.mjs"
  );

  // Shared cross-window state attached to Services so every window sees it.
  if (!Services.__openE2EState) {
    Services.__openE2EState = {
      saveSeq: 0,
      zenSaveSeq: 0,
      events: [],
      nextEventSeq: 1,
      perturbations: {},
      installedObservers: false,
      popupBrowsers: new Map(),
      nextPopupId: 1,
    };
  }
  const STATE = Services.__openE2EState;

  if (!STATE.installedObservers) {
    STATE.installedObservers = true;
    Services.obs.addObserver(
      () => {
        STATE.saveSeq += 1;
      },
      "sessionstore-state-write-complete"
    );
  }

  class ShimError extends Error {
    constructor(code, message, data = {}) {
      super(message);
      this.code = code;
      this.data = data;
    }
  }

  const PREF_MAP = {
    "pinned.close_behavior": {
      zen: "zen.pinned-tab-manager.close-shortcut-behavior",
      type: "string",
    },
    "tabs.select_recently_used_on_close": {
      zen: "zen.tabs.select-recently-used-on-close",
      type: "bool",
    },
    "spaces.wrap_around": {
      zen: "zen.workspaces.wrap-around-navigation",
      type: "bool",
    },
    "urlbar.replace_newtab": {
      zen: "zen.urlbar.replace-newtab",
      type: "bool",
    },
    "glance.activation_modifiers": {
      zen: "zen.glance.activation-modifiers",
      type: "string",
    },
  };

  // Neutral action <-> Zen key ID / command ID mapping (PROTOCOL.md §9.1).
  const ACTION_TO_ZEN_KEY = {
    "close-tab": "key_close",
    "close-window": "key_closeWindow",
    "new-tab": "key_newNavigatorTab",
    "back": "goBackKb",
    "forward": "goForwardKb",
    "compact-mode-toggle": "zen-compact-mode-toggle",
    "compact-mode-show-sidebar": "zen-compact-mode-show-sidebar",
    "space-forward": "zen-workspace-forward",
    "space-backward": "zen-workspace-backward",
    "glance-expand": "zen-glance-expand",
    "toggle-pin-tab": "zen-toggle-pin-tab",
  };
  for (let i = 1; i <= 10; i++) {
    ACTION_TO_ZEN_KEY[`space-switch-${i}`] = `zen-workspace-switch-${i}`;
  }

  const ACTION_TO_ZEN_COMMAND = {
    "close-tab": "cmd_close",
    "close-window": "cmd_closeWindow",
    "new-tab": "cmd_newNavigatorTab",
    "back": "Browser:Back",
    "forward": "Browser:Forward",
    "compact-mode-toggle": "cmd_toggleCompactMode",
    "compact-mode-show-sidebar": "cmd_toggleCompactModeShowSidebar",
    "space-switch-2": "cmd_zenWorkspaceSwitch2",
    "glance-expand": "cmd_zenExpand",
    "glance-split": "cmd_zenGlanceSplit",
    "toggle-pin-tab": "cmd_zenTogglePinTab",
  };

  const ZEN_KEY_TO_ACTION = {};
  for (const [act, keyId] of Object.entries(ACTION_TO_ZEN_KEY)) {
    ZEN_KEY_TO_ACTION[keyId] = act;
  }

  function zenKeyIdToAction(keyId) {
    if (ZEN_KEY_TO_ACTION[keyId]) {
      return ZEN_KEY_TO_ACTION[keyId];
    }
    if (keyId.startsWith("zen-")) {
      return keyId.slice(4).replace(/workspace/g, "space");
    }
    return keyId;
  }

  function actionToZenKeyId(action) {
    if (ACTION_TO_ZEN_KEY[action]) {
      return ACTION_TO_ZEN_KEY[action];
    }
    if (action.startsWith("key_") || action.endsWith("Kb") || action.endsWith("Kb2")) {
      return action;
    }
    return "zen-" + action.replace(/space/g, "workspace");
  }

  function getBrowserWindows() {
    const out = [];
    for (const win of Services.wm.getEnumerator("navigator:browser")) {
      if (!win.closed && win.gBrowser) {
        out.push(win);
      }
    }
    return out;
  }

  function getWindowId(win) {
    return win.docShell.outerWindowID;
  }

  function findWindow(winId) {
    if (winId === undefined || winId === null) {
      throw new ShimError("invalid_args", "window id is required");
    }
    for (const win of getBrowserWindows()) {
      if (getWindowId(win) === winId) {
        return win;
      }
    }
    throw new ShimError("no_such_window", `No browser window with id ${winId}`, {
      window: winId,
    });
  }

  function ensureTabId(tab) {
    if (!tab.id) {
      tab.id = Services.uuid.generateUUID().toString().slice(1, -1);
    }
    return tab.id;
  }

  function isRealTab(tab) {
    return (
      tab &&
      tab.tagName === "tab" &&
      !tab.hasAttribute("zen-empty-tab") &&
      !tab.closing
    );
  }

  function allTabsInWindow(win) {
    const seen = new Set();
    const out = [];
    const lists = [
      win.gZenWorkspaces?.allStoredTabs || [],
      win.gBrowser?.tabs || [],
    ];
    for (const list of lists) {
      for (const t of list) {
        if (isRealTab(t) && !seen.has(t)) {
          seen.add(t);
          out.push(t);
        }
      }
    }
    return out;
  }

  function isTabLoaded(tab) {
    if (!tab || !tab.linkedBrowser) {
      return false;
    }
    if (tab.hasAttribute("pending") || tab.linkedBrowser.hasAttribute("pending")) {
      return false;
    }
    if (!tab.linkedPanel) {
      return false;
    }
    return true;
  }

  function isBrowserPlaceholder(tab) {
    const browser = tab.linkedBrowser;
    if (!browser) return true;
    if (browser.hasAttribute("zen-pseudo-hidden")) return true;
    if (browser.parentElement?.querySelector(".zen-pseudo-browser-image")) {
      return true;
    }
    return false;
  }

  function findSyncedCopies(tabId) {
    const copies = [];
    for (const win of getBrowserWindows()) {
      for (const t of allTabsInWindow(win)) {
        if (ensureTabId(t) === tabId) {
          copies.push({ win, tab: t });
        }
      }
    }
    return copies;
  }

  function findLiveCopy(tabId, fallbackWin, fallbackTab) {
    const copies = findSyncedCopies(tabId);
    if (copies.length <= 1) {
      return { win: fallbackWin, tab: fallbackTab };
    }
    // Prefer a copy that is NOT pseudo-hidden and has a real non-about:blank URI.
    const nonPlaceholder = copies.filter(({ tab }) => !isBrowserPlaceholder(tab));
    const withRealUri = nonPlaceholder.filter(({ tab }) => {
      const spec = tab.linkedBrowser?.currentURI?.spec || "";
      return isTabLoaded(tab) && spec && spec !== "about:blank";
    });
    if (withRealUri.length > 0) {
      // If multiple (shouldn't happen in synced mode), prefer selected/focused window.
      const activeWin = Services.focus.activeWindow;
      const inActive = withRealUri.find((c) => c.win === activeWin);
      if (inActive) return inActive;
      const selected = withRealUri.find((c) => c.tab.selected);
      return selected || withRealUri[0];
    }
    if (nonPlaceholder.length > 0) {
      const selected = nonPlaceholder.find((c) => c.tab.selected);
      return selected || nonPlaceholder[0];
    }
    return { win: fallbackWin, tab: fallbackTab };
  }

  function findTab(tabId, winId = null) {
    if (!tabId) {
      throw new ShimError("invalid_args", "tab id is required");
    }
    if (winId !== null && winId !== undefined) {
      const win = findWindow(winId);
      for (const t of allTabsInWindow(win)) {
        if (ensureTabId(t) === tabId) {
          return { win, tab: t };
        }
      }
      throw new ShimError("no_such_tab", `No tab ${tabId} in window ${winId}`, {
        tab: tabId,
        window: winId,
      });
    }
    const copies = findSyncedCopies(tabId);
    if (copies.length === 0) {
      throw new ShimError("no_such_tab", `No tab ${tabId}`, { tab: tabId });
    }
    if (copies.length === 1) {
      return copies[0];
    }
    return findLiveCopy(tabId, copies[0].win, copies[0].tab);
  }

  function getTabSessionState(tab) {
    try {
      const raw = SessionStore.getTabState(tab);
      return raw ? JSON.parse(raw) : null;
    } catch {
      return null;
    }
  }

  function getTabUrl(tab, liveTab) {
    const src = liveTab || tab;
    if (isTabLoaded(src)) {
      const spec = src.linkedBrowser?.currentURI?.spec;
      if (spec) return spec;
    }
    const ss = getTabSessionState(src);
    if (ss && Array.isArray(ss.entries) && ss.entries.length > 0) {
      const idx = Math.max(0, Math.min(ss.entries.length - 1, (ss.index || 1) - 1));
      if (ss.entries[idx]?.url) {
        return ss.entries[idx].url;
      }
    }
    return src.linkedBrowser?.currentURI?.spec || "";
  }

  function getTabHistory(tab) {
    if (isTabLoaded(tab)) {
      const sh = tab.linkedBrowser?.browsingContext?.sessionHistory;
      if (sh && sh.count > 0) {
        const entries = [];
        for (let i = 0; i < sh.count; i++) {
          const e = sh.getEntryAtIndex(i);
          entries.push({
            url: e.URI ? e.URI.spec : "",
            title: e.title || "",
          });
        }
        return {
          entries,
          index: Math.max(0, Math.min(entries.length - 1, sh.index)),
        };
      }
    }
    const ss = getTabSessionState(tab);
    if (ss && Array.isArray(ss.entries) && ss.entries.length > 0) {
      return {
        entries: ss.entries.map((e) => ({
          url: e.url || "",
          title: e.title || "",
        })),
        index: Math.max(0, (ss.index || 1) - 1),
      };
    }
    const url = tab.linkedBrowser?.currentURI?.spec || "";
    const title = tab.label || "";
    return {
      entries: url ? [{ url, title }] : [],
      index: 0,
    };
  }

  function getChromeTabId(tab) {
    try {
      const tracker = ExtensionParent.apiManager.global.tabTracker;
      if (tracker && typeof tracker.getId === "function") {
        return tracker.getId(tab);
      }
    } catch {
      // fall through to throw
    }
    throw new ShimError("internal", "Could not resolve WebExtension tabTracker.getId(tab)");
  }

  function getSplitInfoForTab(win, tab) {
    const splitter = win.gZenViewSplitter;
    if (!splitter || !Array.isArray(splitter._data)) {
      return null;
    }
    for (const group of splitter._data) {
      const idx = group.tabs.indexOf(tab);
      if (idx !== -1) {
        const groupEl = tab.group;
        const splitId = groupEl?.id || `split-${splitter._data.indexOf(group)}`;
        return {
          id: splitId,
          index: idx,
          layout: group.gridType || "vsep",
          group,
        };
      }
    }
    return null;
  }

  function getGlanceLinks(win, tab) {
    let glanceParent = null;
    let glanceChild = null;
    if (tab.hasAttribute("zen-glance-tab")) {
      const parent = win.gZenGlanceManager?.getTabOrGlanceParent(tab);
      if (parent && parent !== tab) {
        glanceParent = ensureTabId(parent);
      }
    } else if (tab.hasAttribute("glance-id")) {
      const child = win.gZenGlanceManager?.getTabOrGlanceChild(tab);
      if (child && child !== tab && child.hasAttribute("zen-glance-tab")) {
        glanceChild = ensureTabId(child);
      }
    }
    return { glanceParent, glanceChild };
  }

  function serializeTab(win, tab, includeHistory = false) {
    const id = ensureTabId(tab);
    const live = findLiveCopy(id, win, tab);
    const liveTab = live.tab;
    const isEssential = tab.hasAttribute("zen-essential");
    const kind = isEssential ? "essential" : tab.pinned ? "pinned" : "normal";
    const space = isEssential ? null : tab.getAttribute("zen-workspace-id") || null;
    const folder =
      kind === "pinned" && tab.group?.isZenFolder ? tab.group.id : null;
    const container = tab.userContextId ? String(tab.userContextId) : "";
    const loaded = isTabLoaded(liveTab);
    const loading = loaded
      ? Boolean(liveTab.linkedBrowser?.webProgress?.isLoadingDocument) ||
        liveTab.hasAttribute("busy")
      : false;
    const pinnedUrl =
      liveTab._zenPinnedInitialState?.entry?.url ||
      tab._zenPinnedInitialState?.entry?.url ||
      null;
    const pinnedChanged =
      tab.hasAttribute("zen-pinned-changed") ||
      liveTab.hasAttribute("zen-pinned-changed");
    const splitInfo = getSplitInfoForTab(win, tab);
    const { glanceParent, glanceChild } = getGlanceLinks(win, tab);

    const obj = {
      id,
      window: getWindowId(win),
      kind,
      space,
      folder,
      container,
      title: liveTab.label || tab.label || "",
      url: getTabUrl(tab, liveTab),
      pinned_url: pinnedUrl,
      pinned_changed: Boolean(pinnedChanged),
      loaded,
      loading,
      active: win.gBrowser.selectedTab === tab,
      live_in_window: getWindowId(live.win),
      chrome_tab_id: getChromeTabId(tab),
      split: splitInfo ? { id: splitInfo.id, index: splitInfo.index } : null,
      glance_parent: glanceParent,
      glance: glanceChild,
    };
    if (includeHistory) {
      obj.history = getTabHistory(liveTab);
    }
    return obj;
  }

  function isElementVisible(win, el) {
    if (!el || !el.isConnected) return false;
    const cs = win.getComputedStyle(el);
    if (cs.display === "none" || cs.visibility === "hidden" || parseFloat(cs.opacity) <= 0) {
      return false;
    }
    const r = el.getBoundingClientRect();
    return r.width > 0 && r.height > 0;
  }

  function isTabVisibleInSidebar(win, tab) {
    if (tab.hidden || !tab.visible) {
      return false;
    }
    const cs = win.getComputedStyle(tab);
    if (cs.display === "none" || cs.visibility === "hidden") {
      return false;
    }
    const r = tab.getBoundingClientRect();
    return r.height > 0 && r.width > 0;
  }

  function serializeSidebarChildren(win, container) {
    if (!container) return [];
    const nodes = [];
    for (const child of Array.from(container.children)) {
      if (child.tagName === "zen-folder" || child.isZenFolder) {
        const inner = child.groupContainer || child;
        nodes.push({
          type: "folder",
          id: child.id,
          name: child.label || "",
          collapsed: Boolean(child.collapsed),
          level: typeof child.level === "number" ? child.level : 0,
          has_active: child.hasAttribute("has-active"),
          children: serializeSidebarChildren(win, inner),
        });
      } else if (
        child.tagName === "tab-group" &&
        child.hasAttribute("split-view-group")
      ) {
        const splitTabs = Array.from(child.tabs || []).filter(
          (t) => isRealTab(t) && !t.hasAttribute("zen-glance-tab")
        );
        if (splitTabs.length > 0) {
          const splitInfo = getSplitInfoForTab(win, splitTabs[0]);
          nodes.push({
            type: "split",
            id: splitInfo ? splitInfo.id : child.id,
            layout: splitInfo ? splitInfo.layout : "vsep",
            tabs: splitTabs.map((t) => serializeTab(win, t, false)),
          });
        }
      } else if (child.tagName === "tab") {
        if (!isRealTab(child) || child.hasAttribute("zen-glance-tab")) {
          continue;
        }
        nodes.push({
          type: "tab",
          tab: serializeTab(win, child, false),
          visible: isTabVisibleInSidebar(win, child),
        });
      }
    }
    return nodes;
  }

  function buildSidebarTree(win) {
    // P0-13 negative control perturbation: flat gBrowser.tabs order ignoring Space runs.
    if (STATE.perturbations.flat_sidebar_order) {
      const activeSpace = win.gZenWorkspaces.activeWorkspace;
      const flatTabs = allTabsInWindow(win)
        .filter((t) => !t.hasAttribute("zen-essential") && !t.hasAttribute("zen-glance-tab"))
        .map((t) => ({
          type: "tab",
          tab: serializeTab(win, t, false),
          visible: isTabVisibleInSidebar(win, t),
        }));
      const spaces = win.gZenWorkspaces.getWorkspaces().map((ws, idx) => ({
        id: ws.uuid,
        name: ws.name || "",
        icon: ws.icon || null,
        container: ws.containerTabId ? String(ws.containerTabId) : "",
        active: ws.uuid === activeSpace,
        pinned: [],
        tabs: idx === 0 ? flatTabs : [],
      }));
      return {
        window: getWindowId(win),
        active_space: activeSpace,
        essentials: [],
        spaces,
      };
    }

    const activeSpace = win.gZenWorkspaces.activeWorkspace;
    const essentials = allTabsInWindow(win)
      .filter((t) => t.hasAttribute("zen-essential") && !t.hasAttribute("zen-glance-tab"))
      .map((t) => serializeTab(win, t, false));

    const workspaces = win.gZenWorkspaces.getWorkspaces();
    const spaces = workspaces.map((ws) => {
      const wsEl = win.gZenWorkspaces.workspaceElement(ws.uuid);
      const pinned = wsEl
        ? serializeSidebarChildren(win, wsEl.pinnedTabsContainer)
        : [];
      const tabs = wsEl
        ? serializeSidebarChildren(win, wsEl.tabsContainer)
        : [];
      return {
        id: ws.uuid,
        name: ws.name || "",
        icon: ws.icon || null,
        container: ws.containerTabId ? String(ws.containerTabId) : "",
        active: ws.uuid === activeSpace,
        pinned,
        tabs,
      };
    });

    return {
      window: getWindowId(win),
      active_space: activeSpace,
      essentials,
      spaces,
    };
  }

  function mapToastKind(messageId) {
    if (messageId === "zen-shortcut-blocked-toast") return "shortcut-blocked";
    if (messageId === "zen-split-view-limit-toast") return "split-limit";
    if (!messageId) return "other";
    return messageId.replace(/^zen-/, "").replace(/-toast$/, "");
  }

  function buildUrlbarState(win) {
    const urlbar = win.gURLBar;
    const isOpen = Boolean(
      urlbar.view?.isOpen ||
        urlbar.hasAttribute("open") ||
        urlbar.hasAttribute("zen-newtab")
    );
    const floating = Boolean(
      urlbar.hasAttribute("zen-floating-urlbar") ||
        win.document.documentElement.hasAttribute("zen-floating-urlbar")
    );
    const newtab = urlbar.hasAttribute("zen-newtab");

    let searchMode = null;
    const sm = urlbar.searchMode;
    if (sm) {
      if (sm.source === UrlbarShared.RESULT_SOURCE.ZEN_ACTIONS) {
        searchMode = "commands";
      } else if (sm.source === UrlbarShared.RESULT_SOURCE.WORKSPACES) {
        searchMode = "spaces";
      }
    }

    const results = [];
    if (isOpen && urlbar.view && urlbar.view.panel) {
      const rowEls = Array.from(urlbar.view.panel.querySelectorAll(".urlbarView-row"));
      for (let i = 0; i < rowEls.length; i++) {
        const rowEl = rowEls[i];
        if (rowEl.hidden || rowEl.style.display === "none") continue;
        const res = urlbar.view.getResultAtIndex(i);
        if (!res) continue;
        const p = res.payload || {};
        let type = "url";
        let action = null;
        let space = null;
        if (p.workspaceId) {
          type = "space";
          space = p.workspaceId;
        } else if (p.zenCommand || res.source === UrlbarShared.RESULT_SOURCE.ZEN_ACTIONS) {
          type = "action";
          action = typeof p.zenCommand === "string" ? p.zenCommand : null;
        } else if (res.type === UrlbarShared.RESULT_TYPE.TAB_SWITCH) {
          type = "tab";
        } else if (res.type === UrlbarShared.RESULT_TYPE.SEARCH) {
          type = "search";
        }
        results.push({
          type,
          title: p.prettyName || p.title || p.suggestion || p.url || rowEl.textContent.trim(),
          action,
          space,
        });
      }
    }

    return {
      open: isOpen,
      floating,
      newtab,
      search_mode: searchMode,
      query: urlbar.value || "",
      results,
    };
  }

  function buildUiState(win) {
    const doc = win.document;
    const root = doc.documentElement;
    const toolbox = doc.getElementById("navigator-toolbox");
    const tbRect = toolbox ? toolbox.getBoundingClientRect() : { width: 0, right: 0 };
    const compactEnabled = Boolean(win.gZenCompactModeManager?.preference);
    const sidebarHeld = Boolean(toolbox?.hasAttribute("zen-user-show"));
    const titlebar = doc.getElementById("titlebar");
    const titlebarVis = titlebar ? win.getComputedStyle(titlebar).visibility : "visible";
    const sidebarVisible = compactEnabled
      ? sidebarHeld ||
        toolbox?.hasAttribute("zen-has-hover") ||
        (tbRect.right > 20 && titlebarVis !== "hidden")
      : tbRect.width > 10 && titlebarVis !== "hidden";

    // Stored width CSS variable / actual width
    let sidebarWidth = Number(tbRect.width.toFixed(2));
    const widthVar = toolbox
      ? parseFloat(win.getComputedStyle(toolbox).getPropertyValue("--zen-sidebar-width"))
      : NaN;
    if (!Number.isNaN(widthVar) && widthVar > 0 && compactEnabled && !sidebarVisible) {
      sidebarWidth = Number(widthVar.toFixed(2));
    }

    const selectedTab = win.gBrowser.selectedTab;
    const selectedReal = isRealTab(selectedTab) ? selectedTab : null;
    const selectedId = selectedReal ? ensureTabId(selectedReal) : null;
    const contentLive = selectedReal ? !isBrowserPlaceholder(selectedReal) : true;

    // Split state
    let split = null;
    const splitter = win.gZenViewSplitter;
    if (splitter && splitter.currentView >= 0 && splitter._data[splitter.currentView]) {
      const grp = splitter._data[splitter.currentView];
      const splitInfo = getSplitInfoForTab(win, grp.tabs[0]);
      split = {
        id: splitInfo ? splitInfo.id : `split-${splitter.currentView}`,
        layout: grp.gridType || "vsep",
        panes: grp.tabs.map((t) => ({
          tab: ensureTabId(t),
          active: win.gBrowser.selectedTab === t,
        })),
      };
    }

    // Glance state (only when overlay is the active deck-selected panel and finished animating)
    let glance = null;
    const glanceOverlay = doc.querySelector(".browserSidebarContainer.zen-glance-overlay.deck-selected");
    const glanceContainer = glanceOverlay?.querySelector(".browserContainer");
    if (
      glanceOverlay &&
      isElementVisible(win, glanceOverlay) &&
      (!glanceContainer || glanceContainer.getAttribute("has-finished-animation") === "true")
    ) {
      const glanceTab = allTabsInWindow(win).find(
        (t) => t.hasAttribute("zen-glance-tab") && t.selected
      );
      if (glanceTab) {
        const parentTab = win.gZenGlanceManager.getTabOrGlanceParent(glanceTab);
        const bg = doc.querySelector(".browserSidebarContainer.zen-glance-background");
        const bgInteractive = bg
          ? win.getComputedStyle(bg).pointerEvents !== "none" && !glanceOverlay
          : false;
        glance = {
          tab: ensureTabId(glanceTab),
          parent: parentTab ? ensureTabId(parentTab) : null,
          parent_interactive: Boolean(bgInteractive),
        };
      }
    }

    // Focus area
    let focusArea = "none";
    let focusTab = null;
    const focused = Services.focus.focusedElement || doc.activeElement;
    if (win.gURLBar?.focused || focused?.closest?.("#urlbar")) {
      focusArea = "urlbar";
    } else if (focused?.tagName?.toLowerCase() === "browser") {
      const ownerTab = win.gBrowser.getTabForBrowser(focused);
      if (ownerTab) {
        focusTab = ensureTabId(ownerTab);
        focusArea = ownerTab.hasAttribute("zen-glance-tab") ? "glance" : "page";
      } else {
        focusArea = "popup";
      }
    } else if (focused?.closest?.("#navigator-toolbox")) {
      focusArea = "sidebar";
    } else if (focused?.closest?.("panel, menupopup")) {
      focusArea = "popup";
    }

    // Toasts
    const toasts = [];
    const toastContainer = doc.getElementById("zen-toast-container");
    if (toastContainer && !toastContainer.hasAttribute("hidden")) {
      for (const child of Array.from(toastContainer.children)) {
        if (child.isConnected && win.getComputedStyle(child).opacity !== "0") {
          toasts.push({ kind: mapToastKind(child._messageId) });
        }
      }
    }

    return {
      window: getWindowId(win),
      sidebar: {
        visible: Boolean(sidebarVisible),
        side: root.hasAttribute("zen-right-side") ? "right" : "left",
        width: sidebarWidth,
        expanded: root.hasAttribute("zen-sidebar-expanded"),
      },
      compact: {
        enabled: compactEnabled,
        sidebar_held: sidebarHeld,
      },
      urlbar: buildUrlbarState(win),
      content: {
        tab: selectedId,
        live: Boolean(contentLive),
      },
      split,
      glance,
      focus: {
        area: focusArea,
        tab: focusTab,
      },
      toasts,
    };
  }

  function rectObj(win, el, visibleOverride = null) {
    if (!el || !el.isConnected) return null;
    const r = el.getBoundingClientRect();
    const vis =
      visibleOverride !== null ? visibleOverride : isElementVisible(win, el);
    return {
      x: Number(r.x.toFixed(2)),
      y: Number(r.y.toFixed(2)),
      width: Number(r.width.toFixed(2)),
      height: Number(r.height.toFixed(2)),
      visible: Boolean(vis),
    };
  }

  function buildUiLayout(win) {
    const doc = win.document;
    const regions = {};

    const addRegion = (name, el, visOverride = null) => {
      const r = rectObj(win, el, visOverride);
      if (r) regions[name] = r;
    };

    const uiState = buildUiState(win);
    addRegion("sidebar", doc.getElementById("navigator-toolbox"), uiState.sidebar.visible);
    const essContainer =
      doc.querySelector("#zen-essentials-container") ||
      doc.querySelector("zen-workspace[active='true'] .zen-essentials-container");
    addRegion("essentials", essContainer);
    addRegion("space_switcher", doc.getElementById("zen-workspaces-button"));
    addRegion("urlbar", doc.getElementById("urlbar"));
    addRegion("toolbar", doc.getElementById("nav-bar"));
    addRegion("content", doc.getElementById("tabbrowser-tabpanels"));

    const glanceContainer = doc.querySelector(
      ".browserSidebarContainer.zen-glance-overlay .browserContainer"
    );
    if (glanceContainer) {
      addRegion("glance", glanceContainer);
    }

    for (const tab of allTabsInWindow(win)) {
      if (tab.hasAttribute("zen-glance-tab")) continue;
      const tid = ensureTabId(tab);
      addRegion(`tab:${tid}`, tab, isTabVisibleInSidebar(win, tab));

      const panel = tab.linkedPanel ? doc.getElementById(tab.linkedPanel) : null;
      const paneEl =
        panel ||
        tab.linkedBrowser?.closest(".browserSidebarContainer");
      if (paneEl && (paneEl.classList.contains("deck-selected") || paneEl.hasAttribute("zen-split"))) {
        addRegion(`pane:${tid}`, paneEl);
      }
    }

    return {
      scale: Number(win.devicePixelRatio),
      client: {
        width: win.innerWidth,
        height: win.innerHeight,
      },
      regions,
    };
  }

  function formatKeyChord(keyEl) {
    const rawMods = (keyEl.getAttribute("modifiers") || "")
      .split(/[,\s]+/)
      .map((s) => s.trim().toLowerCase())
      .filter(Boolean);
    const modParts = [];
    for (const m of rawMods) {
      if (m === "accel") modParts.push("Accel");
      else if (m === "control" || m === "ctrl") modParts.push("Ctrl");
      else if (m === "alt" || m === "option") modParts.push("Alt");
      else if (m === "shift") modParts.push("Shift");
      else if (m === "meta") modParts.push("Meta");
    }
    let key = keyEl.getAttribute("key") || "";
    const keycode = keyEl.getAttribute("keycode") || "";
    if (!key && keycode) {
      const map = {
        VK_LEFT: "ArrowLeft",
        VK_RIGHT: "ArrowRight",
        VK_UP: "ArrowUp",
        VK_DOWN: "ArrowDown",
        VK_ESCAPE: "Escape",
        VK_RETURN: "Enter",
        VK_TAB: "Tab",
        VK_F3: "F3",
        VK_F5: "F5",
        VK_F9: "F9",
      };
      key = map[keycode] || keycode.replace(/^VK_/, "");
    } else if (key.length === 1) {
      key = key.toUpperCase();
    }
    if (!key) return null;
    return [...modParts, key].join("+");
  }

  function listShortcuts(win) {
    const doc = win.document;
    const byAction = new Map();
    const keysets = [doc.getElementById("zenKeyset"), doc.getElementById("mainKeyset")].filter(Boolean);
    for (const ks of keysets) {
      for (const keyEl of Array.from(ks.querySelectorAll("key"))) {
        const id = keyEl.id;
        if (!id) continue;
        const action = zenKeyIdToAction(id);
        const disabled = keyEl.getAttribute("disabled") === "true";
        const chord = disabled ? null : formatKeyChord(keyEl);
        const rawConflict =
          keyEl.getAttribute("zen-website-conflict") ||
          keyEl.getAttribute("zen-website-conflict-default") ||
          ZenKeyboardShortcuts.getDefaultConflict(id) ||
          "ask";
        const conflict = rawConflict === "zen" ? "browser" : rawConflict;
        const locked = ZenKeyboardShortcuts.isConflictLocked(win, id);

        if (!byAction.has(action)) {
          byAction.set(action, {
            action,
            zen_id: id,
            chords: chord ? [chord] : [],
            conflict,
            locked: Boolean(locked),
          });
        } else if (chord && !byAction.get(action).chords.includes(chord)) {
          byAction.get(action).chords.push(chord);
        }
      }
    }
    return Array.from(byAction.values());
  }

  function listDialogs(win) {
    const out = [];
    // Check subdialogs, tab modals, and common dialog windows
    const wins = win ? [win] : getBrowserWindows();
    for (const w of wins) {
      const box = w.gDialogBox;
      if (box && box.isOpen && box._dialog) {
        const d = box._dialog;
        out.push({
          id: `subdialog-${getWindowId(w)}`,
          kind: "other",
          title: d._frame?.contentDocument?.title || "",
        });
      }
      // Check file picker / popupnotification (e.g. extension install)
      const popupNotif = w.document.getElementById("notification-popup");
      if (popupNotif && popupNotif.state === "open") {
        for (const notif of Array.from(popupNotif.children)) {
          const id = notif.getAttribute("popupid") || notif.id || "notif";
          const kind = id.includes("addon") ? "extension-install" : "other";
          out.push({ id, kind, title: notif.getAttribute("label") || "" });
        }
      }
    }
    // Check top-level modal dialog windows (e.g. Save Page file dialog / commonDialog)
    for (const dw of Services.wm.getEnumerator(null)) {
      if (dw.closed) continue;
      const wtype = dw.document?.documentElement?.getAttribute("windowtype") || "";
      if (wtype && wtype !== "navigator:browser" && wtype !== "navigator:geckoview") {
        const href = dw.location?.href || "";
        let kind = "other";
        if (href.includes("commonDialog")) kind = "confirm";
        out.push({
          id: `win-${dw.docShell.outerWindowID}`,
          kind,
          title: dw.document?.title || wtype,
        });
      }
    }
    return out;
  }

  async function waitFrames(win, count = 2) {
    for (let i = 0; i < count; i++) {
      await new Promise((r) => win.requestAnimationFrame(r));
    }
  }

  async function dispatch(cmd, args = {}) {
    switch (cmd) {
      case "hello": {
        const ver = Services.appinfo.version;
        if (ver !== "1.26b") {
          throw new ShimError("internal", `Expected Zen version 1.26b, got ${ver}`);
        }
        return {
          protocol: 1,
          product: Services.appinfo.name,
          version: ver,
          engine: {
            version: Services.appinfo.platformVersion,
            commit: Services.appinfo.appBuildID,
          },
          os: Services.appinfo.OS.toLowerCase(),
          arch: Services.appinfo.XPCOMABI,
          implemented: [
            "hello", "app.quit", "pref.set", "session.status", "events.subscribe",
            "window.list", "window.new", "window.focus", "window.close",
            "sidebar.tree", "tab.get", "ui.state", "ui.layout", "shortcuts.list",
            "extensions.list", "dialog.list", "page.nonce.get",
            "tab.open", "tab.navigate", "tab.activate", "tab.close", "tab.set_kind", "tab.move",
            "space.create", "space.activate", "folder.create", "folder.set_collapsed",
            "split.create", "container.create", "page.nonce.set", "page.eval",
            "input.key", "input.type", "input.click", "command.run",
            "extensions.load_unpacked", "extensions.install_from_store", "extensions.open_popup",
            "dialog.respond", "capture.window",
          ],
        };
      }

      case "app.quit": {
        window.setTimeout(() => {
          Services.startup.quit(Ci.nsIAppStartup.eAttemptQuit);
        }, 50);
        return { quit: true };
      }

      case "_meta.save_seq": {
        return { save_seq: STATE.saveSeq };
      }

      case "_meta.set_raw_pref": {
        const { name, value } = args;
        if (typeof value === "boolean") {
          Services.prefs.setBoolPref(name, value);
        } else if (typeof value === "number") {
          Services.prefs.setIntPref(name, Math.trunc(value));
        } else if (typeof value === "string") {
          Services.prefs.setStringPref(name, value);
        } else {
          throw new ShimError("invalid_args", `Unsupported pref type for ${name}`);
        }
        Services.prefs.savePrefFile(null);
        await waitFrames(window, 2);
        return { name, value };
      }

      case "_meta.set_perturbation": {
        STATE.perturbations[args.name] = args.value;
        return { name: args.name, value: args.value };
      }

      case "_meta.get_click_point": {
        const win = findWindow(args.window);
        const target = args.target;
        if (!target || typeof target !== "object") {
          throw new ShimError("invalid_args", "target object required");
        }
        let el = null;
        if (target.surface === "sidebar") {
          const { tab } = findTab(target.tab, args.window);
          if (
            STATE.perturbations.reject_essential_and_split_activation &&
            (tab.hasAttribute("zen-essential") || tab.splitView)
          ) {
            throw new ShimError("rejected", "Perturbation: essential/split click rejected", {
              reason: "perturbation-unified-selection",
            });
          }
          el = tab;
        } else if (target.surface === "pane") {
          const { tab } = findTab(target.tab, args.window);
          if (
            STATE.perturbations.reject_essential_and_split_activation &&
            (tab.hasAttribute("zen-essential") || tab.splitView)
          ) {
            throw new ShimError("rejected", "Perturbation: essential/split pane click rejected", {
              reason: "perturbation-unified-selection",
            });
          }
          const panel = tab.linkedPanel ? win.document.getElementById(tab.linkedPanel) : null;
          el = panel || tab.linkedBrowser?.closest(".browserSidebarContainer");
        } else {
          throw new ShimError("invalid_args", `Unsupported chrome surface ${target.surface}`);
        }
        if (!el || !isElementVisible(win, el)) {
          throw new ShimError("not_visible", "Click target is not visible", { target });
        }
        const r = el.getBoundingClientRect();
        return {
          x: Math.round(r.x + r.width / 2),
          y: Math.round(r.y + r.height / 2),
          win_handle: getWindowId(win),
        };
      }

      case "_meta.get_tab_browser_info": {
        const { win, tab } = findTab(args.tab, args.window ?? null);
        const live = findLiveCopy(ensureTabId(tab), win, tab);
        if (!isTabLoaded(live.tab)) {
          throw new ShimError("not_loaded", `Tab ${args.tab} is unloaded`, { tab: args.tab });
        }
        const b = live.tab.linkedBrowser;
        return {
          window_id: getWindowId(live.win),
          browsing_context_id: b.browsingContext ? b.browsingContext.id : null,
          url: b.currentURI ? b.currentURI.spec : "",
          selected_tab_id: ensureTabId(live.win.gBrowser.selectedTab),
        };
      }

      case "_meta.eval_in_tab": {
        // Evaluate JS in a tab's page without switching gBrowser.selectedTab (Rule 3).
        const { win, tab } = findTab(args.tab, args.window ?? null);
        const live = findLiveCopy(ensureTabId(tab), win, tab);
        if (!isTabLoaded(live.tab)) {
          throw new ShimError("not_loaded", `Tab ${args.tab} is unloaded`, { tab: args.tab });
        }
        const selectedBefore = live.win.gBrowser.selectedTab;
        const browser = live.tab.linkedBrowser;
        const bc = browser.browsingContext;
        if (!bc) {
          throw new ShimError("not_loaded", `Tab ${args.tab} has no browsingContext`, {
            tab: args.tab,
          });
        }
        // Use SpecialPowers-free frame script on browser.messageManager so selectedTab NEVER changes.
        const reqId = `open-eval-${Date.now()}-${Math.random()}`;
        const jsSource = String(args.js);
        const result = await new Promise((resolve, reject) => {
          const timer = live.win.setTimeout(() => {
            mm.removeMessageListener("OpenE2E:EvalResult", listener);
            reject(new ShimError("timeout", "Timed out waiting for page eval", { what: "page.eval" }));
          }, 15000);
          const mm = browser.messageManager;
          const listener = {
            receiveMessage(msg) {
              if (msg.data?.reqId !== reqId) return;
              live.win.clearTimeout(timer);
              mm.removeMessageListener("OpenE2E:EvalResult", listener);
              if (msg.data.ok) {
                resolve(msg.data.value);
              } else {
                reject(new ShimError("internal", `page.eval error: ${msg.data.error}`));
              }
            },
          };
          mm.addMessageListener("OpenE2E:EvalResult", listener);
          const frameScript = `
            (function() {
              try {
                const win = content;
                const doc = content.document;
                const fn = new win.Function("window", "document", ${JSON.stringify(
                  "return (" + jsSource + ");"
                )});
                const val = fn(win, doc);
                sendAsyncMessage("OpenE2E:EvalResult", {
                  reqId: ${JSON.stringify(reqId)},
                  ok: true,
                  value: val === undefined ? null : JSON.parse(JSON.stringify(val)),
                });
              } catch (e) {
                sendAsyncMessage("OpenE2E:EvalResult", {
                  reqId: ${JSON.stringify(reqId)},
                  ok: false,
                  error: e ? String(e.message || e) : "unknown error",
                });
              }
            })();
          `;
          mm.loadFrameScript(
            "data:application/javascript;charset=utf-8," + encodeURIComponent(frameScript),
            false
          );
        });
        if (live.win.gBrowser.selectedTab !== selectedBefore) {
          throw new ShimError(
            "internal",
            "page.eval unexpectedly changed gBrowser.selectedTab"
          );
        }
        return result;
      }

      case "_meta.eval_in_popup": {
        const browser = STATE.popupBrowsers.get(args.popup);
        if (!browser || !browser.isConnected) {
          throw new ShimError("no_such_element", `Popup ${args.popup} is not open`, {
            popup: args.popup,
          });
        }
        const jsSource = String(args.js);
        const reqId = `open-popup-eval-${Date.now()}-${Math.random()}`;
        const result = await new Promise((resolve, reject) => {
          const timer = window.setTimeout(() => {
            mm.removeMessageListener("OpenE2E:PopupEvalResult", listener);
            reject(new ShimError("timeout", "Timed out waiting for popup eval", { what: "popup.eval" }));
          }, 15000);
          const mm = browser.messageManager;
          const listener = {
            receiveMessage(msg) {
              if (msg.data?.reqId !== reqId) return;
              window.clearTimeout(timer);
              mm.removeMessageListener("OpenE2E:PopupEvalResult", listener);
              if (msg.data.ok) {
                resolve(msg.data.value);
              } else {
                reject(new ShimError("internal", `popup eval error: ${msg.data.error}`));
              }
            },
          };
          mm.addMessageListener("OpenE2E:PopupEvalResult", listener);
          const frameScript = `
            (async function() {
              try {
                const win = Cu.waiveXrays(content);
                const document = win.document;
                const window = win;
                const location = win.location;
                const browser = win.browser;
                const chrome = win.chrome;
                const val = await (async () => { ${jsSource} })();
                sendAsyncMessage("OpenE2E:PopupEvalResult", {
                  reqId: ${JSON.stringify(reqId)},
                  ok: true,
                  value: val === undefined ? null : JSON.parse(JSON.stringify(val)),
                });
              } catch (e) {
                sendAsyncMessage("OpenE2E:PopupEvalResult", {
                  reqId: ${JSON.stringify(reqId)},
                  ok: false,
                  error: e ? String(e.message || e) : "unknown error",
                });
              }
            })();
          `;
          mm.loadFrameScript(
            "data:application/javascript;charset=utf-8," + encodeURIComponent(frameScript),
            false
          );
        });
        return result;
      }

      case "pref.set": {
        const { name, value } = args;
        if (typeof name !== "string") {
          throw new ShimError("invalid_args", "pref name must be a string");
        }
        if (name.startsWith("shortcuts.conflict.")) {
          const action = name.slice("shortcuts.conflict.".length);
          const keyId = actionToZenKeyId(action);
          const zenVal = value === "browser" ? "zen" : value;
          if (!["zen", "website", "ask"].includes(zenVal)) {
            throw new ShimError("invalid_args", `Invalid conflict value ${value}`);
          }
          ZenKeyboardShortcuts.setConflict(keyId, zenVal);
          for (const w of getBrowserWindows()) {
            const keyEl = w.document.getElementById(keyId);
            if (keyEl) {
              keyEl.setAttribute("zen-website-conflict", zenVal);
            }
          }
          Services.prefs.savePrefFile(null);
          return { name, value };
        }
        const spec = PREF_MAP[name];
        if (!spec) {
          throw new ShimError("invalid_args", `Unknown protocol pref: ${name}`, { name });
        }
        if (spec.type === "string") {
          Services.prefs.setStringPref(spec.zen, String(value));
        } else if (spec.type === "bool") {
          Services.prefs.setBoolPref(spec.zen, Boolean(value));
        }
        Services.prefs.savePrefFile(null);
        return { name, value };
      }

      case "events.subscribe": {
        return { subscribed: args.names || [] };
      }

      case "window.list": {
        return getBrowserWindows().map((win) => {
          const root = win.document.documentElement;
          const kind = root.hasAttribute("zen-little-window")
            ? "little"
            : !win.toolbar.visible
              ? "popup"
              : "normal";
          const sel = win.gBrowser.selectedTab;
          return {
            id: getWindowId(win),
            kind,
            synced: !root.hasAttribute("zen-unsynced-window"),
            focused: Services.focus.activeWindow === win,
            active_space: win.gZenWorkspaces?.activeWorkspace || null,
            active_tab: isRealTab(sel) ? ensureTabId(sel) : null,
            bounds: {
              x: win.screenX,
              y: win.screenY,
              width: win.outerWidth,
              height: win.outerHeight,
            },
          };
        });
      }

      case "window.new": {
        const synced = args.synced !== undefined ? Boolean(args.synced) : true;
        const before = new Set(getBrowserWindows());
        const newWinPromise = new Promise((resolve, reject) => {
          const timer = window.setTimeout(() => {
            Services.obs.removeObserver(obs, "browser-delayed-startup-finished");
            reject(new ShimError("timeout", "Timed out waiting for new window", { what: "window.new" }));
          }, 20000);
          const obs = {
            observe(subject) {
              if (!before.has(subject)) {
                window.clearTimeout(timer);
                Services.obs.removeObserver(obs, "browser-delayed-startup-finished");
                resolve(subject);
              }
            },
          };
          Services.obs.addObserver(obs, "browser-delayed-startup-finished");
        });

        if (synced) {
          window.OpenBrowserWindow();
        } else {
          const cmdEl = window.document.getElementById("cmd_zenNewNavigatorUnsynced");
          if (!cmdEl) {
            throw new ShimError("internal", "cmd_zenNewNavigatorUnsynced not found");
          }
          cmdEl.doCommand();
        }

        const newWin = await newWinPromise;
        if (newWin.gZenWorkspaces?.promiseInitialized) {
          await newWin.gZenWorkspaces.promiseInitialized;
        }
        await waitFrames(newWin, 3);
        return { window: getWindowId(newWin) };
      }

      case "window.focus": {
        const win = findWindow(args.window);
        win.focus();
        if (win.gBrowser.selectedBrowser) {
          win.gBrowser.selectedBrowser.focus();
        }
        await waitFrames(win, 2);
        return { window: getWindowId(win) };
      }

      case "window.close": {
        const win = findWindow(args.window);
        const closedPromise = new Promise((resolve, reject) => {
          const timer = window.setTimeout(() => {
            Services.obs.removeObserver(obs, "domwindowclosed");
            reject(new ShimError("timeout", "Timed out closing window", { what: "window.close" }));
          }, 15000);
          const obs = {
            observe(subject) {
              if (subject === win) {
                window.clearTimeout(timer);
                Services.obs.removeObserver(obs, "domwindowclosed");
                resolve();
              }
            },
          };
          Services.obs.addObserver(obs, "domwindowclosed");
        });
        if (typeof win.BrowserCommands?.tryToCloseWindow === "function") {
          win.BrowserCommands.tryToCloseWindow();
        } else {
          win.close();
        }
        await closedPromise;
        await waitFrames(window, 3);
        return { closed: args.window };
      }

      case "sidebar.tree": {
        const win = findWindow(args.window);
        return buildSidebarTree(win);
      }

      case "tab.get": {
        const { win, tab } = findTab(args.tab, args.window ?? null);
        return serializeTab(win, tab, Boolean(args.history));
      }

      case "ui.state": {
        const win = findWindow(args.window);
        return buildUiState(win);
      }

      case "ui.layout": {
        const win = findWindow(args.window);
        return buildUiLayout(win);
      }

      case "shortcuts.list": {
        const win = args.window ? findWindow(args.window) : getBrowserWindows()[0];
        return listShortcuts(win);
      }

      case "extensions.list": {
        const addons = await AddonManager.getAddonsByTypes(["extension"]);
        const win = getBrowserWindows()[0];
        const out = [];
        for (const addon of addons) {
          if (addon.isSystem || addon.isBuiltin || addon.hidden) continue;
          if (addon.id && addon.id.endsWith("@mozilla.org")) continue;
          const policy = win.WebExtensionPolicy?.getByID(addon.id);
          const action = policy ? win.gUnifiedExtensions?.browserActionFor(policy) : null;
          out.push({
            id: addon.id,
            name: addon.name || "",
            version: addon.version || "",
            enabled: Boolean(addon.isActive),
            source: addon.temporarilyInstalled ? "unpacked" : "store",
            has_action: Boolean(action),
          });
        }
        return out;
      }

      case "dialog.list": {
        const win = args.window !== undefined && args.window !== null ? findWindow(args.window) : null;
        return listDialogs(win);
      }

      case "dialog.respond": {
        const { dialog, button } = args;
        for (const w of getBrowserWindows()) {
          const popupNotif = w.document.getElementById("notification-popup");
          if (popupNotif && popupNotif.state === "open") {
            for (const notif of Array.from(popupNotif.children)) {
              const id = notif.getAttribute("popupid") || notif.id || "notif";
              if (id === dialog) {
                const btn = button === "accept" ? notif.button : notif.secondaryButton;
                if (btn) {
                  btn.click();
                  await waitFrames(w, 2);
                  return { dialog, button };
                }
              }
            }
          }
        }
        throw new ShimError("no_such_dialog", `No open dialog ${dialog}`, { dialog });
      }

      case "tab.open": {
        const win = findWindow(args.window);
        const url = args.url;
        if (!url) throw new ShimError("invalid_args", "url is required");
        const foreground = args.foreground !== undefined ? Boolean(args.foreground) : true;
        const userContextId = args.container ? parseInt(String(args.container), 10) : 0;
        const tab = win.gBrowser.addTrustedTab(url, {
          skipAnimation: true,
          userContextId,
          inBackground: !foreground,
        });
        // Wait for ZenWindowSync.on_TabOpen to assign tab.id and replicate to synced windows
        // before reading/ensuring tab.id.
        await waitFrames(win, 2);
        if (args.space) {
          const wsExists = win.gZenWorkspaces.getWorkspaces().some((w) => w.uuid === args.space);
          if (!wsExists) {
            throw new ShimError("no_such_space", `No space ${args.space}`, { space: args.space });
          }
          win.gZenWorkspaces.moveTabToWorkspace(tab, args.space);
        }
        if (foreground) {
          if (args.space && args.space !== win.gZenWorkspaces.activeWorkspace) {
            await win.gZenWorkspaces.changeWorkspaceWithID(args.space);
          }
          win.gBrowser.selectedTab = tab;
        }
        await waitFrames(win, 2);
        const tabId = ensureTabId(tab);
        return { tab: tabId };
      }

      case "tab.navigate": {
        const { win, tab } = findTab(args.tab, args.window ?? null);
        const live = findLiveCopy(ensureTabId(tab), win, tab);
        const url = args.url;
        if (!url) throw new ShimError("invalid_args", "url is required");
        const browser = live.tab.linkedBrowser;
        browser.loadURI(Services.io.newURI(url), {
          triggeringPrincipal: Services.scriptSecurityManager.getSystemPrincipal(),
        });
        await waitFrames(live.win, 2);
        return { tab: ensureTabId(live.tab), url };
      }

      case "tab.activate": {
        const { win, tab } = findTab(args.tab, args.window);
        if (
          STATE.perturbations.reject_essential_and_split_activation &&
          (tab.hasAttribute("zen-essential") || tab.splitView)
        ) {
          throw new ShimError("rejected", "Perturbation: essential/split activation rejected", {
            reason: "perturbation-unified-selection",
          });
        }
        const wsId = tab.getAttribute("zen-workspace-id");
        if (
          wsId &&
          !tab.hasAttribute("zen-essential") &&
          wsId !== win.gZenWorkspaces.activeWorkspace
        ) {
          await win.gZenWorkspaces.changeWorkspaceWithID(wsId);
        }
        win.gBrowser.selectedTab = tab;
        await waitFrames(win, 3);
        return { tab: ensureTabId(tab), window: getWindowId(win) };
      }

      case "tab.close": {
        const { win, tab } = findTab(args.tab, args.window ?? null);
        if (tab.pinned) {
          const fakeEvent = {
            stopPropagation() {},
            preventDefault() {},
          };
          await win.gZenPinnedTabManager.onCloseTabShortcut(fakeEvent, tab);
        } else {
          win.gBrowser.removeTab(tab, { animate: false });
        }
        await waitFrames(win, 3);
        return { tab: args.tab };
      }

      case "tab.set_kind": {
        const { win, tab } = findTab(args.tab, args.window ?? null);
        const kind = args.kind;
        if (!["normal", "pinned", "essential"].includes(kind)) {
          throw new ShimError("invalid_args", `Invalid tab kind: ${kind}`);
        }
        if (kind === "pinned") {
          if (tab.hasAttribute("zen-essential")) {
            win.gZenPinnedTabManager.removeEssentials(tab, false);
          }
          if (!tab.pinned) {
            win.gBrowser.pinTab(tab);
          }
          // Wait briefly for _zenPinnedInitialState to be populated asynchronously if needed
          const deadline = Date.now() + 3000;
          while (!tab._zenPinnedInitialState && Date.now() < deadline) {
            await new Promise((r) => win.setTimeout(r, 25));
          }
        } else if (kind === "essential") {
          if (tab.splitView) {
            throw new ShimError("rejected", "Cannot add split tab to Essentials", {
              reason: "split-tab",
            });
          }
          const ok = win.gZenPinnedTabManager.addToEssentials(tab);
          if (!ok || !tab.hasAttribute("zen-essential")) {
            throw new ShimError("rejected", "Zen refused adding tab to Essentials", {
              reason: "essentials-refused",
            });
          }
        } else if (kind === "normal") {
          if (tab.hasAttribute("zen-essential")) {
            win.gZenPinnedTabManager.removeEssentials(tab, true);
          } else if (tab.pinned) {
            win.gBrowser.unpinTab(tab);
          }
        }
        await waitFrames(win, 3);
        return { tab: ensureTabId(tab), kind: serializeTab(win, tab).kind };
      }

      case "tab.move": {
        const { win, tab } = findTab(args.tab, args.window ?? null);
        const targetSpace = args.space;
        if (!targetSpace) {
          throw new ShimError("invalid_args", "space is required");
        }
        const wsExists = win.gZenWorkspaces.getWorkspaces().some((w) => w.uuid === targetSpace);
        if (!wsExists) {
          throw new ShimError("no_such_space", `No space ${targetSpace}`, { space: targetSpace });
        }
        win.gZenWorkspaces.moveTabToWorkspace(tab, targetSpace);
        await waitFrames(win, 2);
        return { tab: ensureTabId(tab), space: targetSpace };
      }

      case "space.create": {
        const win = findWindow(args.window);
        const name = args.name;
        if (!name) throw new ShimError("invalid_args", "name is required");
        const icon = args.icon || undefined;
        const containerTabId = args.container ? parseInt(String(args.container), 10) : 0;
        const ws = await win.gZenWorkspaces.createAndSaveWorkspace(
          name,
          icon,
          true,
          containerTabId
        );
        if (!ws || !ws.uuid) {
          throw new ShimError("internal", "createAndSaveWorkspace returned null");
        }
        // Ensure workspace DOM container exists when dontChange=true
        if (!win.gZenWorkspaces.workspaceElement(ws.uuid)) {
          await win.gZenWorkspaces._propagateWorkspaceData();
        }
        await waitFrames(win, 3);
        return { space: ws.uuid };
      }

      case "space.activate": {
        const win = findWindow(args.window);
        const ws = win.gZenWorkspaces.getWorkspaces().find((w) => w.uuid === args.space);
        if (!ws) {
          throw new ShimError("no_such_space", `No space ${args.space}`, { space: args.space });
        }
        await win.gZenWorkspaces.changeWorkspace(ws);
        await waitFrames(win, 3);
        return { space: ws.uuid };
      }

      case "folder.create": {
        const tabIds = args.tabs;
        const name = args.name;
        if (!Array.isArray(tabIds) || !name) {
          throw new ShimError("invalid_args", "tabs array and name are required");
        }
        const resolved = tabIds.map((tid) => findTab(tid, args.window ?? null));
        const win = resolved.length > 0 ? resolved[0].win : findWindow(args.window);
        const tabs = resolved.map((r) => r.tab);
        const options = {
          label: name,
          renameFolder: false,
        };
        if (args.parent) {
          const parentFolder = win.document.getElementById(args.parent);
          if (!parentFolder || !parentFolder.isZenFolder) {
            throw new ShimError("no_such_folder", `No folder ${args.parent}`, {
              folder: args.parent,
            });
          }
          options.insertAfter = parentFolder.groupContainer.lastElementChild;
        }
        const folder = win.gZenFolders.createFolder(tabs, options);
        if (!folder || !folder.id) {
          throw new ShimError("internal", "gZenFolders.createFolder returned null");
        }
        await waitFrames(win, 3);
        return { folder: folder.id };
      }

      case "folder.set_collapsed": {
        const folderId = args.folder;
        const collapsed = Boolean(args.collapsed);
        let folder = null;
        let win = null;
        for (const w of getBrowserWindows()) {
          const el = w.document.getElementById(folderId);
          if (el && el.isZenFolder) {
            folder = el;
            win = w;
            break;
          }
        }
        if (!folder) {
          throw new ShimError("no_such_folder", `No folder ${folderId}`, { folder: folderId });
        }
        folder.collapsed = collapsed;
        await waitFrames(win, 4);
        return { folder: folderId, collapsed: Boolean(folder.collapsed) };
      }

      case "split.create": {
        const tabIds = args.tabs;
        const layout = args.layout || "vsep";
        if (!Array.isArray(tabIds) || tabIds.length < 2) {
          throw new ShimError("invalid_args", "tabs array of length >= 2 required");
        }
        const resolved = tabIds.map((tid) => findTab(tid, args.window ?? null));
        const win = resolved[0].win;
        const tabs = resolved.map((r) => r.tab);
        const splitter = win.gZenViewSplitter;

        // If tabs exceed MAX_TABS and include an existing split tab, invoke Zen's
        // existing-group extension path (splitTabs([existingTab, ...newTabs], layout))
        // so Zen's real zen-split-view-limit-toast fires (ZenViewSplitter.mjs:1562).
        let callTabs = tabs;
        if (tabs.length > splitter.MAX_TABS) {
          const existing = tabs.find((t) => t.splitView);
          if (existing) {
            const grp = splitter._data.find((g) => g.tabs.includes(existing));
            const extras = tabs.filter((t) => !grp || !grp.tabs.includes(t));
            if (extras.length > 0 && 1 + extras.length <= splitter.MAX_TABS) {
              callTabs = [existing, ...extras];
            }
          }
        }

        const group = splitter.splitTabs(callTabs, layout);
        await waitFrames(win, 4);
        if (!group) {
          const reason =
            tabs.length > splitter.MAX_TABS ? "split-limit" : "split-refused";
          throw new ShimError("rejected", `Zen refused split (${reason})`, { reason });
        }
        const info = getSplitInfoForTab(win, group.tabs[0]);
        return { split: info ? info.id : `split-${splitter._data.indexOf(group)}` };
      }

      case "container.create": {
        const name = args.name;
        if (!name) throw new ShimError("invalid_args", "name is required");
        const identity = ContextualIdentityService.create(name, "fingerprint", "blue");
        return { container: String(identity.userContextId) };
      }

      case "command.run": {
        const win = findWindow(args.window);
        const action = args.action;
        const cmdId = ACTION_TO_ZEN_COMMAND[action] || action;
        const cmdEl = win.document.getElementById(cmdId);
        if (!cmdEl) {
          throw new ShimError("invalid_args", `Unknown command for action ${action} (${cmdId})`, {
            action,
          });
        }
        cmdEl.doCommand();
        await waitFrames(win, 4);
        return { action, command: cmdId };
      }

      case "extensions.load_unpacked": {
        const dirPath = args.path;
        if (!dirPath) throw new ShimError("invalid_args", "path is required");
        const file = Cc["@mozilla.org/file/local;1"].createInstance(Ci.nsIFile);
        file.initWithPath(dirPath);
        const addon = await AddonManager.installTemporaryAddon(file);
        return { id: addon.id };
      }

      case "extensions.install_from_store": {
        // On Zen reference, args.amo_xpi_url is passed by backend_zen (P0-05 AMO mapping).
        const xpiUrl = args.amo_xpi_url;
        if (!xpiUrl) {
          throw new ShimError("not_implemented", "Chrome Web Store install requires Open Desktop");
        }
        const install = await AddonManager.getInstallForURL(xpiUrl);
        await install.install();
        const addon = install.addon;
        if (!addon) {
          throw new ShimError("internal", "AMO install completed without addon object");
        }
        // Wait for WebExtensionPolicy to become active
        const deadline = Date.now() + 15000;
        while (!window.WebExtensionPolicy.getByID(addon.id) && Date.now() < deadline) {
          await new Promise((r) => window.setTimeout(r, 100));
        }
        return { dialog: null, id: addon.id };
      }

      case "extensions.open_popup": {
        const win = findWindow(args.window);
        const extId = args.id;
        const policy = win.WebExtensionPolicy.getByID(extId);
        if (!policy) {
          throw new ShimError("no_such_extension", `No extension ${extId}`, { id: extId });
        }
        const action = win.gUnifiedExtensions.browserActionFor(policy);
        if (!action) {
          throw new ShimError("rejected", `Extension ${extId} has no browser action`, {
            reason: "no-action",
          });
        }
        action.triggerAction(win);
        // Wait for the extension popup <browser> to connect and load moz-extension://
        const deadline = Date.now() + 15000;
        let popupBrowser = null;
        while (Date.now() < deadline) {
          const browsers = Array.from(win.document.querySelectorAll("browser.webextension-popup-browser"));
          const found = browsers.find((b) => {
            const spec = b.currentURI?.spec || "";
            const loading = b.webProgress?.isLoadingDocument;
            return spec.startsWith("moz-extension://") && !loading;
          });
          if (found) {
            popupBrowser = found;
            break;
          }
          await new Promise((r) => win.setTimeout(r, 100));
        }
        if (!popupBrowser) {
          throw new ShimError("timeout", "Timed out waiting for extension popup browser", {
            what: "extensions.open_popup",
          });
        }
        await waitFrames(win, 4);
        const popupId = `popup-${STATE.nextPopupId++}`;
        STATE.popupBrowsers.set(popupId, popupBrowser);
        return { popup: popupId };
      }

      default:
        throw new ShimError("unknown_command", `Unknown command: ${cmd}`, { cmd });
    }
  }

  window.__openZenShim = {
    async call(cmd, args) {
      try {
        const result = await dispatch(cmd, args || {});
        return { ok: true, result };
      } catch (err) {
        if (err instanceof ShimError) {
          return {
            ok: false,
            error: {
              code: err.code,
              message: err.message,
              data: err.data || {},
            },
          };
        }
        return {
          ok: false,
          error: {
            code: "internal",
            message: err ? String(err.message || err) : String(err),
            data: { stack: err && err.stack ? String(err.stack) : "" },
          },
        };
      }
    },
  };

  return window.__openZenShim;
})();
