// The sample data of surfaces.mjs. No name, address or title is real.
const icon = (letter, color) => 'data:image/svg+xml,' + encodeURIComponent(
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16"><rect width="16" height="16" rx="4" fill="${color}"/><text x="8" y="11.6" font-family="sans-serif" font-size="10" font-weight="700" text-anchor="middle" fill="white">${letter}</text></svg>`);
const now = Date.parse('2026-12-21T15:00:00-08:00');
const hour = 3600e3;

// --- Command bar --------------------------------------------------------------
let serial = 0;
const result = (kind, title, detail = '', extra = {}) => ({
  id: 'r' + ++serial, kind, title, detail, hint: '', url: null, tabId: null, shortcut: null,
  favicons: kind < 5 && kind !== 2 ? [icon(title[0], ['#0f766e', '#c2410c', '#2563eb', '#b91c1c'][serial % 4])] : [],
  accent: '', selected: false, ...extra});
const bar = (value, results, extra = {}) => ['update', {
  notification: null, newtab: true, accent: '', start: value.length, end: value.length, mode: 0, site: '',
  siteFavicon: '', tabSite: '', value, results: results.map((r, i) => ({...r, selected: i === (extra.selected ?? 0)})), ...extra}];
const openTabs = [
  result(4, 'Wind at six', 'weather.example/wind', {hint: 'Switch to Tab', tabId: 'a'}),
  result(4, 'Fabric samples', 'cloth.example/samples', {hint: 'Switch to Tab', tabId: 'b'}),
  result(4, 'Launch field', 'maps.example/field', {hint: 'Switch to Tab', tabId: 'c'}),
];

// --- Panels ---------------------------------------------------------------------
const panel = (kind, section, extra = {}, payload = {}) => ['update', {
  kind, section, title: '', query: '', layout: 'single', right: false, customizing: false, closedTabs: false,
  copied: false, backEnabled: false, platform: 'mac', accent: '', message: '', busy: false, intro: false,
  maxHeight: 600, downloads: [], navigation: [], items: [], payload: JSON.stringify(payload), ...extra}];
const item = (id, label, detail = '', selected = false) => ({id, label, detail, selected});
const sections = [['space-routing', 'Space Routing'], ['media', 'Media'], ['downloads', 'Downloads'], ['boosts', 'Boosts'],
                  ['spaces', 'Spaces'], ['archive', 'Archive'], ['history', 'History']];
const visit = (id, title, host, ago, extra = {}) => ({
  id, url: `https://${host}/`, title, host, site_domain: host, timestamp_ms: now - ago * hour, visit_count: 1, is_closed: false, ...extra});
const file = (id, filename, state, extra = {}) => ({
  guid: 'd' + id, id, filename, url: 'https://files.example/' + filename, host: 'files.example', state, paused: state === 'paused',
  received_bytes: 4.2e6, total_bytes: 9.6e6, percent: 44, speed: 1.4e6, start_time_ms: now - hour, end_time_ms: now, file_exists: true,
  open_when_complete: false, can_resume: true, file_group: 'documents', ...extra});
const spaces = [
  {id: 's1', name: 'Morning', icon: '🌤️', container: '', active: true, locked: false,
   pinned: [{id: 'p1', title: 'Launch field', url: 'https://maps.example/', active: false},
            {type: 'folder', id: 'f1', name: 'Plans', collapsed: false, children: [{id: 'p2', title: 'Crew list', url: 'https://notes.example/', active: false}]}],
   tabs: [{id: 't1', title: 'Wind at six', url: 'https://weather.example/', active: true}, {id: 't2', title: 'Fabric samples', url: 'https://cloth.example/', active: false, unloaded: true}]},
  {id: 's2', name: 'Work', icon: '💼', container: 'c1', active: false, locked: false, pinned: [], tabs: [{id: 't3', title: 'Cloud base', url: 'https://notes.example/', active: false}]},
  {id: 's3', name: 'Private plans', icon: '🔒', container: '', active: false, locked: true}];
const containers = [{id: 'c1', name: 'Work', color: 'blue', icon: 'briefcase', tab_count: 3}, {id: 'c2', name: 'Bank', color: 'green', icon: 'dollar', tab_count: 0}];
const library = section => ({
  path: 'library.html', size: [1000, 680], floats: true, name: 'library-' + section,
  replies: {'archive.query': {ok: true, total: 3, all: 3, days: [{start_ms: now - 15 * hour, count: 2}, {start_ms: now - 39 * hour, count: 1}],
    spaces: [{id: 's1', name: 'Morning', deleted: false, count: 3}],
    rows: [['Knots for beginners', 'knots.example'], ['Burner manual', 'burner.example'], ['Old forecast', 'weather.example']].map(([title, host], i) => ({
      id: 'a' + i, time_ms: now - (i + 1) * 13 * hour, reason: i, space: 's1', space_name: 'Morning', deleted: false,
      url: `https://${host}/`, address: host, host, title, icon: icon(title[0], '#2563eb')}))}},
  sent: [panel('library', section, {navigation: sections.map(([id, label]) => item(id, label, '', true))}, {
    mac: true, otr: false, section,
    history: {sort: 'date', when: 0, closed_tabs: false, entries: [
      visit('1', 'Wind at six', 'weather.example', 1), visit('2', 'Fabric samples', 'cloth.example', 2, {is_closed: true, closed_id: 4}),
      visit('3', 'Launch field', 'maps.example', 26), visit('4', 'Crew list', 'notes.example', 27)]},
    archive: {revision: 1, hours: 12, spaces: [{id: 's1', name: 'Morning'}, {id: 's2', name: 'Work'}]},
    downloads: {items: [file(1, 'flight-plan.pdf', 'in_progress'), file(2, 'cloth.zip', 'complete'), file(3, 'map.png', 'paused'),
                        file(4, 'old.dmg', 'interrupted'), file(5, 'gone.txt', 'complete', {file_exists: false})]},
    media: {enabled: true, folders_pref: '', loading: false, roots: ['/Pictures'], items: ['basket', 'burner', 'field'].map(name => ({
      path: `/Pictures/${name}.png`, root: '/Pictures', name: name + '.png', extension: 'png', kind: 'image', modified_ms: now, size: 1e6, cloud_placeholder: false}))},
    boosts: {enabled: true, items: [{id: 'b1', domain: 'weather.example', name: 'Bigger wind', active: true}, {id: 'b2', domain: 'notes.example', name: 'Quiet notes', active: false}]},
    spaces: {active_space: 's1', spaces, containers},
    space_routing: {default_external: 's1', containers, spaces: spaces.map(({id, name, icon, container}) => ({id, name, icon, container})),
      rules: [{id: 'u1', reference: 'weather.example', open_in: 's1', match_type: 'contains', container: ''},
              {id: 'u2', reference: 'https://bank.example/', open_in: 's2', match_type: 'equal-to', container: 'c2'}]},
  })]});
const panes = [['general', 'General'], ['appearance', 'Appearance'], ['tabs', 'Tabs'], ['containers', 'Containers'], ['links', 'Links'],
               ['search', 'Search'], ['language', 'Language'], ['shortcuts', 'Shortcuts'], ['agents', 'Agents'], ['advanced', 'Advanced']];
const shortcut = (action, title, category, display_chord, extra = {}) => ({
  action, title, category, chord: display_chord, display_chord, default_chord: display_chord, conflict: '', locked: false, customized: false, ...extra});
const settings = section => ({
  path: 'settings.html', size: [760, 780], name: 'settings-' + section,
  sent: [panel('settings', section, {titlebarHeight: 28, navigation: panes.map(([id, label]) => item(id, label, '', id === section))}, {
    protected_media: {supported: true, enabled: true, state: 'downloading', progress: 40, error: ''},
    mac: true, linux: false, win: false, app_version: '1.0', engine_version: '160.0', updates_supported: true, update_problem: '',
    is_default_browser: false, containers_enabled: true, sidebar_expanded: true, use_single_toolbar: true, layout: 'single',
    prefs: {restore_session: true, continue_where_left_off: false, warn_on_quit: true, library_enabled: true,
      download_dir: '/Downloads', download_dir_name: 'Downloads', download_prompt: false, download_show_done: true,
      show_newtab_vertical: true, replace_newtab: true, rename_tabs: true, archive_hours: 12, pinned_close_behavior: 'reset-unload-switch',
      integrations_enabled: true, default_external_route: 's1', little_shortcut: '', glance_modifier: 'alt', peek_other_sites: true,
      window_drag_enabled: true, loading_indicator: true, gpc_enabled: true, protected_media_enabled: true, recommended_perf: true,
      hw_accel_enabled: true, app_locale: 'en', spellcheck_enabled: true, offer_translate: true, update_automatic: true},
    languages: {
      preferred: [
        {code: 'en-US', display_name: 'English (United States)', native_display_name: 'English (United States)',
          forced: false, supports_spellcheck: true, spellcheck_enabled: true, spellcheck_managed: false,
          spellcheck_forced: false, spellcheck_blocked: false},
        {code: 'fr', display_name: 'French', native_display_name: 'français',
          forced: false, supports_spellcheck: true, spellcheck_enabled: false, spellcheck_managed: false,
          spellcheck_forced: false, spellcheck_blocked: false},
      ],
      available: [
        {code: 'en-US', display_name: 'English (United States)', native_display_name: 'English (United States)', supports_spellcheck: true},
        {code: 'fr', display_name: 'French', native_display_name: 'français', supports_spellcheck: true},
        {code: 'de', display_name: 'German', native_display_name: 'Deutsch', supports_spellcheck: true},
        {code: 'ja', display_name: 'Japanese', native_display_name: '日本語', supports_spellcheck: false},
      ],
      spellcheck_extra: [],
    },
    containers, agents: {asks: true, list: [
      {id: 'g1', name: 'Helper', level: 'read', most: 'read', blocked: false, program: '/usr/bin/helper', last: now - hour, working: true},
      {id: 'g2', name: 'Old script', level: 'off', most: 'read', blocked: true, program: '/usr/bin/script', last: now - 40 * hour, working: false}]},
    search_engines: [{id: 'e1', name: 'Example Search', keyword: '@ex', url: 'https://search.example/?q=%s', is_default: true, is_builtin: true, active: true},
                     {id: 'e2', name: 'Maps', keyword: '@map', url: 'https://maps.example/?q=%s', is_default: false, is_builtin: false, active: true}],
    locales: [{code: 'en', name: 'English'}, {code: 'fr', name: 'Français'}],
    shortcuts: [shortcut('new-tab', 'New Tab', 'Tabs', '⌘T'), shortcut('close', 'Close Tab', 'Tabs', '⌘W', {customized: true}),
                shortcut('sidebar', 'Toggle Sidebar', 'Window', '⌘S', {conflict: 'Save Page'}), shortcut('quit', 'Quit', 'Window', '⌘Q', {locked: true})],
  })]});
const site = {
  x: 60, y: 40, right: false, mac: true, domain: 'weather.example', state: JSON.stringify({
    editing: false, editor_id: '', share_enabled: true, boost_enabled: true, bookmarked: true, reader: true, internal: false, security_identity: 'secure',
    addons: [{id: 'x1', name: 'Reader', icon: icon('R', '#b91c1c'), enabled: true}, {id: 'x2', name: 'Notes', icon: '', enabled: true}],
    styles: {boosts: [{id: 'b1', name: 'Bigger wind', active: true}]}, blocks_third_party_cookies: true,
    permissions: [{id: 'geo', state: 'allow'}, {id: 'camera', state: 'block'}, {id: 'site-protection', state: 'allow'}], sharing: ['geo']}),
  defaults: JSON.stringify({id: 'n', name: 'New Boost', active: true, custom_css: '', zap_selectors: [], focus_selectors: [], font_family: '',
    text_case_override: '', size_override: 1, dot_angle_deg: 145, dot_distance: .5, secondary_dot_angle_deg_delta: 0, contrast: .5, brightness: .5,
    saturation: .5, enable_color_boost: true, smart_invert: false, auto_theme: false})};
const toast = (id, segments, extra = {}) => ({id, segments, timeoutMs: 60000, revision: 1, phase: 0, canUndo: false, ...extra});
const page = extra => ['update', {loading: false, longLoad: false, top: 60, left: 200, width: 640, height: 420, shareType: '', title: '', author: '', rows: [], failed: false, ...extra}];
const panels = {path: 'panels.html', floats: true};

export const surfaces = [
  ...['left', 'right'].map(side => ({name: 'sidebar-' + side, path: `sidebar/demo.html?state=cloths&theme=$theme&side=${side}`, size: [280, 640], ready: 900})),
  {name: 'sidebar-pinned', path: 'sidebar/demo.html?state=pinned&theme=$theme', size: [210, 460], ready: 900},
  {name: 'sidebar-split', path: 'sidebar/demo.html?state=drag&theme=$theme', size: [210, 620], ready: 900,
    act: `const split = document.querySelector('[data-open=space-page]:not([inert]) [data-open=split]');
          split.scrollIntoView({block: 'center'});
          for (const pane of split.children) pane.setAttribute('multiselected', '');
          split.firstElementChild.setAttribute('selected', '');
          split.lastElementChild.setAttribute('hover', '');`},
  {name: 'sidebar-folders', path: 'sidebar/demo.html?state=folders&theme=$theme', size: [210, 520], ready: 900},
  {name: 'peek-buttons', path: 'overlay.html', size: [300, 220], floats: true},
  {name: 'new-space', path: 'sidebar.html', size: [260, 460], floats: true, sent: [['editSpace', null]], act: `document.querySelector('[name=name]').value = 'Morning'`},
  {name: 'command-bar', path: 'overlays/urlbar/urlbar.html', size: [860, 560], floats: true, sent: [bar('wi', [
    result(0, 'Wind at six', 'weather.example/wind'), ...openTabs, result(2, 'wind map'), result(1, 'Knots for beginners', 'knots.example'),
    result(7, 'Work', 'Space', {hint: 'Switch to Space', accent: '#5ca4e0'})])]},
  {name: 'command-bar-commands', path: 'overlays/urlbar/urlbar.html', size: [860, 560], floats: true, sent: [bar('', [
    result(6, 'New Split View', '', {shortcut: '⌃⇧='}), result(6, 'Copy Current URL', '', {shortcut: '⇧⌘C'}), result(6, 'New Space')],
    {mode: 1, selected: 1, notification: {revision: 1, title: 'About these results', description: 'From open tabs, history, bookmarks and your search engine.', buttons: ['Search Settings', 'Got it']}})]},
  {name: 'toasts', path: 'overlays/toast/toast.html', size: [520, 220], floats: true, ready: 900, sent: [['update', [
    toast('t1', [{text: 'Link copied'}]), toast('t2', [{text: 'Reopen the tab with'}, {shortcut: '⇧⌘T'}], {canUndo: true})]]]},
  {name: 'site-control', path: 'overlays/site/site.html', size: [420, 560], floats: true, sent: [['update', site]]},
  {name: 'site-menu', path: 'overlays/site/site.html', size: [420, 640], floats: true, sent: [['update', site]], act: `document.querySelector('#actions, [data-id=actions]').click()`},
  {name: 'boost-editor', path: 'overlays/site/site.html', size: [420, 640], floats: true, sent: [['update', site]], act: `document.querySelector('#boost, [data-id=boost]').click()`},
  ...sections.map(([id]) => library(id)),
  ...panes.map(([id]) => settings(id)),
  {name: 'app-menu', ...panels, size: [340, 420], sent: [panel('app-menu', '', {items: [item('new-window', 'New Window'), item('library', 'Library'), item('settings', 'Settings'), item('about', 'About Open Desktop')]})]},
  {name: 'about', ...panels, size: [280, 398], sent: [panel('about', 'ready', {titlebarHeight: 28, title: 'Open Desktop', message: 'An update is ready.', navigation: [item('restart', 'Restart', '', true)],
    items: [item('copy', '1.0 (arm64)', 'Chromium 160.0.8195.19'), item('community', 'Community'), item('notes', 'What’s new'), item('donate', 'Donate'),
      item('issue', 'Report an issue'), item('license', 'Licenses'), item('rights', 'Rights'), item('privacy', 'Privacy policy')]})]},
  ...[false, true].map(named => ({
    name: named ? 'little-strip-work' : 'little-strip-default', ...panels, size: [700, 148],
    sent: [panel('little', '', {title: '⌘O', backEnabled: named,
      navigation: [item('container:', 'Default', '', !named), item('container:c1', 'Work', '', named)],
      items: [item('s1', 'Morning', '', true), item('s2', 'Work')]})],
    // Stand-ins for the Views address field and page beside the real WebUI.
    act: `
      const group = document.querySelector('main').getBoundingClientRect();
      const back = document.querySelector('.back-button')?.getBoundingClientRect();
      const frame = document.createElement('div');
      frame.id = 'backdrop';
      frame.style.cssText = 'position:fixed;inset:0;z-index:-1;background:var(--open-window-bg)';
      const field = document.createElement('div');
      field.style.cssText = 'position:absolute;top:7px;height:38px;border-radius:14px;padding:0 12px;line-height:38px;background:var(--open-element-bg);color:var(--open-text-quiet)';
      field.style.left = (back ? back.right + 6 : 0) + 'px';
      field.style.right = (innerWidth - group.left + 6) + 'px';
      field.textContent = 'example.org/coast';
      const page = document.createElement('div');
      page.style.cssText = 'position:absolute;inset:52px 8px -10px 0;border-radius:10px;background:light-dark(#fff,#17191c);box-shadow:var(--open-lifted-shadow)';
      frame.append(field, page);
      document.body.append(frame);`,
  })),
  {name: 'little-window', ...panels, size: [700, 420], sent: [panel('little', '', {title: '⌘O', intro: true, backEnabled: true,
    downloads: [item('1', 'flight-plan.pdf', '44% of 9.6 MB')], navigation: [item('container:c1', 'Work', '', true), item('container:c2', 'Bank')],
    items: [item('s1', 'Morning', '', true), item('s2', 'Work')]})], act: `document.querySelector('.promote + button')?.click()`},
  ...[
    ['splash', 'Welcome to Open'],
    ['import', 'Make yourself at home', {items: [item('fresh', 'Start fresh', '', true), item('0', 'Import from another browser', 'Personal')],
                                         payload: '{"only":false,"review":false}'}],
    ['colors', 'Choose a color for your Space', {accent: '#5ca4e0'}],
    ['search', 'Choose a search engine', {items: ['Google', 'DuckDuckGo', 'Bing'].map((name, i) => item(name, name, '', !i))}],
    ['block-ads', 'Block intrusive ads?', {items: [item('block', 'Yes, block intrusive ads', '', true), item('allow', 'No, allow ads')]}],
    ['essentials', 'Keep your favorites close', {items: ['Obsidian', 'Discord', 'Trello', 'Slack', 'GitHub', 'Tuta', 'Notion', 'Calendar', 'Figma'].map((name, i) => item(String(i), name, '', i < 2))}],
    ['default-browser', 'Open links here'],
    ['finish', 'You’re ready to browse'],
  ].map(([section, title, extra]) => ({
    name: 'welcome-' + section, ...panels, size: [1200, 720], ready: 900,
    sent: [panel('welcome', section, {title, accent: '', backEnabled: section !== 'splash' && section !== 'import', ...extra})]})),
  {name: 'page-share', path: 'page.html', size: [900, 560], floats: true, sent: [page({shareType: 'space', title: 'Morning', author: 'Shared with you', rows: [
    {depth: 0, label: 'Plans', folder: true}, {depth: 1, label: 'Crew list', folder: false}, {depth: 0, label: 'Launch field', folder: false}]})]},
  // The pages of the app: every Space color that has its own rules, and the stops of the flight.
  ...['sky', 'flame', 'meadow', 'none'].map(space => ({name: 'basics-' + space, path: `pages/basics.html?done=0,3&space=${space}`, size: [1200, 860]})),
  {name: 'basics-peek', path: 'pages/peek.html', size: [900, 640]},
  ...[0, 1, 5].map(stop => ({name: 'news-' + stop, path: 'pages/news.html', size: [1200, 860], ready: 900, act: `document.querySelectorAll('.knot')[${stop}].click()`})),
  {name: 'news-list', path: 'pages/news.html', size: [1200, 1000], ready: 900, act: `document.querySelector('.list').scrollIntoView({behavior: 'instant'}); document.querySelector('details').open = true`},
];
