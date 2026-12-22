/* Protocol v1 test extension background script (PROTOCOL.md §10). */

const api = typeof browser !== "undefined" ? browser : chrome;

let ws = null;
let config = null;
let events = [];

function serializeTab(t) {
  return {
    id: t.id,
    windowId: t.windowId,
    url: t.url || "",
    active: Boolean(t.active),
    pinned: Boolean(t.pinned),
    index: t.index,
  };
}

api.action.onClicked.addListener(tab => {
  events.push({type: "action", url: tab.url});
});

api.tabs.onActivated.addListener((info) => {
  events.push({ type: "onActivated", tabId: info.tabId, windowId: info.windowId });
});

api.tabs.onCreated.addListener((tab) => {
  events.push({ type: "onCreated", tabId: tab.id, windowId: tab.windowId, url: tab.url || "" });
});

api.tabs.onMoved.addListener((tabId, info) => {
  events.push({ type: "onMoved", tabId, ...info });
});

api.tabs.onUpdated.addListener((tabId, changes) => {
  if ("pinned" in changes) {
    events.push({ type: "onUpdated", tabId, pinned: changes.pinned });
  }
});

api.tabs.onRemoved.addListener((tabId, removeInfo) => {
  events.push({ type: "onRemoved", tabId, windowId: removeInfo.windowId });
});

async function handleQuery(msg) {
  const q = msg.q;
  if (q === "windows") {
    const windows = await api.windows.getAll({ populate: true });
    return windows.map(w => ({ id: w.id, tabs: w.tabs.map(serializeTab) }));
  }
  if (q === "tabs") {
    const tabs = await api.tabs.query({});
    let list = tabs.map(serializeTab);
    if (config && config.drop === "last" && list.length > 0) {
      list = list.slice(0, list.length - 1);
    }
    return list;
  }
  if (q === "valid") {
    const found = await Promise.all(msg.ids.map(id => api.tabs.get(id).then(() => id, () => null)));
    return found.filter(id => id !== null);
  }
  if (q === "active") {
    const filter = { active: true };
    if (msg.windowId !== undefined && msg.windowId !== null) {
      filter.windowId = msg.windowId;
    }
    const tabs = await api.tabs.query(filter);
    return tabs.map(serializeTab);
  }
  if (q === "create") {
    const tab = await api.tabs.create({ url: msg.url });
    return serializeTab(tab);
  }
  if (q === "activate") {
    return serializeTab(await api.tabs.update(msg.id, { active: true }));
  }
  if (q === "pin") {
    return serializeTab(await api.tabs.update(msg.id, { pinned: msg.pinned }));
  }
  if (q === "remove") {
    await api.tabs.remove(msg.id);
    return { removed: msg.id };
  }
  if (q === "move") {
    const moved = await api.tabs.move(msg.id, { index: msg.index });
    const tab = Array.isArray(moved) ? moved[0] : moved;
    return serializeTab(tab);
  }
  if (q === "events") {
    const out = events;
    events = [];
    return out;
  }
  throw new Error("Unknown query: " + q);
}

function connect() {
  if (!config || !config.ws_url) return;
  try {
    ws = new WebSocket(config.ws_url);
  } catch (e) {
    setTimeout(connect, 250);
    return;
  }
  ws.onmessage = async (ev) => {
    let msg;
    try {
      msg = JSON.parse(ev.data);
    } catch {
      return;
    }
    try {
      const result = await handleQuery(msg);
      ws.send(JSON.stringify({ req_id: msg.req_id, ok: true, result }));
    } catch (err) {
      ws.send(
        JSON.stringify({
          req_id: msg.req_id,
          ok: false,
          error: err ? String(err.message || err) : "error",
        })
      );
    }
  };
  ws.onclose = () => {
    ws = null;
    setTimeout(connect, 250);
  };
  ws.onerror = () => {
    try {
      ws.close();
    } catch {}
  };
}

async function init() {
  const resp = await fetch(api.runtime.getURL("config.json"));
  config = await resp.json();
  connect();
}

init();
