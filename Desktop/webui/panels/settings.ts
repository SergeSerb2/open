/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * Open Desktop Settings window controller.
 * Adapted from Zen 1.26b (a9b6d24f):
 *   src/zen/settings/ZenSettingsWindow.mjs
 *   src/zen/settings/sections/ZenSettingsGeneral.mjs
 *   src/zen/settings/sections/ZenSettingsAppearance.mjs
 *   src/zen/settings/sections/ZenSettingsContainers.mjs
 *   src/zen/settings/sections/ZenSettingsLinks.mjs
 *   src/zen/settings/sections/ZenSettingsSearch.mjs
 *   src/zen/settings/sections/ZenSettingsLanguage.mjs
 *   src/zen/settings/sections/ZenSettingsShortcuts.mjs
 *   src/zen/settings/sections/ZenSettingsAdvanced.mjs
 *   src/zen/settings/sections/ZenSettingsFilter.mjs
 */

import {el, hoursLabel, isMacPlatform, runCommand, watchSurface} from './common.js';
import {
  CONTAINER_COLORS,
  CONTAINER_ICONS,
  containerColorHex,
  layoutThumbnail,
  svgIcon,
} from './icons.js';
import type {PanelModel} from './overlays.mojom-webui.js';
import {PanelHandler, PanelPageCallbackRouter} from './overlays.mojom-webui.js';

interface SettingsPrefs {
  restore_session: boolean;
  restore_session_managed?: boolean;
  continue_where_left_off: boolean;
  check_default_browser: boolean;
  warn_on_quit: boolean;
  adblock: boolean;
  library_enabled: boolean;
  download_dir: string;
  download_dir_name: string;
  download_dir_managed?: boolean;
  download_prompt: boolean;
  download_prompt_managed?: boolean;
  sync_normal_tabs: boolean;
  sidebar_on_right: boolean;
  compact: boolean;
  compact_flash: boolean;
  show_newtab_vertical: boolean;
  show_newtab_button_top: boolean;
  replace_newtab: boolean;
  open_pinned_in_new_tab: boolean;
  select_recently_used: boolean;
  rename_tabs: boolean;
  archive_hours: number;
  separate_essentials: boolean;
  wrap_around: boolean;
  pinned_close_behavior: string;
  integrations_enabled: boolean;
  calendar_enabled: boolean;
  calendar_reminder_minutes?: number;
  github_enabled?: boolean;
  default_external_route: string;
  little_shortcut: string;
  glance_modifier: string;
  peek_other_sites: boolean;
  peek_shift_click: boolean;
  search_suggest_enabled?: boolean;
  search_suggest_managed?: boolean;
  site_search_enabled?: boolean;
  window_drag_enabled: boolean;
  loading_indicator: boolean;
  gpc_enabled: boolean;
  protected_media_enabled: boolean;
  auto_pip: boolean;
  recommended_perf: boolean;
  hw_accel_enabled: boolean;
  app_locale: string;
  app_locale_managed?: boolean;
  preferred_languages_managed?: boolean;
  spellcheck_enabled?: boolean;
  spellcheck_enabled_managed?: boolean;
  spellcheck_dictionaries_managed?: boolean;
  update_automatic: boolean;
  news_after_update: boolean;
}

interface ContainerItem {
  id: string;
  name: string;
  color: string;
  icon: string;
  tab_count: number;
}

interface SearchEngineItem {
  id: string;
  name: string;
  keyword: string;
  url: string;
  is_default: boolean;
  is_builtin: boolean;
  active: boolean;
}

interface LocaleItem {
  code: string;
  name: string;
}

interface PreferredLanguageItem {
  code: string;
  display_name: string;
  native_display_name: string;
  forced: boolean;
  supports_spellcheck: boolean;
  spellcheck_enabled: boolean;
  spellcheck_managed: boolean;
  spellcheck_forced: boolean;
  spellcheck_blocked: boolean;
}

interface AvailableLanguageItem {
  code: string;
  display_name: string;
  native_display_name: string;
  supports_spellcheck: boolean;
}

interface LanguagesPayload {
  preferred: PreferredLanguageItem[];
  available: AvailableLanguageItem[];
  spellcheck_extra?: PreferredLanguageItem[];
}

interface ShortcutItem {
  action: string;
  title: string;
  category: string;
  chord: string;
  display_chord: string;
  default_chord: string;
  conflict: string;
  locked: boolean;
  customized: boolean;
}

interface AgentItem {
  id: string;
  name: string;
  level: 'off'|'read'|'interact'|'full';
  // The highest level that this version of Open allows.
  most: string;
  // A program that the person refused. It has no level.
  blocked: boolean;
  program: string;
  // Milliseconds since the Unix epoch.
  last: number;
  working: boolean;
}

interface ProtectedMedia {
  supported: boolean;
  enabled: boolean;
  state: 'off'|'loading'|'downloading'|'ready'|'failed';
  // Percent, or -1 before the download starts.
  progress: number;
  error: string;
}

interface SettingsPayload {
  protected_media: ProtectedMedia;
  mac: boolean;
  linux: boolean;
  win: boolean;
  app_version: string;
  engine_version: string;
  updates_supported: boolean;
  update_problem: string;
  is_default_browser: boolean;
  containers_enabled: boolean;
  sidebar_expanded: boolean;
  use_single_toolbar: boolean;
  layout: 'single' | 'multiple' | 'collapsed';
  prefs: SettingsPrefs;
  containers: ContainerItem[];
  agents: {list: AgentItem[], asks: boolean};
  search_engines: SearchEngineItem[];
  locales: LocaleItem[];
  display_language?: string;
  languages?: LanguagesPayload;
  shortcuts: ShortcutItem[];
}

const handler = PanelHandler.getRemote();
const page = new PanelPageCallbackRouter();

watchSurface('#settings-root', handler, page.update);

const filterInput = document.getElementById('settings-filter') as HTMLInputElement;
const filterClearBtn = document.getElementById('settings-filter-clear') as HTMLButtonElement;
const filterIcon = document.getElementById('settings-filter-icon') as HTMLElement;
const categoriesNav = document.getElementById('settings-categories') as HTMLElement;
const deepLinksNav = document.getElementById('settings-deep-links') as HTMLElement;
const bottomLinksNav = document.getElementById('settings-bottom-links') as HTMLElement;
const panesRoot = document.getElementById('settings-panes') as HTMLElement;
const emptyStateEl = document.getElementById('settings-empty') as HTMLElement;
const searchMoreBtn = document.getElementById('settings-search-more') as HTMLButtonElement;

// Modals
const syncDialog = document.getElementById('sync-dialog') as HTMLDialogElement;
const syncNormalToggle = document.getElementById('sync-normal-tabs-toggle') as HTMLButtonElement;
const syncCloseBtn = document.getElementById('sync-dialog-close') as HTMLButtonElement;

const containerDialog = document.getElementById('container-dialog') as HTMLDialogElement;
const containerForm = document.getElementById('container-form') as HTMLFormElement;
const containerDialogTitle = document.getElementById('container-dialog-title') as HTMLElement;
const containerNameInput = document.getElementById('container-name') as HTMLInputElement;
const containerColorsEl = document.getElementById('container-colors') as HTMLElement;
const containerIconsEl = document.getElementById('container-icons') as HTMLElement;
const containerErrorEl = document.getElementById('container-error') as HTMLElement;
const containerCancelBtn = document.getElementById('container-cancel-btn') as HTMLButtonElement;

const containerDelDialog = document.getElementById('container-delete-dialog') as HTMLDialogElement;
const containerDelTitle = document.getElementById('container-delete-title') as HTMLElement;
const containerDelMsg = document.getElementById('container-delete-msg') as HTMLElement;
const containerDelCancel = document.getElementById('container-delete-cancel') as HTMLButtonElement;
const containerDelKeep = document.getElementById('container-delete-keep') as HTMLButtonElement;
const containerDelConfirm = document.getElementById('container-delete-confirm') as HTMLButtonElement;

const searchAddDialog = document.getElementById('search-add-dialog') as HTMLDialogElement;
const searchAddForm = document.getElementById('search-add-form') as HTMLFormElement;
const searchEngineName = document.getElementById('search-engine-name') as HTMLInputElement;
const searchEngineKeyword = document.getElementById('search-engine-keyword') as HTMLInputElement;
const searchEngineUrl = document.getElementById('search-engine-url') as HTMLInputElement;
const searchAddError = document.getElementById('search-add-error') as HTMLElement;
const searchAddCancel = document.getElementById('search-add-cancel') as HTMLButtonElement;

const conflictDialog = document.getElementById('shortcut-conflict-dialog') as HTMLDialogElement;
const conflictMsg = document.getElementById('shortcut-conflict-msg') as HTMLElement;
const conflictCancelBtn = document.getElementById('conflict-cancel-btn') as HTMLButtonElement;
const conflictReassignBtn = document.getElementById('conflict-reassign-btn') as HTMLButtonElement;
const resetAllDialog = document.getElementById('shortcuts-reset-all-dialog') as HTMLDialogElement;
const resetAllCancelBtn = document.getElementById('reset-all-cancel-btn') as HTMLButtonElement;
const resetAllConfirmBtn = document.getElementById('reset-all-confirm-btn') as HTMLButtonElement;
const languageAddDialog = document.getElementById('language-add-dialog') as HTMLDialogElement;
const languageAddForm = document.getElementById('language-add-form') as HTMLFormElement;
const languageAddSearch = document.getElementById('language-add-search') as HTMLInputElement;
const languageAddList = document.getElementById('language-add-list') as HTMLElement;
const languageAddEmpty = document.getElementById('language-add-empty') as HTMLElement;
const languageAddCancel = document.getElementById('language-add-cancel') as HTMLButtonElement;
const languageAddConfirm = document.getElementById('language-add-confirm') as HTMLButtonElement;
const settingsHeader = document.getElementById('settings-header') as HTMLElement;
const settingsTitle = document.getElementById('settings-title') as HTMLElement;
const settingsCloseBtn = document.getElementById('settings-close-btn') as HTMLButtonElement;
const settingsSidebar = document.getElementById('settings-sidebar') as HTMLElement;

filterIcon.appendChild(svgIcon('search', 14));
filterClearBtn.appendChild(svgIcon('close', 12));
settingsCloseBtn.appendChild(svgIcon('close', 12));
settingsCloseBtn.addEventListener('click', () => handler.dismiss());

function bindWindowDrag(elTarget: HTMLElement): void {
  elTarget.addEventListener('mousedown', (ev) => {
    if (ev.button !== 0)
      return;
    const hit = ev.target as HTMLElement | null;
    if (hit?.closest('button, input, select, a, textarea, [role="button"]'))
      return;
    void runCommand(handler, 'settings.start_drag', {
      offset_x: Math.round(ev.clientX),
      offset_y: Math.round(ev.clientY),
    });
  });
}
bindWindowDrag(settingsHeader);
bindWindowDrag(settingsSidebar);

let currentModel: PanelModel | null = null;
let currentPayload: SettingsPayload | null = null;
let panesBuilt = false;

// Local UI state
let editingContainerId = '';
let draftContainerColor = 'blue';
let draftContainerIcon = 'fingerprint';
let deletePending = false;
let shortcutsQuery = '';
let recordingAction = '';
let invalidTimer: number | null = null;
let pendingShortcutConfirmation = '';
let shortcutAlertText = '';
let shortcutAlertKind = '';
let draggingContainerId = '';
let languageAddSelection = new Set<string>();
let pendingLangFocus: {code: string; target: 'row' | 'up' | 'down' | 'add'} | null = null;

const DEEP_LINKS: Array<{id: string; label: string; icon: string; url: string}> = [
  {id: 'privacy', label: 'Privacy & Security', icon: 'privacy', url: 'chrome://settings/privacy'},
  {id: 'passwords', label: 'Passwords', icon: 'passwords', url: 'chrome://password-manager/'},
  {id: 'permissions', label: 'Site Permissions', icon: 'permissions', url: 'chrome://settings/content'},
  {id: 'accessibility', label: 'Accessibility', icon: 'accessibility', url: 'chrome://settings/accessibility'},
];

function setPref(key: string, value: unknown): void {
  void runCommand(handler, 'settings.set_pref', {key, value});
}

// Sidebar static deep links & bottom links
for (const link of DEEP_LINKS) {
  const btn = el('button', 'cat-btn');
  btn.type = 'button';
  btn.dataset['deepLink'] = link.id;
  btn.appendChild(svgIcon(link.icon, 15));
  btn.appendChild(el('span', '', link.label));
  const ext = el('span', 'cat-ext');
  ext.appendChild(svgIcon('external', 12));
  btn.appendChild(ext);
  btn.addEventListener('click', () => {
    void runCommand(handler, 'settings.open_url', {url: link.url});
  });
  deepLinksNav.appendChild(btn);
}

