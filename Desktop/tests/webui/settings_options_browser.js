// Stands in for the browser side of Settings (panels.cc) in a test page:
// real Downloads, Languages, Startup and policy-lock state with sample data.
// `calls` keeps every command the page sent; `state` exposes the live prefs.
// Query params:
//   ?pane=general|language|...   initial section (default general)
//   ?mac=1                       macOS platform
//   ?win=1                       Windows platform (editable display language)
//   ?policy=1                    policy-locks Startup, Downloads and Language prefs
//   ?file_dialogs=0              AllowFileSelectionDialogs=false policy only
//   ?forced=en-US                comma-separated forced languages (list itself editable)
//   ?langs=en-US,fr              initial intl.accept_languages (may include unsupported codes)
//   ?restore=6                   initial session.restore_on_startup (1, 5, 6)
const query = new URLSearchParams(location.search);
const isMac = query.get('mac') === '1';
const isWin = !isMac && query.get('win') === '1';
const isPolicy = query.get('policy') === '1';
const allowFileDialogs = query.get('file_dialogs') !== '0';

const PANES = [
  ['general', 'General'], ['appearance', 'Appearance'], ['tabs', 'Tabs'],
  ['containers', 'Containers'], ['links', 'Links'], ['search', 'Search'],
  ['integrations', 'Integrations'], ['language', 'Language'],
  ['shortcuts', 'Shortcuts'], ['agents', 'Agents'], ['advanced', 'Advanced'],
];

const AVAILABLE = [
  {code: 'en-US', display_name: 'English (United States)', native_display_name: 'English (United States)', supports_spellcheck: true},
  {code: 'fr', display_name: 'French', native_display_name: 'français', supports_spellcheck: true},
  {code: 'de', display_name: 'German', native_display_name: 'Deutsch', supports_spellcheck: true},
  {code: 'es', display_name: 'Spanish', native_display_name: 'español', supports_spellcheck: true},
  {code: 'ja', display_name: 'Japanese', native_display_name: '日本語', supports_spellcheck: false},
];
const AVAILABLE_BY_CODE = new Map(AVAILABLE.map(lang => [lang.code, lang]));

let section = query.get('pane') || 'general';
let filterQuery = '';
let show = () => {};

const initialLangs = query.has('langs')
    ? query.get('langs').split(',').filter(Boolean)
    : ['en-US', 'fr'];
const initialForced = query.has('forced')
    ? query.get('forced').split(',').filter(Boolean)
    : (isPolicy ? ['en-US'] : []);
const initialRestore = query.has('restore') ? Number(query.get('restore')) : 1;

const calls = globalThis.calls = [];
const state = globalThis.state = {
  mac: isMac,
  win: isWin,
  allowFileDialogs,
  restoreOnStartup: initialRestore,
  chosenDir: '/Users/test/Projects',
  chosenDirName: 'Projects',
  prefs: {
    restore_session: initialRestore === 1 || initialRestore === 6,
    restore_session_managed: isPolicy,
    continue_where_left_off: false,
    check_default_browser: false,
    warn_on_quit: true,
    adblock: true,
    library_enabled: true,
    download_dir: isPolicy ? '/var/managed/downloads' : '/Users/test/Downloads',
    download_dir_name: isPolicy ? 'downloads' : 'Downloads',
    download_dir_managed: isPolicy || !allowFileDialogs,
    download_prompt: isPolicy,
    download_prompt_managed: isPolicy,
    sync_normal_tabs: false,
    sidebar_on_right: false,
    compact: false,
    compact_flash: true,
    show_newtab_vertical: true,
    show_newtab_button_top: false,
    replace_newtab: true,
    open_pinned_in_new_tab: false,
    select_recently_used: false,
    rename_tabs: true,
    archive_hours: 12,
    separate_essentials: false,
    wrap_around: false,
    pinned_close_behavior: 'reset-unload-switch',
    integrations_enabled: false,
    calendar_enabled: false,
    calendar_reminder_minutes: 5,
    github_enabled: false,
    default_external_route: 's1',
    little_shortcut: '',
    glance_modifier: 'alt',
    peek_other_sites: true,
    peek_shift_click: false,
    search_suggest_enabled: true,
    search_suggest_managed: isPolicy,
    site_search_enabled: true,
    window_drag_enabled: true,
    loading_indicator: true,
    gpc_enabled: true,
    protected_media_enabled: true,
    auto_pip: true,
    recommended_perf: true,
    hw_accel_enabled: true,
    app_locale: 'en',
    app_locale_managed: isPolicy,
    preferred_languages_managed: isPolicy,
    spellcheck_enabled: true,
    spellcheck_enabled_managed: isPolicy,
    spellcheck_dictionaries_managed: isPolicy,
    update_automatic: true,
    news_after_update: true,
  },
  acceptLanguages: initialLangs,
  forced: initialForced,
  spellcheck: new Set(initialLangs.filter(c => AVAILABLE_BY_CODE.get(c)?.supports_spellcheck).slice(0, 1)),
  spellcheckForced: isPolicy ? new Set(['en-US']) : new Set(),
  spellcheckBlocked: isPolicy ? new Set(['fr']) : new Set(),
};

