// Stands in for the browser side of the setup (panels.cc) in a test page: the
// same questions, choices and rules, with sample data. `calls` keeps what the
// page asked for. ?step=N starts at a question, ?only shows the import that a
// person opens from Settings, ?alone has no other browser, and ?looking is
// still searching for one.
const query = new URLSearchParams(location.search), only = query.has('only');
const STEPS = [
  ['splash', 'Welcome to Open'], ['import', 'Make yourself at home'], ['colors', 'Choose a color for your Space'],
  ['search', 'Choose a search engine'], ['block-ads', 'Block ads and trackers?'], ['essentials', 'Keep your favorites close'],
  ['default-browser', 'Open links here'], ['finish', 'You’re ready to browse'],
];
const ENGINES = ['Google', 'DuckDuckGo', 'Bing', 'Ecosia', 'Yahoo!'];
const STARTERS = ['Obsidian', 'Discord', 'Trello', 'Slack', 'GitHub', 'Tuta', 'Notion', 'Calendar', 'Figma'];
const SOURCES = query.has('alone') || query.has('looking') ? [] :
    [['First browser', 'Personal'], ['First browser', 'Work'], ['Second browser', 'Default']];
const REVIEWED = 2;  // this source has a review before the import
const COUNTS = {spaces: 3, folders: 4, essentials: 6, pins: 12, tabs: 41};

const calls = globalThis.calls = [];
const chosen = {source: null, engine: 0, block: true, essentials: [], accent: '#5ca4e0'};
const parts = {sidebar: true, bookmarks: true, history: true};
let step = Number(query.get('step') ?? 0), stage = '', busy = query.has('looking'), percent = 0, closed = false;
let show = () => {};

const item = (id, label, detail, selected) => ({id: String(id), label, detail, selected});
const section = () => STEPS[step][0];

function items() {
  switch (section()) {
    case 'import':
      return stage ? [] : [
        ...(only ? [] : [item('fresh', 'Start fresh', '', chosen.source === null)]),
        ...SOURCES.map(([label, detail], i) => item(i, label, detail, chosen.source === i)),
      ];
    case 'search':
      return ENGINES.map((label, i) => item(i, label, '', chosen.engine === i));
    case 'block-ads':
      return [item('block', 'Yes, block ads and trackers', '', chosen.block), item('allow', 'No, allow ads and trackers', '', !chosen.block)];
    case 'essentials':
      return STARTERS.map((label, i) => item(i, label, '', chosen.essentials.includes(i)));
    default:
      return [];
  }
}

function payload() {
  const found = {
    sidebar: {...COUNTS, on: parts.sidebar, older: false, splits: 1, containers: 2},
    bookmarks: {on: parts.bookmarks, count: 318},
    history: {on: parts.history, count: 5210},
  };
  const result = {added: {...COUNTS, bookmarks: 318, history: 5210}, present: 2, skipped: [{what: 'tabs without an address', count: 7}]};
  return JSON.stringify({
    only, review: chosen.source === REVIEWED, ...(stage && {stage}),
    ...(stage === 'found' ? found : stage === 'progress' ? {percent} : stage === 'result' ? result : {}),
  });
}

function update() {
  setTimeout(() => show({
    kind: 'welcome', section: section(), title: only ? 'Import from another browser' : STEPS[step][1], query: '', layout: '',
    right: false, customizing: false, closedTabs: false, copied: false, backEnabled: step > 1 && !busy, platform: 'mac',
    accent: chosen.accent, message: only && !busy && !SOURCES.length ? 'No other browser was found on this computer.' : '', busy, intro: false, maxHeight: 0, downloads: [], navigation: [], items: items(),
    payload: section() === 'import' ? payload() : '',
  }), 4);
}

function wait(time, then) {
  busy = true;
  update();
  setTimeout(() => {
    busy = false;
    then();
    update();
  }, time);
}

const remote = {
  observe: update,
  setSolidRects() {},
  dismiss: () => calls.push('dismiss'),
  back() {
    calls.push('back');
    if (stage === 'found') {
      stage = '';
    } else if (!busy && step > 1) {
      step--;
    }
    update();
  },
  activate(id) {
    calls.push('activate ' + id);
    const at = Number(id);
    if (section() === 'import' && stage === 'found') {
      parts[id] = !parts[id];
    } else if (section() === 'import' && !busy) {
      chosen.source = id === 'fresh' ? null : at;
    } else if (section() === 'colors') {
      chosen.accent = '#' + id;
      return;
    } else if (section() === 'search') {
      chosen.engine = at;
    } else if (section() === 'block-ads') {
      chosen.block = id === 'block';
    } else if (section() === 'essentials') {
      chosen.essentials = chosen.essentials.includes(at) ? chosen.essentials.filter(i => i !== at) : [...chosen.essentials, at];
      return;
    }
    update();
  },
  advance(essentials) {
    calls.push(`advance ${section()} ${essentials}`.trim());
    if (busy || closed) {
      return;
    }
    if (section() === 'import' && stage === 'found') {
      stage = 'progress';
      wait(900, () => stage = 'result');
      for (const part of [1, 2]) {
        setTimeout(() => {
          percent = part * 33;
          update();
        }, part * 300);
      }
    } else if (section() === 'import' && chosen.source === REVIEWED && !stage) {
      wait(200, () => stage = 'found');
    } else if (section() === 'import' && chosen.source !== null && !stage) {
      wait(300, () => {
        chosen.source = null;
        step++;
      });
    } else if (step + 1 < STEPS.length) {
      if (section() === 'essentials') {
        chosen.essentials = [...essentials];
      }
      stage = '';
      step++;
      update();
    } else {
      closed = true;
      calls.push('closed');
    }
  },
  async land() {
    calls.push('land');
    await new Promise(resolve => setTimeout(resolve, 1800));
    return {image: globalThis.view ?? null};
  },
};

export class PanelHandler {
  static getRemote() {
    return remote;
  }
}

export class PanelPageCallbackRouter {
  $ = {bindNewPipeAndPassRemote: () => ({})};
  update = {addListener: listener => show = listener};
  readRendered = {addListener: listener => globalThis.readRendered = listener};
}