{
  const aboutBtn = el('button', 'cat-btn');
  aboutBtn.id = 'sidebar-about-btn';
  aboutBtn.type = 'button';
  aboutBtn.appendChild(svgIcon('about', 15));
  aboutBtn.appendChild(el('span', '', 'About Open Desktop'));
  aboutBtn.addEventListener('click', () => {
    void runCommand(handler, 'settings.open_about');
  });
  bottomLinksNav.appendChild(aboutBtn);

  const creditsBtn = el('button', 'cat-btn');
  creditsBtn.type = 'button';
  creditsBtn.appendChild(svgIcon('external', 15));
  creditsBtn.appendChild(el('span', '', 'Credits'));
  creditsBtn.addEventListener('click', () => {
    void runCommand(handler, 'settings.open_url', {url: 'chrome://credits/'});
  });
  bottomLinksNav.appendChild(creditsBtn);
}

filterInput.addEventListener('input', () => {
  filterClearBtn.hidden = !filterInput.value;
  handler.filter(filterInput.value);
});

filterClearBtn.addEventListener('click', () => {
  filterInput.value = '';
  filterClearBtn.hidden = true;
  handler.filter('');
  filterInput.focus();
});

searchMoreBtn.addEventListener('click', () => {
  void runCommand(handler, 'settings.open_url', {url: 'chrome://settings/'});
});

// Sync modal
syncNormalToggle.addEventListener('click', () => {
  if (currentPayload)
    setPref('sync_normal_tabs', !currentPayload.prefs.sync_normal_tabs);
});
syncCloseBtn.addEventListener('click', () => syncDialog.close());

// Container modal
function openContainerDialog(existing?: ContainerItem): void {
  editingContainerId = existing?.id ?? '';
  containerDialogTitle.textContent = existing ? 'Edit Container' : 'New Container';
  containerNameInput.value = existing?.name ?? '';
  draftContainerColor = existing?.color ?? 'blue';
  draftContainerIcon = existing?.icon ?? 'fingerprint';
  containerErrorEl.hidden = true;
  renderContainerPickers();
  containerDialog.showModal();
  containerNameInput.focus();
}

function renderContainerPickers(): void {
  containerColorsEl.replaceChildren();
  for (const c of CONTAINER_COLORS) {
    const swatch = el('button', 'color-swatch');
    swatch.type = 'button';
    swatch.dataset['color'] = c.id;
    swatch.style.background = c.hex;
    swatch.title = c.label;
    swatch.setAttribute('aria-label', c.label);
    swatch.setAttribute('role', 'radio');
    swatch.setAttribute('aria-checked', String(draftContainerColor === c.id));
    swatch.addEventListener('click', () => {
      draftContainerColor = c.id;
      renderContainerPickers();
    });
    containerColorsEl.appendChild(swatch);
  }

  containerIconsEl.replaceChildren();
  for (const ic of CONTAINER_ICONS) {
    const btn = el('button', 'icon-choice');
    btn.type = 'button';
    btn.dataset['icon'] = ic;
    btn.title = ic;
    btn.setAttribute('aria-label', ic);
    btn.setAttribute('role', 'radio');
    btn.setAttribute('aria-checked', String(draftContainerIcon === ic));
    btn.appendChild(svgIcon(ic, 16));
    btn.addEventListener('click', () => {
      draftContainerIcon = ic;
      renderContainerPickers();
    });
    containerIconsEl.appendChild(btn);
  }
}

containerCancelBtn.addEventListener('click', () => containerDialog.close());
containerForm.addEventListener('submit', async (ev) => {
  ev.preventDefault();
  const name = containerNameInput.value.trim();
  if (!name) {
    containerErrorEl.textContent = 'Enter a container name.';
    containerErrorEl.hidden = false;
    return;
  }
  const res = editingContainerId
      ? await runCommand(handler, 'settings.containers.update', {
          id: editingContainerId,
          name,
          color: draftContainerColor,
          icon: draftContainerIcon,
        })
      : await runCommand(handler, 'settings.containers.create', {
          name,
          color: draftContainerColor,
          icon: draftContainerIcon,
        });
  if (!res.ok) {
    containerErrorEl.textContent = res.error ?? 'Failed to save container.';
    containerErrorEl.hidden = false;
    return;
  }
  containerDialog.close();
});

containerDelCancel.addEventListener('click', () => containerDelDialog.close());

async function deleteContainer(
    c: ContainerItem, confirmation?: string, pins?: 'remove'|'keep'): Promise<void> {
  if (deletePending)
    return;
  deletePending = true;
  containerDelConfirm.disabled = true;
  containerDelKeep.disabled = true;
  try {
    const res = await runCommand(handler, 'settings.containers.delete', {id: c.id, confirmation, pins});
    if (res.ok || res.error === 'no-such-container') {
      containerDelDialog.close();
      return;
    }
    if (confirmation && !containerDelDialog.open)
      return;
    const count = res['tab_count'];
    const pinned = Number(res['pinned_count'] ?? 0);
    const token = res['confirmation'];
    containerDelTitle.textContent = `Delete "${c.name}"?`;
    if (res.error === 'confirm-required' && typeof count === 'number' && typeof token === 'string') {
      const changed = confirmation ? 'The open tabs changed. ' : '';
      const impact = count === 0 ? 'No tabs will close.' :
          `Deleting this Container will close ${count} open tab${count === 1 ? '' : 's'}.`;
      const question = pinned === 0 ? '' : pinned === 1 ?
          ' 1 pinned tab uses it. Remove it, or keep it without a Container. You will be signed out there.' :
          ` ${pinned} pinned tabs use it. Remove them, or keep them without a Container. You will be signed out there.`;
      containerDelMsg.textContent = changed + impact + question;
      containerDelConfirm.textContent = pinned ? 'Remove pins' : 'Delete';
      containerDelConfirm.disabled = false;
      containerDelConfirm.onclick = () => void deleteContainer(c, token, pinned ? 'remove' : undefined);
      containerDelKeep.hidden = !pinned;
      containerDelKeep.disabled = false;
      containerDelKeep.onclick = () => void deleteContainer(c, token, 'keep');
    } else {
      containerDelKeep.hidden = true;
      containerDelMsg.textContent = res.error === 'close-vetoed' ?
          'Some tabs are still open. Close them and try again.' :
          res.error?.startsWith('sidebar-') ?
          'The sidebar cannot change now, so its pinned tabs keep this Container.' :
          'Could not delete this Container.';
    }
    if (!containerDelDialog.open)
      containerDelDialog.showModal();
    containerDelCancel.focus();
  } finally {
    deletePending = false;
  }
}

// Search engine add modal
searchAddCancel.addEventListener('click', () => searchAddDialog.close());
searchAddForm.addEventListener('submit', async (ev) => {
  ev.preventDefault();
  const res = await runCommand(handler, 'settings.search.add', {
    name: searchEngineName.value.trim(),
    keyword: searchEngineKeyword.value.trim(),
    url: searchEngineUrl.value.trim(),
  });
  if (!res.ok) {
    searchAddError.textContent = 'Provide a name, keyword, and URL containing %s.';
    searchAddError.hidden = false;
    return;
  }
  searchEngineName.value = '';
  searchEngineKeyword.value = '';
  searchEngineUrl.value = '';
  searchAddError.hidden = true;
  searchAddDialog.close();
});

// Shortcut conflict modal
function finishShortcutConflict(confirm: boolean): void {
  const confirmation = pendingShortcutConfirmation;
  pendingShortcutConfirmation = '';
  conflictDialog.close();
  if (!confirmation)
    return;
  if (confirm) {
    void editShortcut('confirm', {confirmation});
  } else {
    void runCommand(handler, 'settings.shortcuts.cancel', {confirmation});
  }
}

conflictCancelBtn.addEventListener('click', () => finishShortcutConflict(false));
conflictDialog.addEventListener('cancel', (ev) => {
  ev.preventDefault();
  finishShortcutConflict(false);
});
conflictReassignBtn.addEventListener('click', () => finishShortcutConflict(true));

resetAllCancelBtn.addEventListener('click', () => resetAllDialog.close());
resetAllConfirmBtn.addEventListener('click', () => {
  resetAllDialog.close();
  shortcutAlertText = '';
  void runCommand(handler, 'settings.shortcuts.reset_all');
});

// Add languages modal
function renderLanguageAddList(): void {
  languageAddList.replaceChildren();
  const langs = currentPayload?.languages;
  if (!langs) {
    languageAddEmpty.hidden = false;
    languageAddConfirm.disabled = true;
    return;
  }
  const preferredCodes = new Set(langs.preferred.map(item => item.code));
  const query = languageAddSearch.value.trim().toLowerCase();
  const candidates = langs.available.filter(item => {
    if (preferredCodes.has(item.code))
      return false;
    if (!query)
      return true;
    return `${item.display_name} ${item.native_display_name} ${item.code}`.toLowerCase().includes(query);
  });

  for (const item of candidates) {
    const label = el('label', 'language-add-option');
    label.dataset['langCode'] = item.code;
    const cb = document.createElement('input');
    cb.type = 'checkbox';
    cb.value = item.code;
    cb.checked = languageAddSelection.has(item.code);
    cb.addEventListener('change', () => {
      if (cb.checked)
        languageAddSelection.add(item.code);
      else
        languageAddSelection.delete(item.code);
      languageAddConfirm.disabled = languageAddSelection.size === 0;
    });
    const text = el('span', 'row-text');
    text.appendChild(el('span', 'row-label', item.display_name));
    if (item.native_display_name && item.native_display_name !== item.display_name)
      text.appendChild(el('span', 'row-desc', item.native_display_name));
    label.append(cb, text);
    languageAddList.appendChild(label);
  }
  languageAddEmpty.hidden = candidates.length > 0;
  languageAddConfirm.disabled = languageAddSelection.size === 0;
}

function openLanguageAddDialog(): void {
  languageAddSelection = new Set<string>();
  languageAddSearch.value = '';
  renderLanguageAddList();
  languageAddDialog.showModal();
  languageAddSearch.focus();
}

languageAddSearch.addEventListener('input', () => renderLanguageAddList());
languageAddCancel.addEventListener('click', () => languageAddDialog.close());
languageAddForm.addEventListener('submit', async (ev) => {
  ev.preventDefault();
  if (languageAddSelection.size === 0)
    return;
  const codes = Array.from(languageAddSelection);
  const res = await runCommand(handler, 'settings.languages.add', {codes});
  if (res.ok) {
    pendingLangFocus = {code: codes[0] ?? '', target: 'row'};
    languageAddDialog.close();
  }
});

// --- Toggle / row builders ---------------------------------------------------

function makeButtonRow(
    label: string, button: string, action: string): HTMLElement {
  const row = el('div', 'setting-row');
  row.dataset['searchText'] = label.toLowerCase();
  const text = el('div', 'row-text');
  text.appendChild(el('span', 'row-label', label));
  const btn = el('button', 'pill-btn', button);
  btn.type = 'button';
  btn.addEventListener('click', () => {
    void runCommand(handler, action);
  });
  row.append(text, btn);
  return row;
}

function makePolicyNote(id?: string): HTMLElement {
  const note = el('span', 'policy-note');
  if (id)
    note.id = id;
  note.hidden = true;
  note.appendChild(svgIcon('lock', 12));
  note.appendChild(el('span', '', 'Set by policy'));
  return note;
}

function syncPolicyState(
    row: HTMLElement | null,
    control: HTMLButtonElement | HTMLSelectElement | null,
    managed: boolean): void {
  if (row)
    row.dataset['managed'] = String(managed);
  if (control)
    control.disabled = managed;
  const note = row?.querySelector<HTMLElement>('.policy-note');
  if (note)
    note.hidden = !managed;
}

function makeToggleRow(
    id: string,
    label: string,
    desc: string,
    prefKey: keyof SettingsPrefs,
    dependsOn?: keyof SettingsPrefs): HTMLElement {
  const row = el('div', 'setting-row');
  row.dataset['settingId'] = id;
  row.dataset['searchText'] = `${label} ${desc}`.toLowerCase();
  if (dependsOn)
    row.dataset['dependsOn'] = dependsOn;

  const text = el('div', 'row-text');
  text.appendChild(el('span', 'row-label', label));
  if (desc)
    text.appendChild(el('span', 'row-desc', desc));
  text.appendChild(makePolicyNote());

  const sw = el('button', 'switch');
  sw.id = `pref-${id}`;
  sw.type = 'button';
  sw.setAttribute('role', 'switch');
  sw.setAttribute('aria-label', label);
  sw.dataset['prefKey'] = prefKey;
  sw.addEventListener('click', () => {
    if (!currentPayload || sw.disabled)
      return;
    const cur = Boolean(currentPayload.prefs[prefKey]);
    setPref(prefKey, !cur);
  });

  row.append(text, sw);
  return row;
}