function supportedPreferred() {
  const seen = new Set();
  const out = [];
  for (const code of state.acceptLanguages) {
    if (AVAILABLE_BY_CODE.has(code) && !seen.has(code)) {
      seen.add(code);
      out.push(code);
    }
  }
  return out;
}

function spellcheckCodes() {
  const out = [];
  const seen = new Set();
  for (const code of supportedPreferred()) {
    const info = AVAILABLE_BY_CODE.get(code);
    if ((info && info.supports_spellcheck) || state.spellcheckForced.has(code)) {
      seen.add(code);
      out.push(code);
    }
  }
  for (const code of state.spellcheckForced) {
    if (!seen.has(code)) {
      seen.add(code);
      out.push(code);
    }
  }
  return out;
}

function syncSingleSpellcheck(enabled) {
  if (state.mac) return;
  const codes = spellcheckCodes();
  if (codes.length !== 1) return;
  const single = codes[0];
  if (state.prefs.spellcheck_dictionaries_managed ||
      state.spellcheckForced.has(single) ||
      state.spellcheckBlocked.has(single)) {
    return;
  }
  if (enabled) {
    state.spellcheck.add(single);
  } else {
    state.spellcheck.delete(single);
  }
}

function buildLanguages() {
  const preferred = supportedPreferred().map(code => {
    const info = AVAILABLE_BY_CODE.get(code);
    const scForced = state.spellcheckForced.has(code);
    const scBlocked = state.spellcheckBlocked.has(code);
    return {
      code,
      display_name: info.display_name,
      native_display_name: info.native_display_name,
      forced: state.forced.includes(code),
      supports_spellcheck: info.supports_spellcheck,
      spellcheck_enabled: scForced ? true : scBlocked ? false : state.spellcheck.has(code),
      spellcheck_managed: state.prefs.spellcheck_dictionaries_managed || scForced || scBlocked,
      spellcheck_forced: scForced,
      spellcheck_blocked: scBlocked,
    };
  });
  return {preferred, available: AVAILABLE, spellcheck_extra: []};
}

