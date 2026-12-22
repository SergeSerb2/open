// Stands in for the browser side of Settings (panels.cc) in a test page:
// real Downloads, Languages, Startup and policy-lock state with sample data.
// `calls` keeps every command the page sent; `state` exposes the live prefs.
// Query params:
//   ?pane=general|language|...   initial section (default general)
//   ?mac=1                       macOS platform (system handles spelling languages)
//   ?policy=1                    policy-locks Startup, Downloads and Language prefs
const query = new URLSearchParams(location.search);
const isMac = query.get('mac') === '1';
const isPolicy = query.get('policy') === '1';

const PANES = [
  ['general', 'General'], ['appearance', 'Appearance'], ['tabs', 'Tabs'],
  ['containers', 'Containers'], ['links', 'Links'], ['search', 'Search'],
  ['language', 'Language'], ['shortcuts', 'Shortcuts'], ['agents', 'Agents'],
  ['advanced', 'Advanced'],
];

const AVAILABLE = [
  {code: 'en-US', display_name: 'English (United States)', native_display_name: 'English (United States)', supports_spellcheck: true},
  {code: 'fr', display_name: 'French', native_display_name: 'français', supports_spellcheck: true},
  {code: 'de', display_name: 'German', native_display_name: 'Deutsch', supports_spellcheck: true},
  {code: 'es', display_name: 'Spanish', native_display_name: 'español', supports_spellcheck: true},
  {code: 'ja', display_name: 'Japanese', native_display_name: '日本語', supports_spellcheck: false},
];

let section = query.get('pane') || 'general';
let filterQuery = '';
let show = () => {};

const calls = globalThis.calls = [];
const state = globalThis.state = {
  mac: isMac,
  chosenDir: '/Users/test/Projects',
  chosenDirName: 'Projects',
  prefs: {
    restore_session: true,
    restore_session_managed: isPolicy,
    continue_where_left_off: false,
    check_default_browser: false,
    warn_on_quit: true,
    library_enabled: true,
    download_dir: isPolicy ? '/var/managed/downloads' : '/Users/test/Downloads',
    download_dir_name: isPolicy ? 'downloads' : 'Downloads',
    download_dir_managed: isPolicy,
    download_prompt: isPolicy,
    download_prompt_managed: isPolicy,
    download_show_done: true,
    download_show_done_managed: isPolicy,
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
    integrations_enabled: true,
    calendar_enabled: false,
    default_external_route: 's1',
    little_shortcut: '',
    glance_modifier: 'alt',
    peek_other_sites: true,
    peek_shift_click: false,
    window_drag_enabled: true,
    loading_indicator: true,
    gpc_enabled: true,
    protected_media_enabled: true,
    recommended_perf: true,
    hw_accel_enabled: true,
    app_locale: 'en',
    app_locale_managed: isPolicy,
    preferred_languages_managed: isPolicy,
    spellcheck_enabled: true,
    spellcheck_enabled_managed: isPolicy,
    spellcheck_dictionaries_managed: isPolicy,
    offer_translate: true,
    offer_translate_managed: isPolicy,
    update_automatic: true,
    news_after_update: true,
  },
  preferred: ['en-US', 'fr'],
  forced: isPolicy ? ['en-US'] : [],
  spellcheck: new Set(['en-US']),
  spellcheckForced: isPolicy ? new Set(['en-US']) : new Set(),
  spellcheckBlocked: isPolicy ? new Set(['fr']) : new Set(),
};

function buildLanguages() {
  const byCode = new Map(AVAILABLE.map(lang => [lang.code, lang]));
  const preferred = state.preferred.map(code => {
    const info = byCode.get(code) ?? {
      code, display_name: code, native_display_name: code, supports_spellcheck: false,
    };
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
    linux: !state.mac,
    win: false,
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
    prefs: {...state.prefs},
    languages: buildLanguages(),
    containers: [{id: 'c1', name: 'Work', color: 'blue', icon: 'briefcase', tab_count: 2}],
    agents: {asks: true, list: []},
    search_engines: [
      {id: 'e1', name: 'DuckDuckGo', keyword: '@ddg', url: 'https://duckduckgo.com/?q=%s', is_default: true, is_builtin: true, active: true},
    ],
    locales: [
      {code: '', name: 'System default'},
      {code: 'en', name: 'English'},
      {code: 'fr', name: 'Français'},
      {code: 'de', name: 'Deutsch'},
    ],
    shortcuts: [],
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
    platform: state.mac ? 'mac' : 'linux',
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
  download_show_done: 'download_show_done_managed',
  app_locale: 'app_locale_managed',
  spellcheck_enabled: 'spellcheck_enabled_managed',
  offer_translate: 'offer_translate_managed',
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
      const managedKey = MANAGED_MAP[key];
      if (managedKey && state.prefs[managedKey]) {
        return {result: JSON.stringify({ok: false, error: 'managed-by-policy'})};
      }
      state.prefs[key] = args.value;
      update();
      return {result: JSON.stringify({ok: true})};
    }
    if (name === 'settings.downloads.choose_dir') {
      if (state.prefs.download_dir_managed) {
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
        if (AVAILABLE.some(l => l.code === code) && !state.preferred.includes(code)) {
          state.preferred.push(code);
        }
      }
      update();
      return {result: JSON.stringify({ok: true})};
    }
    if (name === 'settings.languages.remove') {
      if (state.prefs.preferred_languages_managed || state.forced.includes(args.code)) {
        return {result: JSON.stringify({ok: false, error: 'managed-by-policy'})};
      }
      if (state.preferred.length <= 1) {
        return {result: JSON.stringify({ok: false, error: 'cannot-remove-last-language'})};
      }
      state.preferred = state.preferred.filter(c => c !== args.code);
      state.spellcheck.delete(args.code);
      update();
      return {result: JSON.stringify({ok: true})};
    }
    if (name === 'settings.languages.move') {
      if (state.prefs.preferred_languages_managed) {
        return {result: JSON.stringify({ok: false, error: 'managed-by-policy'})};
      }
      const idx = state.preferred.indexOf(args.code);
      const delta = args.direction === 'up' ? -1 : args.direction === 'down' ? 1 : 0;
      const next = idx + delta;
      if (idx < 0 || !delta || next < 0 || next >= state.preferred.length) {
        return {result: JSON.stringify({ok: false, error: 'out-of-range'})};
      }
      [state.preferred[idx], state.preferred[next]] = [state.preferred[next], state.preferred[idx]];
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
      if (args.enabled) {
        state.spellcheck.add(args.code);
      } else {
        state.spellcheck.delete(args.code);
      }
      update();
      return {result: JSON.stringify({ok: true})};
    }
    if (name === 'settings.open_chrome') {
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