function buildPanesOnce(): void {
  if (panesBuilt)
    return;
  panesBuilt = true;
  panesRoot.replaceChildren();

  // 1. General
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-general';
    pane.dataset['pane'] = 'general';
    pane.dataset['filterTitle'] = 'General';
    pane.appendChild(el('h2', 'pane-heading', 'General'));

    const banner = el('div', 'default-banner');
    banner.id = 'default-browser-banner';
    banner.dataset['searchText'] = 'default browser make open desktop default';
    const bText = el('div', 'row-text');
    bText.appendChild(el('span', 'row-label', 'Open Desktop works best as your default browser'));
    const bBtn = el('button', 'pill-btn', 'Set as Default');
    bBtn.id = 'set-default-browser-btn';
    bBtn.type = 'button';
    bBtn.addEventListener('click', () => {
      void runCommand(handler, 'settings.set_default_browser');
    });
    banner.append(bText, bBtn);
    pane.appendChild(banner);

    const syncCard = el('div', 'card');
    const syncRow = el('div', 'setting-row');
    syncRow.dataset['searchText'] = 'account sync normal tabs devices';
    const syncText = el('div', 'row-text');
    syncText.appendChild(el('span', 'row-label', 'Take Open Desktop with you'));
    const syncDesc = el('span', 'row-desc', 'Choose whether to include normal tabs in device sync.');
    syncDesc.id = 'general-sync-desc';
    syncText.appendChild(syncDesc);
    const syncBtn = el('button', 'pill-btn primary-btn', 'Configure Sync...');
    syncBtn.id = 'general-sync-btn';
    syncBtn.type = 'button';
    syncBtn.addEventListener('click', () => syncDialog.showModal());
    syncRow.append(syncText, syncBtn);
    syncCard.appendChild(syncRow);
    pane.appendChild(syncCard);

    const importCard = el('div', 'card');
    const importRow = el('div', 'setting-row');
    importRow.dataset['searchText'] = 'import browser bookmarks history tabs spaces';
    const importText = el('div', 'row-text');
    importText.append(
        el('span', 'row-label', 'Import from another browser'),
        el('span', 'row-desc', 'Bring over bookmarks. Some browsers also have a sidebar and history.'));
    const importBtn = el('button', 'pill-btn', 'Import...');
    importBtn.id = 'general-import-btn';
    importBtn.type = 'button';
    importBtn.addEventListener('click', () => {
      void runCommand(handler, 'settings.open_import');
    });
    importRow.append(importText, importBtn);
    importCard.appendChild(importRow);
    pane.appendChild(importCard);

    const startupCard = el('div', 'card');
    startupCard.appendChild(el('div', 'card-title', 'Startup'));
    const restoreRow = makeToggleRow(
        'restore-session',
        'Open previous windows and tabs',
        'Reopen your previous windows and unpinned tabs on startup, while Spaces and pinned tabs always stay.',
        'restore_session');
    restoreRow.id = 'row-restore-session';
    startupCard.appendChild(restoreRow);
    const continueRow = makeToggleRow(
        'continue-left-off',
        'Select the last active tab in each Space',
        'After a restart, switching to another Space opens the tab you last viewed there.',
        'continue_where_left_off',
        'restore_session');
    continueRow.id = 'row-continue-left-off';
    continueRow.dataset['searchText'] += ' continue where you left off startup';
    startupCard.appendChild(continueRow);
    startupCard.appendChild(makeToggleRow(
        'check-default',
        'Always check if Open Desktop is your default browser',
        '',
        'check_default_browser'));
    startupCard.appendChild(makeToggleRow(
        'warn-quit',
        'Warn before quitting with shortcut',
        '',
        'warn_on_quit'));
    startupCard.appendChild(makeToggleRow(
        'library-enabled',
        'Enable Library',
        '',
        'library_enabled'));
    pane.appendChild(startupCard);

    const protection = el('div', 'card');
    protection.append(
        el('div', 'card-title', 'Privacy'),
        makeToggleRow('adblock', 'Block ads and trackers',
                      'Change blocking for individual sites in Site Control.', 'adblock'));
    pane.appendChild(protection);

    const dlCard = el('div', 'card');
    dlCard.appendChild(el('div', 'card-title', 'Downloads'));
    const dlLocRow = el('div', 'setting-row');
    dlLocRow.id = 'row-download-dir';
    dlLocRow.dataset['searchText'] = 'download location save files folder directory';
    const dlText = el('div', 'row-text');
    dlText.appendChild(el('span', 'row-label', 'Download location'));
    const dlPath = el('span', 'row-desc');
    dlPath.id = 'general-download-path';
    dlText.appendChild(dlPath);
    dlText.appendChild(makePolicyNote('download-dir-policy'));
    const dlBtn = el('button', 'pill-btn', 'Change');
    dlBtn.id = 'general-download-change';
    dlBtn.type = 'button';
    dlBtn.addEventListener('click', () => {
      if (dlBtn.disabled)
        return;
      void runCommand(handler, 'settings.downloads.choose_dir');
    });
    dlLocRow.append(dlText, dlBtn);
    dlCard.appendChild(dlLocRow);
    const dlPromptRow = makeToggleRow(
        'download-prompt',
        'Ask where to save each file',
        'Choose a folder before each download starts.',
        'download_prompt');
    dlPromptRow.id = 'row-download-prompt';
    dlCard.appendChild(dlPromptRow);
    pane.appendChild(dlCard);

    const updCard = el('div', 'card');
    updCard.appendChild(el('div', 'card-title', 'Updates'));
    const updRow = el('div', 'setting-row');
    updRow.dataset['searchText'] = 'updates version about chromium';
    const updText = el('div', 'row-text');
    updText.appendChild(el('span', 'row-label', 'Open Desktop'));
    const updVer = el('span', 'row-desc');
    updVer.id = 'general-version-text';
    updText.appendChild(updVer);
    const updBtn = el('button', 'pill-btn', 'About');
    updBtn.type = 'button';
    updBtn.addEventListener('click', () => {
      void runCommand(handler, 'settings.open_about');
    });
    updRow.append(updText, updBtn);
    updCard.appendChild(updRow);
    if (currentPayload?.mac) {
      const updItems = el('div');
      updItems.id = 'general-updates';
      const updProblem = el('div', 'setting-row');
      updProblem.id = 'general-update-problem';
      updItems.append(
          updProblem,
          makeToggleRow(
              'update-automatic', 'Automatic updates',
              'Downloads updates and installs them when you quit',
              'update_automatic'),
          makeButtonRow('Check for updates', 'Check now', 'settings.open_about'));
      updCard.appendChild(updItems);
    }
    updCard.append(
        makeToggleRow(
            'news-after-update', 'Open What’s new after an update',
            'Only when a version brings new features',
            'news_after_update'),
        makeButtonRow('What’s new', 'Open', 'settings.release_notes'));
    pane.appendChild(updCard);

    panesRoot.appendChild(pane);
  }

  // 2. Appearance
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-appearance';
    pane.dataset['pane'] = 'appearance';
    pane.dataset['filterTitle'] = 'Appearance';
    pane.appendChild(el('h2', 'pane-heading', 'Appearance'));

    const layoutCard = el('div', 'card');
    layoutCard.dataset['searchText'] = 'browser layout single toolbar multiple toolbars collapsed sidebar';
    layoutCard.appendChild(el('div', 'card-title', 'Browser Layout'));
    const grid = el('div', 'layout-grid');
    grid.setAttribute('role', 'radiogroup');
    grid.setAttribute('aria-label', 'Browser layout');
    for (const [id, title] of [
      ['single', 'Single toolbar'],
      ['multiple', 'Multiple toolbars'],
      ['collapsed', 'Collapsed toolbar'],
    ] as const) {
      const opt = el('button', 'layout-option');
      opt.type = 'button';
      opt.setAttribute('role', 'radio');
      opt.dataset['layout'] = id;
      opt.appendChild(layoutThumbnail(id));
      opt.appendChild(el('span', '', title));
      opt.addEventListener('click', () => {
        handler.selectLayout(id);
      });
      grid.appendChild(opt);
    }
    layoutCard.appendChild(grid);
    pane.appendChild(layoutCard);

    const sbCard = el('div', 'card');
    sbCard.appendChild(el('div', 'card-title', 'Sidebar & Compact Mode'));
    sbCard.appendChild(makeToggleRow(
        'sidebar-right',
        'Show sidebar on the right',
        'Dock the vertical tab strip and Library on the right edge.',
        'sidebar_on_right'));
    sbCard.appendChild(makeToggleRow(
        'compact',
        'Compact Mode',
        'Auto-hide the sidebar and toolbar until hovered.',
        'compact'));
    sbCard.appendChild(makeToggleRow(
        'compact-flash',
        'Show sidebar after exiting fullscreen',
        'Briefly reveal the sidebar when leaving fullscreen in Compact Mode.',
        'compact_flash',
        'compact'));
    sbCard.appendChild(makeToggleRow(
        'newtab-vertical',
        'Show New Tab button in sidebar',
        '',
        'show_newtab_vertical'));
    sbCard.appendChild(makeToggleRow(
        'newtab-top',
        'Show New Tab button at top of tab list',
        '',
        'show_newtab_button_top'));
    pane.appendChild(sbCard);

    panesRoot.appendChild(pane);
  }

  // 3. Tabs
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-tabs';
    pane.dataset['pane'] = 'tabs';
    pane.dataset['filterTitle'] = 'Tabs';
    pane.appendChild(el('h2', 'pane-heading', 'Tabs'));

    const navCard = el('div', 'card');
    navCard.appendChild(el('div', 'card-title', 'New & Pinned Tabs'));
    navCard.appendChild(makeToggleRow(
        'replace-newtab',
        'Use the command bar for new tabs',
        'Open the floating URL command bar instead of a blank tab.',
        'replace_newtab'));
    navCard.appendChild(makeToggleRow(
        'open-pinned-newtab',
        'Open other sites from pinned tabs in a new tab',
        '',
        'open_pinned_in_new_tab'));

    const closeRow = el('div', 'setting-row');
    closeRow.dataset['searchText'] = 'when closing pinned tab reset unload switch';
    const closeText = el('div', 'row-text');
    closeText.appendChild(el('span', 'row-label', 'When closing a pinned tab'));
    closeText.appendChild(el('span', 'row-desc', 'Choose what happens when you close a pinned tab.'));
    const closeSel = el('select', 'pill-select');
    closeSel.id = 'pref-pinned-close';
    for (const [val, label] of [
      ['reset-unload-switch', 'Reset, unload & switch'],
      ['unload-switch', 'Unload & switch'],
      ['reset-switch', 'Reset & switch'],
      ['switch', 'Switch to next tab'],
      ['reset', 'Reset to pinned URL'],
      ['close', 'Close tab'],
    ]) {
      const opt = document.createElement('option');
      opt.value = val ?? 'reset-unload-switch';
      opt.textContent = label ?? '';
      closeSel.appendChild(opt);
    }
    closeSel.addEventListener('change', () => setPref('pinned_close_behavior', closeSel.value));
    closeRow.append(closeText, closeSel);
    navCard.appendChild(closeRow);
    pane.appendChild(navCard);

    const archiveCard = el('div', 'card');
    archiveCard.appendChild(el('div', 'card-title', 'Archive'));
    const archiveRow = el('div', 'setting-row');
    archiveRow.dataset['searchText'] = 'archive unused tabs after hours days never automatic clean sidebar';
    const archiveText = el('div', 'row-text');
    archiveText.appendChild(el('span', 'row-label', 'Archive unused tabs after'));
    archiveText.appendChild(el('span', 'row-desc',
        'Unused tabs move to the Archive in the Library. Pinned tabs, Essentials and tabs in folders stay.'));
    const archiveSel = el('select', 'pill-select');
    archiveSel.id = 'pref-archive-hours';
    archiveSel.setAttribute('aria-label', 'Archive unused tabs after');
    for (const hours of [12, 24, 168, 720, 0])
      archiveSel.append(new Option(hours ? hoursLabel(hours) : 'Never', String(hours)));
    archiveSel.addEventListener('change', () => setPref('archive_hours', Number(archiveSel.value)));
    archiveRow.append(archiveText, archiveSel);
    archiveCard.appendChild(archiveRow);
    pane.appendChild(archiveCard);

    const behCard = el('div', 'card');
    behCard.appendChild(el('div', 'card-title', 'Behavior & Spaces'));
    behCard.appendChild(makeToggleRow(
        'select-recent',
        'Switch to recently used tab on close',
        '',
        'select_recently_used'));
    behCard.appendChild(makeToggleRow(
        'rename-tabs',
        'Allow renaming tabs',
        'Double-click a tab in the sidebar to assign a custom title.',
        'rename_tabs'));
    behCard.appendChild(makeToggleRow(
        'separate-essentials',
        'Container-specific Essentials',
        'Keep Essentials separate per Space container.',
        'separate_essentials'));
    behCard.appendChild(makeToggleRow(
        'wrap-around',
        'Wrap around when switching Spaces',
        '',
        'wrap_around'));
    pane.appendChild(behCard);

    panesRoot.appendChild(pane);
  }

  // 4. Containers
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-containers';
    pane.dataset['pane'] = 'containers';
    pane.dataset['filterTitle'] = 'Containers';
    const headRow = el('div', 'setting-row');
    headRow.style.padding = '0';
    headRow.style.borderTop = 'none';
    const headText = el('div', 'row-text');
    headText.appendChild(el('h2', 'pane-heading', 'Containers'));
    headText.appendChild(el('span', 'row-desc', 'Isolate cookies and sessions across tabs and Spaces. Drag or press Alt+Up/Down to reorder.'));
    const addBtn = el('button', 'pill-btn primary-btn', '+ Add Container');
    addBtn.id = 'containers-add-btn';
    addBtn.type = 'button';
    addBtn.addEventListener('click', () => openContainerDialog());
    headRow.append(headText, addBtn);
    pane.appendChild(headRow);

    const listCard = el('div', 'card');
    listCard.id = 'containers-list';
    listCard.dataset['searchText'] = 'containers isolate cookies personal work banking shopping';
    pane.appendChild(listCard);

    panesRoot.appendChild(pane);
  }

  // 5. Links
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-links';
    pane.dataset['pane'] = 'links';
    pane.dataset['filterTitle'] = 'Links';
    pane.appendChild(el('h2', 'pane-heading', 'Links'));

    const littleCard = el('div', 'card');
    littleCard.appendChild(el('div', 'card-title', 'Little Open'));
    const extRow = el('div', 'setting-row');
    extRow.dataset['searchText'] = 'open external links in little open window';
    const extText = el('div', 'row-text');
    extText.appendChild(el('span', 'row-label', 'Open external links in Little Open'));
    extText.appendChild(el('span', 'row-desc', 'Links clicked in other apps open in a lightweight floating window.'));
    const extSw = el('button', 'switch');
    extSw.id = 'pref-little-external';
    extSw.type = 'button';
    extSw.setAttribute('role', 'switch');
    extSw.setAttribute('aria-label', 'Open external links in Little Open');
    extSw.addEventListener('click', () => {
      if (!currentPayload)
        return;
      const on = currentPayload.prefs.default_external_route === 'little-window';
      setPref('default_external_route', on ? 'most-recent-space' : 'little-window');
    });
    extRow.append(extText, extSw);
    littleCard.appendChild(extRow);

    const scRow = el('div', 'setting-row');
    scRow.dataset['searchText'] = 'new little open window shortcut';
    const scText = el('div', 'row-text');
    scText.appendChild(el('span', 'row-label', 'New Little Open Window'));
    const scDesc = el('span', 'row-desc');
    scDesc.append('Shortcut: ');
    const scPill = el('span', 'kbd-pill');
    scPill.id = 'links-little-shortcut';
    scDesc.appendChild(scPill);
    scText.appendChild(scDesc);
    const openLittleBtn = el('button', 'pill-btn', 'Open Window');
    openLittleBtn.id = 'links-open-little-btn';
    openLittleBtn.type = 'button';
    openLittleBtn.addEventListener('click', () => {
      void runCommand(handler, 'settings.open_little');
    });
    scRow.append(scText, openLittleBtn);
    littleCard.appendChild(scRow);
    pane.appendChild(littleCard);

    const peekCard = el('div', 'card');
    peekCard.appendChild(el('div', 'card-title', 'Peek'));
    peekCard.appendChild(makeToggleRow(
        'peek-other-sites',
        'Open links to other sites in Peek',
        'For links in pinned tabs and Essentials. Sign-in pages open in their own tab.',
        'peek_other_sites'));
    peekCard.appendChild(makeToggleRow(
        'peek-shift',
        'Open links in Peek with Shift+click',
        'When this is off, Shift+click opens a new window.',
        'peek_shift_click'));
    const modRow = el('div', 'setting-row');
    modRow.dataset['searchText'] = 'peek activation modifier click link preview';
    const modText = el('div', 'row-text');
    modText.appendChild(el('span', 'row-label', 'Other click modifier'));
    modText.appendChild(el('span', 'row-desc', 'Hold this key and click a link to open it in Peek.'));
    const modGroup = el('div', 'controls-row');
    modGroup.id = 'pref-glance-modifier';
    const mac = isMacPlatform();
    for (const [val, label] of [
      ['alt', mac ? 'Option' : 'Alt'],
      ['ctrl', 'Ctrl'],
      ['meta', mac ? 'Cmd' : 'Super'],
      ['none', 'Off'],
    ] as const) {
      const btn = el('button', 'pill-btn', label);
      btn.type = 'button';
      btn.dataset['glanceMod'] = val;
      btn.addEventListener('click', () => setPref('glance_modifier', val));
      modGroup.appendChild(btn);
    }
    modRow.append(modText, modGroup);
    peekCard.appendChild(modRow);
    pane.appendChild(peekCard);

    const routeCard = el('div', 'card');
    routeCard.appendChild(el('div', 'card-title', 'Space Routing'));
    const routeRow = el('div', 'setting-row');
    routeRow.dataset['searchText'] = 'space routing rules urls air traffic';
    const routeText = el('div', 'row-text');
    routeText.appendChild(el('span', 'row-label', 'Route URLs to Spaces'));
    routeText.appendChild(el('span', 'row-desc', 'Automatically send matching URLs to a specific Space or container.'));
    const routeBtn = el('button', 'pill-btn', 'Configure Space Routing');
    routeBtn.id = 'links-space-routing-btn';
    routeBtn.type = 'button';
    routeBtn.addEventListener('click', () => {
      void runCommand(handler, 'settings.open_space_routing');
    });
    routeRow.append(routeText, routeBtn);
    routeCard.appendChild(routeRow);
    pane.appendChild(routeCard);

    panesRoot.appendChild(pane);
  }

  // 6. Search
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-search';
    pane.dataset['pane'] = 'search';
    pane.dataset['filterTitle'] = 'Search';
    pane.appendChild(el('h2', 'pane-heading', 'Search'));

    const defCard = el('div', 'card');
    defCard.appendChild(el('div', 'card-title', 'Default Search Engine'));
    const defRow = el('div', 'setting-row');
    defRow.dataset['searchText'] = 'default search engine provider';
    const defText = el('div', 'row-text');
    defText.appendChild(el('span', 'row-label', 'Default engine'));
    defText.appendChild(el('span', 'row-desc', 'Used when searching from the command bar or address bar.'));
    const defSel = el('select', 'pill-select');
    defSel.id = 'search-default-select';
    defSel.addEventListener('change', () => {
      void runCommand(handler, 'settings.search.set_default', {id: defSel.value});
    });
    defRow.append(defText, defSel);
    defCard.appendChild(defRow);
    const suggestRow = makeToggleRow(
        'search-suggest',
        'Show search suggestions',
        'Show suggestions from your default search engine as you type.',
        'search_suggest_enabled');
    suggestRow.id = 'row-search-suggest';
    suggestRow.dataset['searchText'] += ' autocomplete query';
    defCard.appendChild(suggestRow);
    const siteSearchRow = makeToggleRow(
        'site-search',
        'Search a site with Tab',
        'Press Tab after a site name or shortcut to search inside that site.',
        'site_search_enabled');
    siteSearchRow.id = 'row-site-search';
    siteSearchRow.dataset['searchText'] += ' keyword shortcut site search';
    defCard.appendChild(siteSearchRow);
    // The command bar says this once.
    const barRow = el('div', 'setting-row');
    barRow.id = 'search-results-info';
    barRow.dataset['searchText'] = 'command bar results open tabs history bookmarks';
    const barText = el('div', 'row-text');
    barText.appendChild(el('span', 'row-label', 'Command bar results'));
    barText.appendChild(el('span', 'row-desc', 'They come from your open tabs, history, bookmarks and search engine.'));
    barRow.appendChild(barText);
    defCard.appendChild(barRow);
    pane.appendChild(defCard);

    const engCard = el('div', 'card');
    const engHead = el('div', 'setting-row');
    engHead.style.borderTop = 'none';
    engHead.dataset['searchText'] = 'search engines shortcuts keywords';
    engHead.appendChild(el('span', 'card-title', 'Search Shortcuts'));
    const addEngBtn = el('button', 'pill-btn', '+ Add Engine');
    addEngBtn.id = 'search-add-btn';
    addEngBtn.type = 'button';
    addEngBtn.addEventListener('click', () => {
      searchAddError.hidden = true;
      searchAddDialog.showModal();
      searchEngineName.focus();
    });
    engHead.appendChild(addEngBtn);
    engCard.appendChild(engHead);

    const engError = el('div', 'form-error');
    engError.id = 'search-keyword-error';
    engError.hidden = true;
    engCard.appendChild(engError);

    const engList = el('div');
    engList.id = 'search-engines-list';
    engCard.appendChild(engList);
    pane.appendChild(engCard);

    panesRoot.appendChild(pane);
  }

  // 7. Integrations
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-integrations';
    pane.dataset['pane'] = 'integrations';
    pane.dataset['filterTitle'] = 'Integrations';
    pane.appendChild(el('h2', 'pane-heading', 'Integrations'));

    const calCard = el('div', 'card');
    calCard.id = 'card-integrations-calendar';
    calCard.appendChild(el('div', 'card-title', 'Google Calendar'));
    const calRow = makeToggleRow(
        'integrations-calendar',
        'Show meetings from Google Calendar',
        'Reads today’s events from your Google Calendar session and keeps them on this computer.',
        'calendar_enabled');
    calRow.id = 'row-integrations-calendar';
    calRow.dataset['searchText'] += ' integrations google calendar meetings agenda events';
    calCard.appendChild(calRow);

    const remRow = el('div', 'setting-row');
    remRow.id = 'row-calendar-reminder';
    remRow.dataset['dependsOn'] = 'calendar_enabled';
    remRow.dataset['searchText'] =
        'integrations google calendar meeting reminder notification off 1 5 10 minutes before';
    const remText = el('div', 'row-text');
    remText.appendChild(el('span', 'row-label', 'Meeting reminder'));
    remText.appendChild(el('span', 'row-desc',
        'Send a notification before an upcoming meeting starts.'));
    const remSel = el('select', 'pill-select');
    remSel.id = 'pref-calendar-reminder';
    remSel.setAttribute('aria-label', 'Meeting reminder');
    for (const [val, label] of [
      ['0', 'Off'],
      ['1', '1 minute before'],
      ['5', '5 minutes before'],
      ['10', '10 minutes before'],
    ] as const) {
      remSel.append(new Option(label, val));
    }
    remSel.addEventListener('change', () => setPref('calendar_reminder_minutes', Number(remSel.value)));
    remRow.append(remText, remSel);
    calCard.appendChild(remRow);
    pane.appendChild(calCard);

    const ghCard = el('div', 'card');
    ghCard.id = 'card-integrations-github';
    ghCard.appendChild(el('div', 'card-title', 'GitHub'));
    const ghRow = makeToggleRow(
        'integrations-github',
        'Show pull requests and issues from GitHub',
        'Reads your pull requests and issues from your GitHub session and keeps them on this computer.',
        'github_enabled');
    ghRow.id = 'row-integrations-github';
    ghRow.dataset['searchText'] += ' integrations github pull requests issues live folders';
    ghCard.appendChild(ghRow);
    pane.appendChild(ghCard);

    panesRoot.appendChild(pane);
  }

  // 8. Language
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-language';
    pane.dataset['pane'] = 'language';
    pane.dataset['filterTitle'] = 'Language';
    pane.appendChild(el('h2', 'pane-heading', 'Language'));

    const displayCard = el('div', 'card');
    displayCard.appendChild(el('div', 'card-title', 'Display language'));
    const row = el('div', 'setting-row');
    row.id = 'row-app-language';
    row.dataset['searchText'] = 'display browser application language locale system settings';
    const text = el('div', 'row-text');
    text.appendChild(el('span', 'row-label', 'Display language'));
    const displayDesc = el('span', 'row-desc', 'Changes apply after you restart Open Desktop.');
    displayDesc.id = 'language-display-desc';
    text.appendChild(displayDesc);
    text.appendChild(makePolicyNote('app-locale-policy'));
    const displayValue = el('span', 'display-language-value');
    displayValue.id = 'language-display-value';
    displayValue.hidden = true;
    const sel = el('select', 'pill-select');
    sel.id = 'language-select';
    sel.setAttribute('aria-label', 'Display language');
    sel.addEventListener('change', () => setPref('app_locale', sel.value));
    row.append(text, displayValue, sel);
    displayCard.appendChild(row);
    pane.appendChild(displayCard);

    const prefCard = el('div', 'card');
    const prefHead = el('div', 'setting-row card-header-row');
    prefHead.id = 'row-preferred-languages';
    prefHead.dataset['searchText'] = 'preferred website languages order add remove move';
    const prefText = el('div', 'row-text');
    prefText.appendChild(el('div', 'card-title', 'Preferred languages'));
    const prefDesc = el('span', 'row-desc',
        'Order languages for websites. Reorder with the buttons or Alt+Up and Alt+Down.');
    prefDesc.id = 'preferred-languages-desc';
    prefText.appendChild(prefDesc);
    prefText.appendChild(makePolicyNote('languages-policy-note'));
    const addLangBtn = el('button', 'pill-btn', 'Add language');
    addLangBtn.id = 'languages-add-btn';
    addLangBtn.type = 'button';
    addLangBtn.addEventListener('click', () => {
      if (!addLangBtn.disabled)
        openLanguageAddDialog();
    });
    prefHead.append(prefText, addLangBtn);
    prefCard.appendChild(prefHead);

    const prefList = el('div');
    prefList.id = 'preferred-languages-list';
    prefList.setAttribute('role', 'list');
    prefList.setAttribute('aria-label', 'Preferred languages');
    prefCard.appendChild(prefList);
    pane.appendChild(prefCard);

    const spellCard = el('div', 'card');
    spellCard.appendChild(el('div', 'card-title', 'Spell check'));
    const spellRow = makeToggleRow(
        'spellcheck-enabled',
        'Check for spelling errors',
        'Check spelling as you type in text fields.',
        'spellcheck_enabled');
    spellRow.id = 'row-spellcheck-enabled';
    spellRow.dataset['searchText'] += ' spell check spellcheck dictionary';
    spellCard.appendChild(spellRow);

    const spellLangSection = el('div');
    spellLangSection.id = 'spellcheck-languages-section';
    spellLangSection.dataset['searchText'] = 'spell check languages dictionary';
    spellLangSection.appendChild(el('div', 'spellcheck-subhead', 'Use spell check for'));
    const spellLangList = el('div');
    spellLangList.id = 'spellcheck-languages-list';
    spellLangList.setAttribute('role', 'list');
    spellLangList.setAttribute('aria-label', 'Spell check languages');
    spellLangSection.appendChild(spellLangList);
    spellCard.appendChild(spellLangSection);
    pane.appendChild(spellCard);

    panesRoot.appendChild(pane);
  }

  // 8. Shortcuts (excluded from global Settings filter!)
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-shortcuts';
    pane.dataset['pane'] = 'shortcuts';
    pane.dataset['filterExclude'] = 'true';
    pane.dataset['filterTitle'] = 'Keyboard Shortcuts';
    pane.appendChild(el('h2', 'pane-heading', 'Keyboard Shortcuts'));

    const layout = el('div', 'shortcuts-layout');
    const main = el('div', 'shortcuts-main');

    const toolbar = el('div', 'shortcuts-toolbar');
    const searchBox = el('div', 'shortcuts-search-box');
    searchBox.appendChild(svgIcon('search', 14));
    const searchIn = document.createElement('input');
    searchIn.id = 'shortcuts-search';
    searchIn.type = 'search';
    searchIn.placeholder = 'Search shortcuts';
    searchIn.addEventListener('input', () => {
      shortcutsQuery = searchIn.value;
      updateShortcutsList();
    });
    searchBox.appendChild(searchIn);
    toolbar.appendChild(searchBox);

    const alertEl = el('div', 'shortcuts-alert');
    alertEl.id = 'shortcuts-alert';
    alertEl.setAttribute('role', 'alert');
    alertEl.hidden = true;

    const groups = el('div', 'shortcuts-groups');
    groups.id = 'shortcuts-groups';

    main.append(toolbar, alertEl, groups);

    // Pointer-following keycap aside with Reset All & Extensions actions
    const aside = el('aside', 'shortcuts-aside');
    aside.id = 'shortcuts-aside';
    const artRow = el('div', 'art-keycaps');
    const artMod = el('div', 'art-keycap', isMacPlatform() ? '⌘' : 'Ctrl');
    const art = el('div', 'art-keycap', 'K');
    art.id = 'shortcuts-art-keycap';
    artRow.append(artMod, art);
    const artHeading = el('h3', 'aside-heading', 'Keyboard Shortcuts');
    const artHint = el('span', 'muted', 'Select a shortcut, then click its keys to record new ones. Press Backspace to remove it or Escape to cancel.');
    artHint.id = 'shortcuts-art-hint';

    const resetAllBtn = el('button', 'pill-btn aside-btn', 'Reset All');
    resetAllBtn.id = 'shortcuts-reset-all';
    resetAllBtn.type = 'button';
    resetAllBtn.addEventListener('click', () => {
      shortcutAlertText = '';
      if (!resetAllDialog.open)
        resetAllDialog.showModal();
    });

    const extBtn = el('button', 'pill-btn aside-btn', 'Extension Shortcuts');
    extBtn.id = 'shortcuts-extensions-btn';
    extBtn.type = 'button';
    extBtn.addEventListener('click', () => {
      void runCommand(handler, 'settings.open_url', {url: 'chrome://extensions/shortcuts'});
    });

    aside.append(artRow, artHeading, artHint, resetAllBtn, extBtn);

    pane.addEventListener('pointermove', (ev) => {
      const rect = aside.getBoundingClientRect();
      if (!rect.width || !rect.height)
        return;
      const dx = Math.max(-1, Math.min(1, (ev.clientX - (rect.left + rect.width / 2)) / 240));
      const dy = Math.max(-1, Math.min(1, (ev.clientY - (rect.top + rect.height / 2)) / 240));
      art.style.transform = `perspective(360px) rotateY(${dx * 14}deg) rotateX(${-dy * 14}deg)`;
    });

    layout.append(main, aside);
    pane.appendChild(layout);
    panesRoot.appendChild(pane);
  }

  // Agents
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-agents';
    pane.dataset['pane'] = 'agents';
    pane.dataset['filterTitle'] = 'Agents';
    pane.appendChild(el('h2', 'pane-heading', 'Agents'));
    pane.appendChild(el('p', 'row-desc',
        'Programs such as Claude Code and Codex can use this browser in a Space of their own. Open asks you the first time, and again when it sees that a step would buy, send or delete something.'));
    const listCard = el('div', 'card');
    listCard.id = 'agents-list';
    listCard.dataset['searchText'] = 'agents ai mcp claude code codex automation access approval blocked remove';
    pane.appendChild(listCard);
    pane.appendChild(el('p', 'row-desc',
        'Read: open and read pages with your sign-ins. Interact: also click, type, download and add files you pick. ' +
        'Full: also use your other Spaces and cookies. No agent can read saved passwords, private windows or other profiles. ' +
        'Open cannot see every purchase, message or deletion. A page can act when a link only opens, through a live connection or a call, in a background worker, more than five seconds later, or in another tab. ' +
        'It can also copy a password into its text, where an agent can read it. ' +
        'On a site where you allow ordinary requests, it can also act while the agent types, or behind a false label.'));
    panesRoot.appendChild(pane);
  }

  // 9. Advanced
  {
    const pane = el('section', 'settings-pane');
    pane.id = 'pane-advanced';
    pane.dataset['pane'] = 'advanced';
    pane.dataset['filterTitle'] = 'Advanced';
    pane.appendChild(el('h2', 'pane-heading', 'Advanced'));

    const behCard = el('div', 'card');
    behCard.appendChild(el('div', 'card-title', 'Window & Privacy'));
    behCard.appendChild(makeToggleRow(
        'window-drag',
        'Drag window from top content area',
        '',
        'window_drag_enabled'));
    behCard.appendChild(makeToggleRow(
        'loading-indicator',
        'Show top loading progress indicator',
        '',
        'loading_indicator'));
    behCard.appendChild(makeToggleRow(
        'gpc',
        'Send Global Privacy Control signal',
        'Tell websites not to sell or share your personal data.',
        'gpc_enabled'));
    const mediaRow = makeToggleRow(
        'protected-media',
        'Play protected media',
        PROTECTED_MEDIA_DESC,
        'protected_media_enabled');
    mediaRow.id = 'row-protected-media';
    const retry = el('button', 'pill-btn', 'Retry');
    retry.type = 'button';
    retry.id = 'protected-media-retry';
    retry.addEventListener('click', () => {
      void runCommand(handler, 'settings.retry_protected_media', {});
    });
    mediaRow.lastElementChild!.before(retry);
    behCard.appendChild(mediaRow);
    const autoPipRow = makeToggleRow(
        'auto-pip',
        'Open videos in Picture in Picture when you leave the tab',
        '',
        'auto_pip');
    autoPipRow.id = 'row-auto-pip';
    behCard.appendChild(autoPipRow);
    pane.appendChild(behCard);

    const perfCard = el('div', 'card');
    perfCard.appendChild(el('div', 'card-title', 'Performance'));
    perfCard.appendChild(makeToggleRow(
        'recommended-perf',
        'Use recommended performance settings',
        'These settings are tailored to your computer hardware and operating system.',
        'recommended_perf'));
    const hwRow = makeToggleRow(
        'hw-accel',
        'Use hardware acceleration when available',
        'Uses GPU compositing for smoother rendering.',
        'hw_accel_enabled');
    hwRow.id = 'row-hw-accel';
    perfCard.appendChild(hwRow);
    pane.appendChild(perfCard);

    const moreCard = el('div', 'card');
    moreCard.appendChild(el('div', 'card-title', 'More settings'));
    const moreRow = el('div', 'setting-row');
    moreRow.dataset['searchText'] = 'more browser settings advanced';
    const moreText = el('div', 'row-text');
    moreText.appendChild(el('span', 'row-label', 'Browser settings'));
    moreText.appendChild(el('span', 'row-desc', 'Open additional browser settings in a tab.'));
    const moreBtn = el('button', 'pill-btn', 'Open');
    moreBtn.type = 'button';
    moreBtn.addEventListener('click', () => {
      void runCommand(handler, 'settings.open_url', {url: 'chrome://settings/'});
    });
    moreRow.append(moreText, moreBtn);
    moreCard.appendChild(moreRow);
    pane.appendChild(moreCard);

    panesRoot.appendChild(pane);
  }
}