function buildPayload() {
  return JSON.stringify({
    mac: state.mac,
    linux: !state.mac && !state.win,
    win: state.win,
    app_version: '1.0.0',
    engine_version: 'Chromium 160.0.8195.19',
    updates_supported: true,
    update_problem: '',
    is_default_browser: false,
    containers_enabled: true,
    sidebar_expanded: true,
    use_single_toolbar: true,
    layout: 'single',
    protected_media: {supported: true, enabled: true, state: 'ready', progress: 0, error: ''},
    prefs: {
      ...state.prefs,
      restore_session: state.restoreOnStartup === 1 || state.restoreOnStartup === 6,
      download_dir_managed: isPolicy || !state.allowFileDialogs,
    },
    display_language: 'English (United States)',
    languages: buildLanguages(),
    containers: [{id: 'c1', name: 'Work', color: 'blue', icon: 'briefcase', tab_count: 2}],
    agents: {asks: true, list: []},
    search_engines: [
      {id: 'e1', name: 'DuckDuckGo', keyword: '@ddg', url: 'https://duckduckgo.com/?q=%s', is_default: true, is_builtin: true, active: true},
    ],
    locales: [
      {code: 'en', name: 'English'},
      {code: 'fr', name: 'Français'},
      {code: 'de', name: 'Deutsch'},
    ],
    shortcuts: [
      {action: 'key_reload', title: 'Reload', category: 'Navigation', chord: 'Accel+R', display_chord: 'Cmd+R', default_chord: 'Cmd+R', conflict: 'website', locked: false, customized: false},
      {action: 'rename-tab', title: 'Rename Tab', category: 'Tabs & Windows', chord: '', display_chord: '', default_chord: '', conflict: 'ask', locked: false, customized: false},
    ],
    spaces: [{id: 's1', name: 'Personal', icon: '🌤️'}],
  });
}

function update() {
  setTimeout(() => show({
    kind: 'settings',
    section,
    title: 'Settings',
    query: filterQuery,
    layout: 'single',
    right: false,
    customizing: false,
    closedTabs: false,
    copied: false,
    backEnabled: false,
    platform: state.mac ? 'mac' : state.win ? 'win' : 'linux',
    accent: '',
    message: '',
    busy: false,
    intro: false,
    maxHeight: 0,
    titlebarHeight: state.mac ? 28 : 0,
    downloads: [],
    navigation: PANES.map(([id, label]) => ({id, label, detail: '', selected: id === section})),
    items: [],
    payload: buildPayload(),
  }), 0);
}

const MANAGED_MAP = {
  restore_session: 'restore_session_managed',
  download_dir: 'download_dir_managed',
  download_prompt: 'download_prompt_managed',
  app_locale: 'app_locale_managed',
  spellcheck_enabled: 'spellcheck_enabled_managed',
  search_suggest_enabled: 'search_suggest_managed',
};