// --- Shortcuts recording & rendering -----------------------------------------

function normalizeRecordedKey(ev: KeyboardEvent): string | null {
  const k = ev.key;
  if (k === 'Control' || k === 'Shift' || k === 'Alt' || k === 'Meta' || k === 'OS')
    return null;
  if (/^F([1-9]|1[0-2])$/.test(k))
    return k;
  if (k === 'ArrowUp' || k === 'ArrowDown' || k === 'ArrowLeft' || k === 'ArrowRight' ||
      k === 'Tab' || k === 'Enter' || k === 'Home' || k === 'End' ||
      k === 'PageUp' || k === 'PageDown' || k === 'Space' || k === ' ')
    return k === ' ' ? 'Space' : k;
  if (k.length === 1 && /[a-zA-Z0-9,\.\-\/\[\]\\;='`]/.test(k))
    return k.toLowerCase();
  // Shift changes the printable character. The native parser supports both
  // forms and stores the underlying key and modifiers separately.
  if (k.length === 1 && '{}<>_+:?~|"'.includes(k))
    return k;
  if (ev.code.startsWith('Key') && ev.code.length === 4)
    return ev.code.slice(3).toLowerCase();
  if (ev.code.startsWith('Digit') && ev.code.length === 6)
    return ev.code.slice(5);
  return null;
}

let renderingShortcuts = false;

function stopShortcutRecording(): void {
  if (!recordingAction)
    return;
  recordingAction = '';
  const hint = document.getElementById('shortcuts-art-hint');
  if (hint)
    hint.textContent = 'Click a keycap to record a new chord.';
  updateShortcutsList();
}

window.addEventListener('blur', () => stopShortcutRecording());
document.addEventListener('mousedown', (ev) => {
  if (!recordingAction)
    return;
  const hit = ev.target as HTMLElement | null;
  if (!hit?.closest(`.shortcut-keycap[data-action="${recordingAction}"]`))
    stopShortcutRecording();
}, true);

document.addEventListener('keydown', (ev) => {
  if (!recordingAction) {
    if (currentModel?.platform === 'mac' && ev.key === 'Escape' &&
        !ev.isComposing && !ev.defaultPrevented && !document.querySelector('dialog[open]') &&
        !(ev.target === filterInput && filterInput.value)) {
      ev.preventDefault();
      handler.dismiss();
    }
    return;
  }
  const active = document.activeElement as HTMLElement | null;
  if (!active || !active.classList.contains('shortcut-keycap') ||
      active.dataset['action'] !== recordingAction) {
    stopShortcutRecording();
    return;
  }
  ev.preventDefault();
  ev.stopPropagation();
  const action = recordingAction;

  if (ev.key === 'Escape') {
    recordingAction = '';
    updateShortcutsList();
    return;
  }
  if ((ev.key === 'Backspace' || ev.key === 'Delete') &&
      !ev.ctrlKey && !ev.altKey && !ev.shiftKey && !ev.metaKey) {
    recordingAction = '';
    shortcutAlertText = '';
    void runCommand(handler, 'settings.shortcuts.clear', {action});
    return;
  }

  const key = normalizeRecordedKey(ev);
  const hasModifier = ev.ctrlKey || ev.altKey || ev.metaKey;
  const isFnKey = key !== null && /^F\d+$/.test(key);
  if (!key || (!hasModifier && !isFnKey)) {
    if (key !== null) {
      // Bare non-function key is invalid -> 900ms invalid visual feedback.
      const btn = document.querySelector<HTMLButtonElement>(
          `.shortcut-keycap[data-action="${action}"]`);
      if (btn) {
        btn.dataset['invalid'] = 'true';
        btn.textContent = 'Add modifier';
        if (invalidTimer !== null)
          window.clearTimeout(invalidTimer);
        invalidTimer = window.setTimeout(() => {
          invalidTimer = null;
          if (btn.isConnected) {
            delete btn.dataset['invalid'];
            updateShortcutsList();
          }
        }, 900);
      }
    }
    return;
  }

  const req = {
    action,
    key,
    ctrl: ev.ctrlKey,
    alt: ev.altKey,
    shift: ev.shiftKey,
    meta: ev.metaKey,
  };
  recordingAction = '';
  const art = document.getElementById('shortcuts-art-keycap');
  if (art)
    art.textContent = key.toUpperCase();

  void editShortcut('bind', req);
}, true);

async function editShortcut(
    operation: 'bind' | 'reset' | 'confirm',
    request: Record<string, unknown>): Promise<void> {
  const res = await runCommand(handler, `settings.shortcuts.${operation}`, request);
  shortcutAlertText = '';
  shortcutAlertKind = '';
  if (res.ok)
    return;

  const err = res.error ?? '';
  if (err === 'conflict' && typeof res['confirmation'] === 'string' &&
      Array.isArray(res['conflicts']) && res['conflicts'].length) {
    const owners = res['conflicts'].map(({title, chord}) => `"${title}" (${chord})`);
    conflictMsg.textContent =
        `Reassign to "${res['title']}"? This will remove all shortcuts from ${owners.join(' and ')}.`;
    pendingShortcutConfirmation = res['confirmation'];
    conflictDialog.showModal();
  } else if (err.startsWith('locked-conflict:')) {
    const other = err.slice('locked-conflict:'.length);
    shortcutAlertText = `That shortcut is reserved by "${other}" and cannot be reassigned.`;
    shortcutAlertKind = 'locked';
  } else if (err === 'stale-confirmation') {
    shortcutAlertText = 'Shortcuts changed. Review the current bindings and try again.';
    shortcutAlertKind = 'error';
  } else {
    shortcutAlertText = `Could not change shortcut (${err || 'invalid'}).`;
    shortcutAlertKind = 'error';
  }
  updateShortcutsList();
}

function updateShortcutsList(): void {
  if (!currentPayload)
    return;
  const groupsEl = document.getElementById('shortcuts-groups');
  const alertEl = document.getElementById('shortcuts-alert');
  if (!groupsEl || !alertEl)
    return;

  if (shortcutAlertText) {
    alertEl.textContent = shortcutAlertText;
    alertEl.dataset['kind'] = shortcutAlertKind;
    alertEl.hidden = false;
  } else {
    alertEl.hidden = true;
  }

  const q = shortcutsQuery.trim().toLowerCase();
  const filtered = currentPayload.shortcuts.filter(
      s => !q || `${s.title} ${s.action} ${s.display_chord} ${s.category}`.toLowerCase().includes(q));

  renderingShortcuts = true;
  try {
  groupsEl.replaceChildren();
  const orderedGroups: Array<{name: string; items: ShortcutItem[]}> = [];
  const customized = filtered.filter(s => s.customized);
  if (customized.length > 0)
    orderedGroups.push({name: 'Customized', items: customized});

  const byCat = new Map<string, ShortcutItem[]>();
  for (const s of filtered) {
    let arr = byCat.get(s.category);
    if (!arr) {
      arr = [];
      byCat.set(s.category, arr);
    }
    arr.push(s);
  }
  for (const [name, items] of byCat)
    orderedGroups.push({name, items});

  if (orderedGroups.length === 0) {
    const empty = el('div', 'empty-state');
    empty.appendChild(el('p', 'muted', 'No shortcuts match your search.'));
    groupsEl.appendChild(empty);
    return;
  }

  for (const group of orderedGroups) {
    const card = el('div', 'card');
    card.appendChild(el('div', 'card-title', group.name));
    for (const sc of group.items) {
      const row = el('div', 'shortcut-row');
      row.dataset['action'] = sc.action;
      row.dataset['customized'] = String(sc.customized);

      const text = el('div', 'row-text');
      text.appendChild(el('span', 'row-label', sc.title));
      if (sc.locked)
        text.appendChild(el('span', 'row-desc', 'Reserved browser shortcut'));

      const controls = el('div', 'shortcut-controls');

      const keyBtn = el('button', 'shortcut-keycap');
      keyBtn.type = 'button';
      keyBtn.dataset['action'] = sc.action;
      const isRec = recordingAction === sc.action;
      keyBtn.dataset['recording'] = String(isRec);
      keyBtn.textContent = isRec ? 'Press keys...' : (sc.display_chord || 'Not set');
      keyBtn.disabled = sc.locked;
      keyBtn.addEventListener('blur', () => {
        if (!renderingShortcuts && keyBtn.isConnected && recordingAction === sc.action)
          stopShortcutRecording();
      });
      keyBtn.addEventListener('click', () => {
        if (sc.locked)
          return;
        shortcutAlertText = '';
        recordingAction = recordingAction === sc.action ? '' : sc.action;
        const hint = document.getElementById('shortcuts-art-hint');
        if (hint)
          hint.textContent = recordingAction
              ? `Recording shortcut for "${sc.title}"...`
              : 'Click a keycap to record a new chord.';
        updateShortcutsList();
        if (recordingAction) {
          const fresh = document.querySelector<HTMLButtonElement>(
              `.shortcut-keycap[data-action="${sc.action}"]`);
          fresh?.focus();
        }
      });
      controls.appendChild(keyBtn);

      const polSel = el('select', 'pill-select shortcut-conflict');
      polSel.setAttribute('aria-label', `Website conflict policy for ${sc.title}`);
      polSel.disabled = sc.locked;
      for (const [val, label] of [
        ['browser', 'Browser'],
        ['ask', 'Ask'],
        ['website', 'Website'],
      ]) {
        const opt = document.createElement('option');
        opt.value = val ?? 'browser';
        opt.textContent = label ?? '';
        polSel.appendChild(opt);
      }
      polSel.value = sc.conflict;
      polSel.addEventListener('change', () => {
        void runCommand(handler, 'settings.shortcuts.set_conflict', {
          action: sc.action,
          policy: polSel.value,
        });
      });
      controls.appendChild(polSel);

      if (sc.customized) {
        const resetBtn = el('button', 'icon-btn shortcut-reset');
        resetBtn.type = 'button';
        resetBtn.title = `Reset to ${sc.default_chord || 'default'}`;
        resetBtn.setAttribute('aria-label', `Reset ${sc.title}`);
        resetBtn.appendChild(svgIcon('retry', 13));
        resetBtn.addEventListener('click', () => {
          shortcutAlertText = '';
          void editShortcut('reset', {action: sc.action});
        });
        controls.appendChild(resetBtn);
      }

      row.append(text, controls);
      card.appendChild(row);
    }
    groupsEl.appendChild(card);
  }
  } finally {
    renderingShortcuts = false;
  }
  if (recordingAction) {
    const fresh = document.querySelector<HTMLButtonElement>(
        `.shortcut-keycap[data-action="${recordingAction}"]`);
    if (fresh && document.activeElement !== fresh)
      fresh.focus();
  }
}

// --- Containers list rendering -----------------------------------------------

function reorderContainerByOffset(id: string, delta: number): void {
  if (!currentPayload)
    return;
  const ids = currentPayload.containers.map(c => c.id);
  const idx = ids.indexOf(id);
  const nextIdx = idx + delta;
  if (idx < 0 || nextIdx < 0 || nextIdx >= ids.length)
    return;
  const moved = ids.splice(idx, 1)[0]!;
  ids.splice(nextIdx, 0, moved);
  void runCommand(handler, 'settings.containers.reorder', {order: ids});
}

function updateContainersList(): void {
  if (!currentPayload)
    return;
  const list = document.getElementById('containers-list');
  if (!list)
    return;
  list.replaceChildren();
  if (currentPayload.containers.length === 0) {
    const empty = el('div', 'empty-state');
    empty.appendChild(el('p', 'muted', 'No containers configured.'));
    list.appendChild(empty);
    return;
  }

  for (const c of currentPayload.containers) {
    const row = el('div', 'container-row');
    row.dataset['containerId'] = c.id;
    row.dataset['containerName'] = c.name;
    row.dataset['color'] = c.color;
    row.dataset['icon'] = c.icon;
    row.tabIndex = 0;
    row.draggable = true;

    row.addEventListener('keydown', (ev) => {
      if (ev.altKey && ev.key === 'ArrowUp') {
        ev.preventDefault();
        reorderContainerByOffset(c.id, -1);
      } else if (ev.altKey && ev.key === 'ArrowDown') {
        ev.preventDefault();
        reorderContainerByOffset(c.id, 1);
      }
    });

    row.addEventListener('dragstart', (ev) => {
      draggingContainerId = c.id;
      ev.dataTransfer?.setData('text/plain', c.id);
    });
    row.addEventListener('dragover', (ev) => {
      ev.preventDefault();
      const rect = row.getBoundingClientRect();
      const before = ev.clientY < rect.top + rect.height / 2;
      row.classList.toggle('drop-before', before);
      row.classList.toggle('drop-after', !before);
    });
    row.addEventListener('dragleave', () => {
      row.classList.remove('drop-before', 'drop-after');
    });
    row.addEventListener('drop', (ev) => {
      ev.preventDefault();
      const rect = row.getBoundingClientRect();
      const before = ev.clientY < rect.top + rect.height / 2;
      row.classList.remove('drop-before', 'drop-after');
      const src = draggingContainerId || ev.dataTransfer?.getData('text/plain') || '';
      draggingContainerId = '';
      if (!src || src === c.id || !currentPayload)
        return;
      const ids = currentPayload.containers.map(x => x.id).filter(x => x !== src);
      const targetIdx = ids.indexOf(c.id);
      if (targetIdx < 0)
        return;
      ids.splice(before ? targetIdx : targetIdx + 1, 0, src);
      void runCommand(handler, 'settings.containers.reorder', {order: ids});
    });

    const badge = el('div', 'container-badge');
    badge.style.background = containerColorHex(c.color);
    badge.appendChild(svgIcon(c.icon, 15));

    const text = el('div', 'row-text');
    text.appendChild(el('span', 'row-label', c.name));
    text.appendChild(el('span', 'row-desc', c.tab_count === 1 ? '1 open tab' : `${c.tab_count} open tabs`));

    const editBtn = el('button', 'pill-btn container-edit', 'Edit');
    editBtn.type = 'button';
    editBtn.addEventListener('click', () => openContainerDialog(c));

    const delBtn = el('button', 'icon-btn container-delete');
    delBtn.type = 'button';
    delBtn.title = `Delete ${c.name}`;
    delBtn.setAttribute('aria-label', `Delete ${c.name}`);
    delBtn.appendChild(svgIcon('trash', 14));
    delBtn.addEventListener('click', () => void deleteContainer(c));

    row.append(badge, text, editBtn, delBtn);
    list.appendChild(row);
  }
}

// --- Agents list rendering ---------------------------------------------------

function updateAgentsList(): void {
  const list = document.getElementById('agents-list')!;
  list.replaceChildren();
  const {list: agents, asks} = currentPayload!.agents;
  if (!asks) {
    const row = el('div', 'container-row');
    row.id = 'agents-quiet';
    const text = el('div', 'row-text');
    text.appendChild(el('span', 'row-label', 'Open does not ask about new programs'));
    text.appendChild(el('span', 'row-desc', 'You refused two programs in ten minutes. Agents that you allowed still work.'));
    const again = el('button', 'pill-btn', 'Ask Again');
    again.type = 'button';
    again.addEventListener('click', () => void runCommand(handler, 'settings.agents.ask', {}));
    row.append(text, again);
    list.appendChild(row);
  }
  if (agents.length === 0) {
    if (!asks) {
      return;
    }
    const empty = el('div', 'empty-state');
    empty.appendChild(el('p', 'muted', 'No agent has asked to use Open.'));
    list.appendChild(empty);
    return;
  }
  for (const agent of agents) {
    const row = el('div', 'container-row');
    row.dataset['agent'] = agent.id;
    const text = el('div', 'row-text');
    text.appendChild(el('span', 'row-label', agent.name));
    const last = agent.last ? `Last used ${new Date(agent.last).toLocaleString(undefined, {dateStyle: 'medium', timeStyle: 'short'})}` : 'Never used';
    text.appendChild(el('span', 'row-desc', `${agent.working ? 'Working now' : last} · ${agent.program}`));

    const remove = el('button', 'pill-btn', agent.blocked ? 'Unblock' : 'Remove');
    remove.type = 'button';
    remove.setAttribute('aria-label', `${remove.textContent} ${agent.name}`);
    remove.addEventListener('click', () => void runCommand(handler, 'settings.agents.remove', {id: agent.id}));
    if (agent.blocked) {
      text.lastElementChild!.textContent = `Blocked. You refused it · ${agent.program}`;
      row.append(text, remove);
      list.appendChild(row);
      continue;
    }

    const level = el('select', 'pill-select');
    level.setAttribute('aria-label', `Access for ${agent.name}`);
    for (const [value, label] of [['off', 'Off'], ['read', 'Read'], ['interact', 'Interact'], ['full', 'Full']]) {
      const option = document.createElement('option');
      option.value = value!;
      option.textContent = label!;
      level.appendChild(option);
      if (value === agent.most) {
        break;
      }
    }
    level.value = agent.level;
    level.addEventListener('change', () => {
      void runCommand(handler, 'settings.agents.level', {id: agent.id, level: level.value});
    });

    row.append(text, level, remove);
    list.appendChild(row);
  }
}

// --- Search engines rendering ------------------------------------------------

function updateSearchEngines(): void {
  if (!currentPayload)
    return;
  const defSel = document.getElementById('search-default-select') as HTMLSelectElement | null;
  if (defSel) {
    defSel.replaceChildren();
    let defId = '';
    for (const eng of currentPayload.search_engines) {
      const opt = document.createElement('option');
      opt.value = eng.id;
      opt.textContent = eng.name;
      defSel.appendChild(opt);
      if (eng.is_default)
        defId = eng.id;
    }
    defSel.value = defId;
  }

  const list = document.getElementById('search-engines-list');
  const errEl = document.getElementById('search-keyword-error');
  if (!list)
    return;
  list.replaceChildren();
  for (const eng of currentPayload.search_engines) {
    const row = el('div', 'setting-row');
    row.dataset['engineId'] = eng.id;
    const text = el('div', 'row-text');
    text.appendChild(el('span', 'row-label', eng.name));
    text.appendChild(el('span', 'row-desc', eng.url));

    const controls = el('div', 'shortcut-controls');
    const activeSw = el('button', 'switch search-active-toggle');
    activeSw.type = 'button';
    activeSw.setAttribute('role', 'switch');
    activeSw.setAttribute('aria-checked', String(eng.active));
    activeSw.setAttribute('aria-label', `Show ${eng.name} in search`);
    activeSw.disabled = eng.is_default;
    activeSw.addEventListener('click', () => {
      if (eng.is_default)
        return;
      void runCommand(handler, 'settings.search.set_active', {
        id: eng.id,
        active: !eng.active,
      });
    });
    controls.appendChild(activeSw);

    const kwInput = el('input', 'keyword-input');
    kwInput.type = 'text';
    kwInput.value = eng.keyword;
    kwInput.placeholder = 'No alias';
    kwInput.setAttribute('aria-label', `Keyword for ${eng.name}`);
    const commitKeyword = async () => {
      const next = kwInput.value.trim();
      if (next === eng.keyword)
        return;
      const res = await runCommand(handler, 'settings.search.set_keyword', {
        id: eng.id,
        keyword: next,
      });
      if (!res.ok) {
        if (errEl) {
          errEl.textContent = res.error === 'duplicate-keyword'
              ? `Keyword "${next}" is already used by another search engine.`
              : `Could not update keyword (${res.error ?? 'invalid'}).`;
          errEl.hidden = false;
        }
        kwInput.value = eng.keyword;
      } else if (errEl) {
        errEl.hidden = true;
      }
    };
    kwInput.addEventListener('change', () => void commitKeyword());
    controls.appendChild(kwInput);

    if (!eng.is_builtin && !eng.is_default) {
      const rmBtn = el('button', 'icon-btn');
      rmBtn.type = 'button';
      rmBtn.title = `Remove ${eng.name}`;
      rmBtn.appendChild(svgIcon('trash', 14));
      rmBtn.addEventListener('click', () => {
        void runCommand(handler, 'settings.search.remove', {id: eng.id});
      });
      controls.appendChild(rmBtn);
    }

    row.append(text, controls);
    list.appendChild(row);
  }
}

// --- Languages & spell check rendering ---------------------------------------

function updateLanguages(): void {
  if (!currentPayload)
    return;
  const p = currentPayload.prefs;
  const langs = currentPayload.languages ?? {preferred: [], available: [], spellcheck_extra: []};
  const listManaged = Boolean(p.preferred_languages_managed);
  const preferredCodes = new Set(langs.preferred.map(item => item.code));
  const hasMoreToAdd = langs.available.some(item => !preferredCodes.has(item.code));

  const prefDesc = document.getElementById('preferred-languages-desc');
  if (prefDesc) {
    prefDesc.textContent = currentPayload.mac
        ? 'Order languages for websites. Reorder with the buttons or Option+Up and Option+Down.'
        : 'Order languages for websites. Reorder with the buttons or Alt+Up and Alt+Down.';
  }
  const prefHead = document.getElementById('row-preferred-languages');
  const addBtn = document.getElementById('languages-add-btn') as HTMLButtonElement | null;
  syncPolicyState(prefHead, addBtn, listManaged);
  if (addBtn && !listManaged)
    addBtn.disabled = !hasMoreToAdd;

  const prefList = document.getElementById('preferred-languages-list');
  if (prefList) {
    prefList.replaceChildren();
    if (langs.preferred.length === 0) {
      const empty = el('div', 'setting-row');
      empty.appendChild(el('span', 'muted', 'No preferred languages set.'));
      prefList.appendChild(empty);
    } else {
      const movableCodes = langs.preferred.filter(item => !item.forced).map(item => item.code);
      langs.preferred.forEach((item, index) => {
        const row = el('div', 'setting-row language-row');
        row.setAttribute('role', 'listitem');
        row.dataset['langCode'] = item.code;
        row.dataset['forced'] = String(item.forced);
        row.tabIndex = 0;

        const movableIndex = item.forced ? -1 : movableCodes.indexOf(item.code);
        const canMoveUp = !listManaged && !item.forced && movableIndex > 0;
        const canMoveDown = !listManaged && !item.forced &&
            movableIndex >= 0 && movableIndex < movableCodes.length - 1;
        const canRemove = !listManaged && !item.forced && langs.preferred.length > 1;

        row.addEventListener('keydown', (ev) => {
          if (ev.altKey && ev.key === 'ArrowUp' && canMoveUp) {
            ev.preventDefault();
            pendingLangFocus = {code: item.code, target: 'row'};
            void runCommand(handler, 'settings.languages.move', {code: item.code, direction: 'up'});
          } else if (ev.altKey && ev.key === 'ArrowDown' && canMoveDown) {
            ev.preventDefault();
            pendingLangFocus = {code: item.code, target: 'row'};
            void runCommand(handler, 'settings.languages.move', {code: item.code, direction: 'down'});
          }
        });

        row.appendChild(el('span', 'lang-rank', String(index + 1)));

        const text = el('div', 'row-text');
        text.appendChild(el('span', 'row-label', item.display_name));
        if (item.native_display_name && item.native_display_name !== item.display_name)
          text.appendChild(el('span', 'row-desc', item.native_display_name));
        if (item.forced) {
          const note = makePolicyNote();
          note.hidden = false;
          text.appendChild(note);
        }

        const actions = el('div', 'language-actions');
        const upBtn = el('button', 'icon-btn lang-move-up');
        upBtn.type = 'button';
        upBtn.disabled = !canMoveUp;
        upBtn.title = `Move ${item.display_name} up`;
        upBtn.setAttribute('aria-label', `Move ${item.display_name} up`);
        upBtn.appendChild(svgIcon('chevron-up', 14));
        upBtn.addEventListener('click', () => {
          if (!canMoveUp)
            return;
          pendingLangFocus = {code: item.code, target: 'up'};
          void runCommand(handler, 'settings.languages.move', {code: item.code, direction: 'up'});
        });

        const downBtn = el('button', 'icon-btn lang-move-down');
        downBtn.type = 'button';
        downBtn.disabled = !canMoveDown;
        downBtn.title = `Move ${item.display_name} down`;
        downBtn.setAttribute('aria-label', `Move ${item.display_name} down`);
        downBtn.appendChild(svgIcon('chevron-down', 14));
        downBtn.addEventListener('click', () => {
          if (!canMoveDown)
            return;
          pendingLangFocus = {code: item.code, target: 'down'};
          void runCommand(handler, 'settings.languages.move', {code: item.code, direction: 'down'});
        });

        const rmBtn = el('button', 'icon-btn lang-remove');
        rmBtn.type = 'button';
        rmBtn.disabled = !canRemove;
        rmBtn.title = `Remove ${item.display_name}`;
        rmBtn.setAttribute('aria-label', `Remove ${item.display_name}`);
        rmBtn.appendChild(svgIcon('trash', 14));
        rmBtn.addEventListener('click', () => {
          if (!canRemove)
            return;
          const neighbor = langs.preferred[index + 1] ?? langs.preferred[index - 1];
          pendingLangFocus = neighbor ? {code: neighbor.code, target: 'row'} : {code: '', target: 'add'};
          void runCommand(handler, 'settings.languages.remove', {code: item.code});
        });

        actions.append(upBtn, downBtn, rmBtn);
        row.append(text, actions);
        prefList.appendChild(row);
      });
    }

    if (pendingLangFocus) {
      const target = pendingLangFocus;
      pendingLangFocus = null;
      let elToFocus: HTMLElement | null = null;
      if (target.target === 'add') {
        elToFocus = addBtn;
      } else {
        const row = prefList.querySelector<HTMLElement>(
            `.language-row[data-lang-code="${CSS.escape(target.code)}"]`);
        if (row) {
          if (target.target === 'up') {
            const btn = row.querySelector<HTMLButtonElement>('.lang-move-up');
            elToFocus = btn && !btn.disabled ? btn :
                (row.querySelector<HTMLButtonElement>('.lang-move-down:not(:disabled)') ?? row);
          } else if (target.target === 'down') {
            const btn = row.querySelector<HTMLButtonElement>('.lang-move-down');
            elToFocus = btn && !btn.disabled ? btn :
                (row.querySelector<HTMLButtonElement>('.lang-move-up:not(:disabled)') ?? row);
          } else {
            elToFocus = row;
          }
        }
      }
      elToFocus?.focus();
    }
  }

  // Spell check section (on Mac, the system handles spelling languages)
  const spellRow = document.getElementById('row-spellcheck-enabled');
  const spellSw = document.getElementById('pref-spellcheck-enabled') as HTMLButtonElement | null;
  const candidates = [
    ...langs.preferred.filter(
        item => item.supports_spellcheck || item.spellcheck_forced || item.spellcheck_enabled),
    ...(langs.spellcheck_extra ?? []),
  ];
  const hasSupportedSpellcheck = candidates.length > 0;
  if (spellRow) {
    const desc = spellRow.querySelector<HTMLElement>('.row-desc');
    if (desc) {
      if (currentPayload.mac) {
        desc.textContent = 'Uses macOS spelling settings.';
      } else if (!hasSupportedSpellcheck) {
        desc.textContent = 'Add a supported language above to use spell check.';
      } else {
        desc.textContent = 'Check spelling as you type in text fields.';
      }
    }
  }
  syncPolicyState(spellRow, spellSw, Boolean(p.spellcheck_enabled_managed));
  if (!currentPayload.mac && !hasSupportedSpellcheck && spellSw) {
    spellSw.disabled = true;
    spellSw.setAttribute('aria-checked', 'false');
  }

  const spellSection = document.getElementById('spellcheck-languages-section');
  const spellList = document.getElementById('spellcheck-languages-list');
  const singleUnmanaged =
      candidates.length === 1 && !candidates[0]!.spellcheck_managed;
  const showSpellLanguages = !currentPayload.mac && Boolean(p.spellcheck_enabled) &&
      hasSupportedSpellcheck && !singleUnmanaged;
  if (spellSection)
    spellSection.hidden = !showSpellLanguages;
  if (spellList && showSpellLanguages) {
    spellList.replaceChildren();
    for (const item of candidates) {
      const row = el('div', 'setting-row spellcheck-lang-row');
      row.setAttribute('role', 'listitem');
      row.dataset['spellcheckCode'] = item.code;
      row.dataset['managed'] = String(item.spellcheck_managed);
      const text = el('div', 'row-text');
      text.appendChild(el('span', 'row-label', item.display_name));
      if (item.spellcheck_managed) {
        const note = makePolicyNote();
        note.hidden = false;
        text.appendChild(note);
      }
      const sw = el('button', 'switch spellcheck-lang-toggle');
      sw.type = 'button';
      sw.setAttribute('role', 'switch');
      sw.setAttribute('aria-label', `Check spelling in ${item.display_name}`);
      sw.setAttribute('aria-checked', String(item.spellcheck_enabled));
      sw.disabled = item.spellcheck_managed;
      sw.addEventListener('click', () => {
        if (sw.disabled)
          return;
        void runCommand(handler, 'settings.languages.set_spellcheck', {
          code: item.code,
          enabled: !item.spellcheck_enabled,
        });
      });
      row.append(text, sw);
      spellList.appendChild(row);
    }
  }

  if (languageAddDialog.open)
    renderLanguageAddList();
}

// --- Full sync from model ----------------------------------------------------

function renderSidebar(): void {
  if (!currentModel || !currentPayload)
    return;
  categoriesNav.replaceChildren();
  const visibleCats = currentModel.navigation.filter(
      n => n.id !== 'containers' || currentPayload?.containers_enabled);

  for (const nav of visibleCats) {
    const btn = el('button', 'cat-btn');
    btn.type = 'button';
    btn.setAttribute('role', 'tab');
    btn.dataset['pane'] = nav.id;
    btn.setAttribute('aria-selected', String(nav.id === currentModel.section));
    btn.appendChild(svgIcon(nav.id, 15));
    btn.appendChild(el('span', '', nav.label));
    btn.addEventListener('click', () => {
      stopShortcutRecording();
      if (currentModel?.query) {
        filterInput.value = '';
        filterClearBtn.hidden = true;
        handler.filter('');
      }
      handler.selectSection(nav.id);
    });
    btn.addEventListener('keydown', (ev) => {
      if (ev.key !== 'ArrowDown' && ev.key !== 'ArrowUp')
        return;
      ev.preventDefault();
      const buttons = Array.from(categoriesNav.querySelectorAll<HTMLButtonElement>('.cat-btn'));
      const idx = buttons.indexOf(btn);
      const next = buttons[(idx + (ev.key === 'ArrowDown' ? 1 : -1) + buttons.length) % buttons.length];
      if (next?.dataset['pane']) {
        next.focus();
        handler.selectSection(next.dataset['pane']);
      }
    });
    categoriesNav.appendChild(btn);
  }
}

const PROTECTED_MEDIA_DESC =
    'Downloads Google Widevine, a copy protection module, from Google and keeps it up to date. Turn this off to delete it.';

function protectedMediaStatus(media: ProtectedMedia): string {
  switch (media.state) {
    case 'downloading':
      return media.progress < 0 ? 'Contacting Google…' :
                                  `Downloading Google Widevine: ${media.progress}%`;
    case 'failed':
      return media.error;
    default:
      return PROTECTED_MEDIA_DESC;
  }
}

function syncControls(): void {
  if (!currentModel || !currentPayload)
    return;
  const p = currentPayload.prefs;

  // Filter input
  if (document.activeElement !== filterInput)
    filterInput.value = currentModel.query;
  filterClearBtn.hidden = !currentModel.query;

  // All generic boolean toggles
  for (const sw of panesRoot.querySelectorAll<HTMLButtonElement>('button.switch[data-pref-key]')) {
    const key = sw.dataset['prefKey'] as keyof SettingsPrefs;
    sw.setAttribute('aria-checked', String(Boolean(p[key])));
  }

  // Dependent rows
  for (const row of panesRoot.querySelectorAll<HTMLElement>('[data-depends-on]')) {
    const dep = row.dataset['dependsOn'] as keyof SettingsPrefs;
    const off = !p[dep];
    row.dataset['disabled'] = String(off);
    const sw = row.querySelector<HTMLButtonElement>('button.switch');
    if (sw)
      sw.disabled = off;
    const sel = row.querySelector<HTMLSelectElement>('select');
    if (sel)
      sel.disabled = off;
  }

  // General specifics
  const defaultBanner = document.getElementById('default-browser-banner');
  if (defaultBanner)
    defaultBanner.hidden = currentPayload.is_default_browser;
  syncPolicyState(
      document.getElementById('row-restore-session'),
      document.getElementById('pref-restore-session') as HTMLButtonElement | null,
      Boolean(p.restore_session_managed));
  const dlPath = document.getElementById('general-download-path');
  if (dlPath)
    dlPath.textContent = p.download_dir;
  syncPolicyState(
      document.getElementById('row-download-dir'),
      document.getElementById('general-download-change') as HTMLButtonElement | null,
      Boolean(p.download_dir_managed));
  syncPolicyState(
      document.getElementById('row-download-prompt'),
      document.getElementById('pref-download-prompt') as HTMLButtonElement | null,
      Boolean(p.download_prompt_managed));
  syncNormalToggle.setAttribute('aria-checked', String(p.sync_normal_tabs));
  const verEl = document.getElementById('general-version-text');
  if (verEl) {
    const engine = currentPayload.engine_version.replace(/^Chromium\s+/i, '');
    verEl.textContent = engine
        ? `Version ${currentPayload.app_version} · Engine ${engine}`
        : `Version ${currentPayload.app_version}`;
  }

  const updItems = document.getElementById('general-updates');
  if (updItems)
    updItems.hidden = !currentPayload.updates_supported;
  const updProblem = document.getElementById('general-update-problem');
  if (updProblem) {
    updProblem.textContent = currentPayload.update_problem;
    updProblem.hidden = !currentPayload.update_problem;
  }

  // Appearance layout radios
  for (const opt of panesRoot.querySelectorAll<HTMLButtonElement>('.layout-option')) {
    opt.setAttribute('aria-checked', String(opt.dataset['layout'] === currentPayload.layout));
  }

  // Tabs select
  const pinnedClose = document.getElementById('pref-pinned-close') as HTMLSelectElement | null;
  if (pinnedClose)
    pinnedClose.value = p.pinned_close_behavior;
  const archiveHours = document.getElementById('pref-archive-hours') as HTMLSelectElement | null;
  if (archiveHours)
    archiveHours.value = String(p.archive_hours);
  const calReminder = document.getElementById('pref-calendar-reminder') as HTMLSelectElement | null;
  if (calReminder)
    calReminder.value = String(p.calendar_reminder_minutes ?? 5);

  // Links specifics
  const littleExt = document.getElementById('pref-little-external');
  littleExt?.setAttribute('aria-checked', String(p.default_external_route === 'little-window'));
  const littleSc = document.getElementById('links-little-shortcut');
  if (littleSc)
    littleSc.textContent = p.little_shortcut || 'Not set';
  const glanceGroup = document.getElementById('pref-glance-modifier');
  if (glanceGroup) {
    for (const btn of glanceGroup.querySelectorAll<HTMLButtonElement>('[data-glance-mod]')) {
      // Shift has its own switch. A choice of it from an earlier version is off.
      const modifier = p.glance_modifier === 'shift' ? 'none' : p.glance_modifier;
      btn.setAttribute('aria-pressed', String(btn.dataset['glanceMod'] === modifier));
    }
  }

  // Display language: editable on Windows only; Mac and Linux follow OS settings.
  const langRow = document.getElementById('row-app-language');
  const langDesc = document.getElementById('language-display-desc');
  const langVal = document.getElementById('language-display-value');
  const langSel = document.getElementById('language-select') as HTMLSelectElement | null;
  const editableDisplayLang = currentPayload.win;
  if (langDesc) {
    if (editableDisplayLang) {
      langDesc.textContent = 'Changes apply after you restart Open Desktop.';
    } else if (currentPayload.mac) {
      langDesc.textContent =
          'To change the display language, use System Settings > General > Language & Region > Applications.';
    } else {
      langDesc.textContent = 'Open follows your system display language.';
    }
  }
  if (langVal) {
    const activeLoc = currentPayload.display_language ||
        currentPayload.locales.find(l => l.code === p.app_locale)?.name ||
        p.app_locale;
    langVal.textContent = activeLoc;
    langVal.hidden = editableDisplayLang;
  }
  if (langSel) {
    langSel.hidden = !editableDisplayLang;
    if (editableDisplayLang) {
      langSel.replaceChildren();
      for (const loc of currentPayload.locales) {
        const opt = document.createElement('option');
        opt.value = loc.code;
        opt.textContent = loc.name;
        langSel.appendChild(opt);
      }
      langSel.value = p.app_locale;
    }
  }
  syncPolicyState(langRow, langSel, editableDisplayLang && Boolean(p.app_locale_managed));

  // Advanced protected media
  const mediaRow = document.getElementById('row-protected-media');
  if (mediaRow) {
    const media = currentPayload.protected_media;
    mediaRow.hidden = !media.supported;
    mediaRow.querySelector('.row-desc')!.textContent = protectedMediaStatus(media);
    document.getElementById('protected-media-retry')!.hidden = media.state !== 'failed';
  }

  // Advanced hardware acceleration visibility
  const hwRow = document.getElementById('row-hw-accel');
  if (hwRow)
    hwRow.hidden = p.recommended_perf;

  // Search specifics
  syncPolicyState(
      document.getElementById('row-search-suggest'),
      document.getElementById('pref-search-suggest') as HTMLButtonElement | null,
      Boolean(p.search_suggest_managed));

  // Dynamic lists
  updateLanguages();
  updateContainersList();
  updateAgentsList();
  updateSearchEngines();
  updateShortcutsList();
}

function applyPaneVisibilityAndFilter(): void {
  if (!currentModel || !currentPayload)
    return;
  const query = currentModel.query.trim().toLowerCase();
  const tokens = query ? query.split(/\s+/).filter(Boolean) : [];
  const filtering = tokens.length > 0;
  document.documentElement.dataset['filtering'] = String(filtering);

  let anyMatch = false;
  for (const pane of panesRoot.querySelectorAll<HTMLElement>('.settings-pane')) {
    const paneId = pane.dataset['pane'] ?? '';
    const excluded = pane.dataset['filterExclude'] === 'true';
    const catBtn = categoriesNav.querySelector<HTMLElement>(`.cat-btn[data-pane="${paneId}"]`);

    if (!filtering) {
      pane.hidden = paneId !== currentModel.section;
      catBtn?.removeAttribute('data-filter-miss');
      for (const item of pane.querySelectorAll<HTMLElement>('[data-filter-hidden]'))
        item.removeAttribute('data-filter-hidden');
      for (const card of pane.querySelectorAll<HTMLElement>('.card'))
        card.hidden = false;
      continue;
    }

    if (excluded || (paneId === 'containers' && !currentPayload.containers_enabled)) {
      pane.hidden = true;
      catBtn?.setAttribute('data-filter-miss', 'true');
      continue;
    }

    let paneMatched = false;
    for (const card of pane.querySelectorAll<HTMLElement>('.card, .default-banner')) {
      const rows = Array.from(card.querySelectorAll<HTMLElement>('[data-search-text]'));
      if (rows.length > 0) {
        let cardMatched = false;
        for (const row of rows) {
          if (row.id === 'row-hw-accel' && currentPayload.prefs.recommended_perf) {
            row.setAttribute('data-filter-hidden', 'true');
            continue;
          }
          if (row.id === 'spellcheck-languages-section' && row.hidden) {
            row.setAttribute('data-filter-hidden', 'true');
            continue;
          }
          const hay = (row.dataset['searchText'] ?? '') + ' ' + (pane.dataset['filterTitle'] ?? '').toLowerCase();
          const hit = tokens.every(t => hay.includes(t));
          if (hit) {
            row.removeAttribute('data-filter-hidden');
            cardMatched = true;
          } else {
            row.setAttribute('data-filter-hidden', 'true');
          }
        }
        card.hidden = !cardMatched;
        if (cardMatched)
          paneMatched = true;
      } else {
        const hay = (card.dataset['searchText'] ?? card.textContent ?? '').toLowerCase();
        const hit = tokens.every(t => hay.includes(t));
        card.hidden = !hit;
        if (hit)
          paneMatched = true;
      }
    }
    pane.hidden = !paneMatched;
    if (paneMatched) {
      anyMatch = true;
      catBtn?.removeAttribute('data-filter-miss');
    } else {
      catBtn?.setAttribute('data-filter-miss', 'true');
    }
  }

  for (const row of panesRoot.querySelectorAll<HTMLElement>('[data-search-text]')) {
    if (row.hasAttribute('data-filter-hidden'))
      row.style.display = 'none';
    else
      row.style.display = '';
  }

  emptyStateEl.hidden = !filtering || anyMatch;
}

page.update.addListener((model: PanelModel) => {
  if (model.section !== 'shortcuts' && recordingAction)
    recordingAction = '';
  currentModel = model;
  if (model.platform === 'mac') {
    settingsCloseBtn.hidden = true;
    settingsSidebar.style.setProperty('--titlebar-height', model.titlebarHeight + 'px');
  }
  currentPayload = JSON.parse(model.payload || '{}') as SettingsPayload;
  buildPanesOnce();
  renderSidebar();
  const activeNav = model.navigation.find(n => n.id === model.section);
  settingsTitle.textContent = model.query.trim()
      ? 'Search Results'
      : (activeNav?.label ?? 'Settings');
  syncControls();
  applyPaneVisibilityAndFilter();
});

page.readRendered.addListener(() => {
  const sidebarOk = categoriesNav.querySelectorAll('.cat-btn').length > 0;
  const visiblePane = panesRoot.querySelector<HTMLElement>('.settings-pane:not([hidden])');
  const contentOk =
      Boolean(visiblePane?.checkVisibility({visibilityProperty: true})) ||
      emptyStateEl.checkVisibility({visibilityProperty: true});
  return {rendered: sidebarOk && contentOk, anchorPosition: ''};
});

handler.observe(page.$.bindNewPipeAndPassRemote());