const remote = {
  observe: update,
  dismiss: () => calls.push('dismiss'),
  selectSection(id) {
    calls.push('section:' + id);
    section = id;
    update();
  },
  filter(q) {
    filterQuery = q;
    update();
  },
  activate(id) {
    calls.push('activate:' + id);
  },
  async command(name, rawArgs) {
    const args = rawArgs ? JSON.parse(rawArgs) : {};
    calls.push(`${name}:${JSON.stringify(args)}`);
    if (name === 'settings.set_pref') {
      const key = args.key;
      if (key === 'app_locale' && !state.win) {
        return {result: JSON.stringify({ok: false, error: 'unsupported-on-platform'})};
      }
      const managedKey = MANAGED_MAP[key];
      if (managedKey && state.prefs[managedKey]) {
        return {result: JSON.stringify({ok: false, error: 'managed-by-policy'})};
      }
      if (key === 'restore_session') {
        state.restoreOnStartup = args.value ? 1 : 5;
        state.prefs.restore_session = Boolean(args.value);
      } else if (key === 'spellcheck_enabled') {
        if (!state.mac && args.value && spellcheckCodes().length === 0) {
          return {result: JSON.stringify({ok: false, error: 'no-supported-languages'})};
        }
        state.prefs.spellcheck_enabled = Boolean(args.value);
        syncSingleSpellcheck(Boolean(args.value));
      } else {
        state.prefs[key] = args.value;
      }
      update();
      return {result: JSON.stringify({ok: true})};
    }
    if (name === 'settings.downloads.choose_dir') {
      if (state.prefs.download_dir_managed || !state.allowFileDialogs) {
        return {result: JSON.stringify({ok: false, error: 'managed-by-policy'})};
      }
      state.prefs.download_dir = state.chosenDir;
      state.prefs.download_dir_name = state.chosenDirName;
      update();
      return {result: JSON.stringify({ok: true})};
    }
    if (name === 'settings.languages.add') {
      if (state.prefs.preferred_languages_managed) {
        return {result: JSON.stringify({ok: false, error: 'managed-by-policy'})};
      }
      const list = Array.isArray(args.codes) ? args.codes : args.code ? [args.code] : [];
      for (const code of list) {
        if (AVAILABLE_BY_CODE.has(code) && !state.acceptLanguages.includes(code)) {
          state.acceptLanguages.push(code);
        }
      }
      if (!state.mac && state.prefs.spellcheck_enabled) {
        syncSingleSpellcheck(true);
      }
      update();
      return {result: JSON.stringify({ok: true})};
    }
    if (name === 'settings.languages.remove') {
      if (state.prefs.preferred_languages_managed || state.forced.includes(args.code)) {
        return {result: JSON.stringify({ok: false, error: 'managed-by-policy'})};
      }
      const sup = supportedPreferred();
      if (!sup.includes(args.code)) {
        return {result: JSON.stringify({ok: false, error: 'invalid-language'})};
      }
      if (sup.length <= 1) {
        return {result: JSON.stringify({ok: false, error: 'last-language'})};
      }
      state.acceptLanguages = state.acceptLanguages.filter(c => c !== args.code);
      state.spellcheck.delete(args.code);
      if (!state.mac) {
        const remaining = spellcheckCodes();
        if (remaining.length === 0) {
          if (!state.prefs.spellcheck_enabled_managed) {
            state.prefs.spellcheck_enabled = false;
          }
        } else if (state.prefs.spellcheck_enabled) {
          syncSingleSpellcheck(true);
        }
      }
      update();
      return {result: JSON.stringify({ok: true})};
    }
    if (name === 'settings.languages.move') {
      if (state.prefs.preferred_languages_managed || state.forced.includes(args.code)) {
        return {result: JSON.stringify({ok: false, error: 'managed-by-policy'})};
      }
      const sup = supportedPreferred();
      const movable = sup.filter(c => !state.forced.includes(c));
      const pos = movable.indexOf(args.code);
      const delta = args.direction === 'up' ? -1 : args.direction === 'down' ? 1 : 0;
      if (pos < 0 || !delta || pos + delta < 0 || pos + delta >= movable.length) {
        return {result: JSON.stringify({ok: false, error: 'out-of-range'})};
      }
      const other = movable[pos + delta];
      const iA = state.acceptLanguages.indexOf(args.code);
      const iB = state.acceptLanguages.indexOf(other);
      [state.acceptLanguages[iA], state.acceptLanguages[iB]] =
          [state.acceptLanguages[iB], state.acceptLanguages[iA]];
      update();
      return {result: JSON.stringify({ok: true})};
    }
    if (name === 'settings.languages.set_spellcheck') {
      if (state.mac) {
        return {result: JSON.stringify({ok: false, error: 'unsupported-on-mac'})};
      }
      if (state.prefs.spellcheck_dictionaries_managed ||
          state.spellcheckForced.has(args.code) ||
          state.spellcheckBlocked.has(args.code)) {
        return {result: JSON.stringify({ok: false, error: 'managed-by-policy'})};
      }
      if (args.enabled && !AVAILABLE_BY_CODE.get(args.code)?.supports_spellcheck) {
        return {result: JSON.stringify({ok: false, error: 'unsupported-language'})};
      }
      if (args.enabled) {
        state.spellcheck.add(args.code);
      } else {
        state.spellcheck.delete(args.code);
      }
      update();
      return {result: JSON.stringify({ok: true})};
    }
    return {result: JSON.stringify({ok: true})};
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
