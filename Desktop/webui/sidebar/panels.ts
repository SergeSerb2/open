import type {PanelModel} from './overlays.mojom-webui.js';
import {PanelHandler, PanelPageCallbackRouter} from './overlays.mojom-webui.js';
import {watchSurface} from './overlays/surface.js';

const handler = PanelHandler.getRemote();
const page = new PanelPageCallbackRouter();
const root = document.querySelector('main')!;
let current: PanelModel|undefined;
watchSurface('main, .picker, .back-button, .intro, .download, .container', handler, page.update);

function element<K extends keyof HTMLElementTagNameMap>(
    tag: K, text = '', className = ''): HTMLElementTagNameMap[K] {
  const node = document.createElement(tag);
  node.className = className;
  node.textContent = text;
  return node;
}

function button(label: string, run: () => void, style = '') {
  const node = element('button', label, style);
  node.onclick = run;
  return node;
}

function closeButton() {
  const close = button('×', () => handler.dismiss(), 'close');
  close.ariaLabel = 'Close';
  return close;
}

function filter(model: PanelModel) {
  const input = element('input');
  input.type = 'search';
  input.placeholder = model.kind === 'settings' ? 'Find a setting' : 'Search history';
  input.value = model.query;
  input.ariaLabel = input.placeholder;
  input.oninput = () => handler.filter(input.value);
  return input;
}

function navigation(model: PanelModel) {
  const rail = element('nav');
  rail.role = 'tablist';
  for (const item of model.navigation) {
    if (model.kind === 'library' && !model.customizing && !item.selected) {
      continue;
    }
    const tab = button(item.label, () => {
      if (model.customizing) {
        handler.setHidden(item.id, item.selected);
      } else {
        handler.selectSection(item.id);
      }
    });
    tab.role = 'tab';
    tab.ariaSelected = String(item.id === model.section);
    tab.dataset['id'] = item.id;
    if (model.customizing) {
      tab.append(element('span', item.selected ? '×' : '+'));
      tab.disabled = item.selected && model.navigation.filter(x => x.selected).length === 1;
    }
    rail.append(tab);
  }
  rail.onkeydown = event => {
    if (event.key === 'ArrowUp' || event.key === 'ArrowDown') {
      const buttons = Array.from(rail.querySelectorAll<HTMLButtonElement>('button[role=tab]:enabled'));
      const index = buttons.indexOf(document.activeElement as HTMLButtonElement);
      if (index < 0) {
        return;
      }
      event.preventDefault();
      const next = buttons[(index + (event.key === 'ArrowUp' ? -1 : 1) + buttons.length) % buttons.length]!;
      next.focus();
      if (!model.customizing) {
        next.click();
      }
    }
  };
  return rail;
}

function library(model: PanelModel) {
  const rail = navigation(model);
  rail.append(button(model.customizing ? 'Done' : 'Customize',
                     () => handler.customize(!model.customizing), 'customize'));
  const content = element('section');
  const active = model.navigation.find(x => x.id === model.section)!;
  content.append(element('h1', active.label), closeButton());
  if (model.section === 'history') {
    const toggle = button('Recently closed tabs', () => handler.activate('closed-tabs'), 'pill');
    toggle.ariaPressed = String(model.closedTabs);
    content.append(filter(model), toggle);
  }
  for (const item of model.items) {
    const row = button(item.label || item.detail, () => handler.activate(item.id), 'entry');
    if (item.detail) {
      row.append(element('small', item.detail));
    }
    content.append(row);
  }
  if (!model.items.length) {
    const empty: Record<string, string> = {
      history: model.closedTabs ? 'No recently closed tabs' : 'No visits found',
      media: 'Media access is off', boosts: 'No saved Boosts',
      'space-routing': 'No Space Routing rules',
    };
    content.append(element('p', empty[model.section], 'empty'));
  }
  root.append(rail, content);
}

function layouts(model: PanelModel) {
  const cards = element('div', '', 'layouts');
  cards.role = 'radiogroup';
  for (const [id, label] of Object.entries({
    single: 'Single toolbar', multiple: 'Multiple toolbars', collapsed: 'Collapsed sidebar',
  })) {
    const card = button(label, () => handler.selectLayout(id), id);
    card.role = 'radio';
    card.ariaChecked = String(model.layout === id);
    card.prepend(element('i'));
    cards.append(card);
  }
  cards.onkeydown = event => {
    if (['ArrowLeft', 'ArrowRight', 'ArrowDown', 'ArrowUp'].includes(event.key)) {
      event.preventDefault();
      const index = Array.from(cards.children).indexOf(document.activeElement!);
      const offset = ['ArrowLeft', 'ArrowUp'].includes(event.key) ? 2 : 1;
      (cards.children[(index + offset) % 3] as HTMLButtonElement).click();
    }
  };
  return cards;
}

function settings(model: PanelModel) {
  const aside = element('aside');
  const input = filter(model);
  aside.append(input, navigation(model));
  for (const [id, label] of Object.entries({
    privacy: 'Privacy', passwords: 'Passwords', permissions: 'Permissions',
    accessibility: 'Accessibility', more: 'More Settings', about: 'About Open Desktop',
  })) {
    aside.append(button(label, () => handler.activate(id), id));
  }
  const content = element('section');
  const pane = model.navigation.find(x => x.selected)!;
  content.append(closeButton(), element('h1', model.query ? 'Search results' : pane.label));
  const group = element('div', '', 'group');
  for (const item of model.items) {
    if (item.id === 'layout') {
      group.append(layouts(model));
    } else if (item.detail === 'toggle' || item.detail === 'link') {
      const row = button(item.label, () => handler.activate(item.id), 'setting');
      row.dataset['id'] = item.id;
      if (item.detail === 'toggle') {
        row.role = 'switch';
        row.ariaChecked = String(item.selected);
        row.append(element('i'));
      } else {
        row.append(element('span', '↗'));
      }
      group.append(row);
    } else {
      const row = element('div', item.label, 'setting');
      row.append(element('kbd', item.detail));
      group.append(row);
    }
  }
  if (!model.items.length) {
    group.append(element('p', 'No matching settings', 'empty'));
  }
  content.append(group);
  root.append(aside, content);
}

function mark() {
  const logo = element('div', '', 'mark');
  logo.ariaHidden = 'true';
  return logo;
}

function about(model: PanelModel) {
  const info = model.items[0]!;
  const copy = button(info.label, () => {
    if (window.getSelection()!.isCollapsed) {
      handler.activate('copy');
    }
  }, 'version');
  copy.title = 'Copy build information';
  const hint = element('p', model.copied ? 'Copied' : '', 'hint');
  hint.role = 'status';
  root.append(closeButton(), mark(), element('h1', model.title), copy,
              element('small', info.detail), hint);
  if (model.section) {
    const status = element('div', model.message, 'update');
    status.dataset['state'] = model.section;
    status.role = 'status';
    for (const action of model.navigation) {
      const control = button(action.label, () => handler.activate(action.id),
                             action.selected ? 'update-primary' : '');
      status.append(control);
      if (action.selected) {
        requestAnimationFrame(() => control.focus());
      }
    }
    root.append(status);
  }
  const links = element('footer');
  for (const item of model.items.slice(1)) {
    const link = element('a', item.label, 'link');
    link.href = item.detail;
    link.dataset['id'] = item.id;
    link.onclick = event => {
      event.preventDefault();
      handler.activate(item.id);
    };
    links.append(link);
  }
  root.append(links);
}

function importChoices(model: PanelModel, content: HTMLElement) {
  const groups = new Map<string, PanelModel['items']>();
  for (const item of model.items) {
    const profiles = groups.get(item.label) ?? [];
    profiles.push(item);
    groups.set(item.label, profiles);
  }
  for (const [label, profiles] of groups) {
    const group = element('div', '', 'source');
    const selected = profiles.find(item => item.selected);
    const option = button(label, () => handler.activate((selected ?? profiles[0]!).id), 'choice');
    option.dataset['source'] = label;
    option.dataset['id'] = 'source-' + label;
    option.ariaPressed = String(!!selected);
    option.disabled = model.busy;
    group.append(option);
    if (profiles.length > 1 && selected) {
      for (const item of profiles) {
        const profile = button(item.detail, () => handler.activate(item.id), 'profile');
        profile.ariaPressed = String(item.selected);
        profile.dataset['profile'] = item.detail;
        profile.dataset['id'] = 'profile-' + item.id;
        profile.disabled = model.busy;
        group.append(profile);
      }
    }
    content.append(group);
  }
  if (model.message || model.busy) {
    const status = element('p', model.busy ? 'Reading profiles…' : model.message, 'note');
    status.role = 'status';
    content.append(status);
  }
}

interface ImportCounts {
  spaces: number;
  folders: number;
  essentials: number;
  pins: number;
  tabs: number;
}

interface ImportState {
  // The panel has only the import step.
  only: boolean;
  // The chosen profile has a review stage before the import.
  review: boolean;
  stage?: 'found'|'progress'|'result';
  sidebar?: ImportCounts&{on: boolean, older: boolean, splits: number, containers: number};
  bookmarks?: {on: boolean, count: number};
  history?: {on: boolean, count: number};
  percent?: number;
  added?: ImportCounts&{bookmarks: number, history: number};
  present?: number;
  failed?: string[];
  skipped?: Array<{what: string, count: number}>;
}

function counted(count: number, one: string, many = one + 's') {
  return count.toLocaleString() + ' ' + (count === 1 ? one : many);
}

function sidebarCounts(counts: ImportCounts) {
  return [
    counts.spaces && counted(counts.spaces, 'Space'),
    counts.essentials && counted(counts.essentials, 'Essential'),
    counts.pins && counted(counts.pins, 'pinned tab'),
    counts.folders && counted(counts.folders, 'folder'),
    counts.tabs && counted(counts.tabs, 'tab'),
  ].filter(text => typeof text === 'string');
}

function importFound(state: ImportState, content: HTMLElement) {
  const part = (id: string, label: string, detail: string, on?: boolean) => {
    const row = button('', () => handler.activate(id), 'choice part');
    row.role = 'checkbox';
    row.ariaChecked = String(!!on);
    row.disabled = on === undefined;
    row.dataset['id'] = id;
    row.append(element('strong', label), element('span', detail));
    content.append(row);
  };
  const {sidebar, bookmarks, history} = state;
  const missing = 'Could not be read in this profile';
  part('sidebar', 'Sidebar', sidebar ? [
    ...sidebarCounts(sidebar),
    ...(sidebar.splits ? [counted(sidebar.splits, 'split view')] : []),
    ...(sidebar.containers ? [counted(sidebar.containers, 'container')] : []),
  ].join(', ') || 'Nothing to import' : missing, sidebar?.on);
  part('bookmarks', 'Bookmarks', bookmarks ? counted(bookmarks.count, 'bookmark') : missing,
       bookmarks?.on);
  part('history', 'History',
       history ? counted(history.count, 'page') + ' from the last 90 days' : missing, history?.on);
  if (sidebar?.older) {
    content.append(element('p', 'The newest sidebar file is damaged. This is an older copy.', 'note'));
  }
  content.append(element(
      'p', 'Passwords, cookies and extensions stay in the other browser. ' +
          'What is already in Open does not change.', 'note'));
}

function importProgress(state: ImportState, content: HTMLElement) {
  const bar = element('progress');
  bar.max = 100;
  bar.value = state.percent ?? 0;
  bar.ariaLabel = 'Import progress';
  content.append(bar, element('p', 'Importing… ' + bar.value + '%', 'note'));
}

function importResult(state: ImportState, content: HTMLElement) {
  const list = (title: string, rows: string[]) => {
    if (rows.length) {
      const items = element('ul');
      items.append(...rows.map(row => element('li', row)));
      content.append(element('h2', title), items);
    }
  };
  const added = state.added!;
  const rows = [
    ...sidebarCounts(added),
    ...(added.bookmarks ? [counted(added.bookmarks, 'bookmark')] : []),
    ...(added.history ? [counted(added.history, 'page') + ' in History'] : []),
  ];
  list('Imported', rows.length ? rows : ['Nothing new']);
  const names: Record<string, string> = {
    sidebar: 'The sidebar was not imported. Nothing in it changed.',
    bookmarks: 'The bookmarks were not imported.',
    history: 'The history was not imported.',
  };
  list('Did not work', (state.failed ?? []).map(part => names[part]!));
  list('Skipped', [
    ...(state.present ? [counted(state.present, 'item') + ' already in Open'] : []),
    ...(state.skipped ?? []).map(({what, count}) => what + ': ' + count.toLocaleString()),
  ]);
  list('Not imported', [
    'Passwords: export them to a file in the other browser, import the file in Open’s ' +
        'password manager, then delete the file.',
    'Cookies: sign in to your sites again.',
    'Extensions: install them again from the Chrome Web Store.',
  ]);
}

function themePicker(model: PanelModel, content: HTMLElement) {
  const picker = element('div', '', 'theme-picker');
  const custom = element('input');
  custom.type = 'color';
  custom.ariaLabel = 'Custom Space color';
  custom.value = model.accent || '#527966';
  function apply(color: string) {
    custom.value = color;
    root.style.setProperty('--space-color', color);
    handler.activate(color.slice(1));
    for (const swatch of picker.querySelectorAll<HTMLElement>('.swatch')) {
      swatch.ariaPressed = String(swatch.dataset['color'] === color);
    }
  }
  custom.oninput = () => apply(custom.value);

  for (const [index, color] of ['#527966', '#556aac', '#996889', '#ad6745'].entries()) {
    const swatch = button('', () => apply(color), 'swatch');
    swatch.dataset['color'] = color;
    swatch.dataset['id'] = color;
    swatch.ariaLabel = ['Forest', 'Sky', 'Heather', 'Clay'][index]!;
    swatch.ariaPressed = String(model.accent === color);
    swatch.style.background = color;
    picker.append(swatch);
  }
  picker.append(custom);
  content.append(picker);
}

const steps = ['import', 'colors', 'search', 'block-ads', 'essentials', 'default-browser', 'finish'];
let provider = '';
let favorites: string[] = [];

function preview() {
  const frame = element('div', '', 'space-preview');
  frame.ariaHidden = 'true';
  const rail = element('div', '', 'mini-rail');
  const pins = element('div', '', 'mini-pins');
  for (const label of favorites) {
    pins.append(element('span', label.charAt(0)));
  }
  rail.append(element('div', '•••'), pins, element('div', '+  New Tab'));
  const page = element('div', '', 'mini-page');
  page.append(mark(), element('div', provider ? 'Search with ' + provider : 'Search or enter address'));
  frame.append(rail, page);
  return frame;
}

function welcome(model: PanelModel, previous?: string) {
  if (model.accent) {
    root.style.setProperty('--space-color', model.accent);
  }
  if (!root.querySelector('.dawn')) {
    const sky = element('div', '', 'dawn');
    sky.ariaHidden = 'true';
    sky.append(element('div', '', 'sun'), element('div', '', 'ridge'),
               element('div', '', 'ridge near'));
    root.append(sky);
  }
  if (model.section === 'splash') {
    const start = button('Get started', () => {
      start.disabled = true;
      handler.advance([]);
    }, 'primary');
    root.append(mark(), element('h1', model.title), start);
    start.focus();
    return;
  }
  const step = steps.indexOf(model.section);
  const card = element('div', '', 'wizard');
  const side = element('aside');
  const progress = element('div', '', 'steps');
  progress.role = 'img';
  progress.ariaLabel = 'Step ' + (step + 1) + ' of ' + steps.length;
  for (const [i, name] of steps.entries()) {
    progress.append(element('span', '', name === model.section ? 'here' : i < step ? 'done' : ''));
  }
  // Keep navigation single-shot until the browser supplies the next model.
  // In particular, Back during the closing animation would advance a different
  // step after the whole welcome surface had already faded out.
  function leave(): boolean {
    if (card.inert || !card.isConnected) {
      return false;
    }
    card.inert = true;
    return true;
  }
  const back = button('← Back', () => {
    if (leave()) {
      handler.back();
    }
  });
  back.disabled = !model.backEnabled;
  const transfer: ImportState|undefined =
      model.section === 'import' && model.payload ? JSON.parse(model.payload) : undefined;
  const descriptions: Record<string, string> = {
    import: 'Start fresh or bring over data from another browser.',
    colors: 'Pick a color to make your browser feel like yours.',
    search: 'Use this search engine from the address bar.',
    'block-ads': 'Use built-in protection on sites that show intrusive or misleading ads.',
    essentials: 'Choose the sites you want at the top of every Space.',
    'default-browser': 'Make Open Desktop your default browser for links from other apps.',
    finish: 'Your Space is ready. You can change these choices in Settings.',
  };
  const heading = element('h1', model.title);
  heading.tabIndex = -1;
  const stages = {
    found: 'This is what we found. Choose what to import.',
    progress: 'Keep this window open until the import ends.',
    result: transfer?.failed?.length ? 'To try again, open Settings and choose Import.' :
        transfer?.added?.tabs || transfer?.added?.pins ? 'Imported tabs load when you open them.' :
                                                         'The import is complete.',
  };
  if (transfer?.only) {
    // The empty row keeps the heading in place.
    progress.replaceChildren();
    progress.role = 'none';
    progress.ariaLabel = null;
  }
  side.append(back, progress, heading,
              element('p', transfer?.stage ? stages[transfer.stage] :
                          transfer?.only   ? 'Choose the browser to import from.' :
                                             descriptions[model.section]));
  const content = element('section', '', model.section);
  const selected = new Set(model.items.filter(x => x.selected).map(x => Number(x.id)));
  if (transfer?.stage === 'found') {
    importFound(transfer, content);
  } else if (transfer?.stage === 'progress') {
    importProgress(transfer, content);
  } else if (transfer?.stage === 'result') {
    importResult(transfer, content);
  } else if (model.section === 'import') {
    importChoices(model, content);
  } else if (model.section === 'colors') {
    content.append(preview());
    themePicker(model, content);
  } else if (model.section === 'block-ads') {
    for (const item of model.items) {
      const option = button(item.label, () => handler.activate(item.id), 'choice');
      option.dataset['id'] = item.id;
      option.ariaPressed = String(item.selected);
      content.append(option);
    }
  } else if (model.section === 'essentials' || model.section === 'search') {
    if (model.section === 'search') {
      provider = model.items.find(item => item.selected)?.label ?? '';
    } else {
      favorites = model.items.filter(item => item.selected).map(item => item.label);
    }
    content.append(preview());
    for (const item of model.items) {
      const option = button(item.label, () => {
        if (model.section === 'search') {
          handler.activate(item.id);
        } else {
          const index = Number(item.id);
          if (!selected.delete(index)) {
            selected.add(index);
          }
          option.ariaPressed = String(selected.has(index));
          favorites = model.items.filter(item => selected.has(Number(item.id))).map(item => item.label);
          content.querySelector('.space-preview')!.replaceWith(preview());
          handler.activate(item.id);
        }
      }, 'choice');
      option.dataset['id'] = item.id;
      option.ariaPressed = String(item.selected);
      content.append(option);
    }
    if (model.section === 'essentials') {
      side.append(button('Skip', () => {
        if (leave()) {
          favorites = [];
          handler.advance([]);
        }
      }));
    }
  } else if (model.section === 'default-browser') {
    content.append(mark(), button('Set as default', () => {
      if (leave()) {
        handler.activate('default');
        handler.advance([]);
      }
    }, 'choice'));
  } else {
    content.append(preview());
  }
  // Keep the primary action clear about when a profile will actually be read.
  const importing = model.section === 'import' &&
      model.items.some(item => item.selected && item.id !== 'fresh');
  const next = transfer?.stage === 'found' || transfer?.stage === 'progress' ? 'Import' :
      importing && transfer?.review ? 'Continue' :
      importing && transfer?.only ? 'Import' :
      transfer?.only ? 'Done' :
      importing ? 'Import and continue' : model.section === 'finish' ? 'Start browsing' :
      model.section === 'default-browser' ? 'Not now' : 'Continue';
  const advance = button(next, async () => {
    if (!leave()) {
      return;
    }
    if (model.section === 'finish' && !matchMedia('(prefers-reduced-motion: reduce)').matches) {
      await root.animate([{opacity: 1}, {opacity: 0}], {duration: 300, fill: 'forwards'}).finished;
    }
    handler.advance(model.section === 'essentials' ? Array.from(selected) : []);
  }, 'primary');
  advance.disabled = model.busy || (transfer?.stage === 'found' &&
      ![transfer.sidebar, transfer.bookmarks, transfer.history].some(part => part?.on));
  side.append(advance);
  card.append(side, content);
  root.append(card);
  if (previous !== model.section) {
    heading.focus({preventScroll: true});
    if (!matchMedia('(prefers-reduced-motion: reduce)').matches) {
      const direction = steps.indexOf(previous ?? '') > step ? -1 : 1;
      const easing = 'cubic-bezier(.2,.84,.22,1.06)';
      if (previous === 'splash') {
        card.animate([{opacity: 0, transform: 'translateY(18px) scale(.975)'}, {}],
                     {duration: 360, easing});
      }
      for (const [index, node] of [heading, side.querySelector('p')!, content].entries()) {
        node.animate([{opacity: 0, translate: (direction * 16) + 'px 0'}, {}],
                     {duration: 260, delay: index * 28, easing, fill: 'backwards'});
      }
    }
  }
}

// Another Profile has its own cookies and logins, so the page loads again.
function confirmProfile(id: string, name: string) {
  const sheet = element('div', '', 'picker confirm');
  sheet.popover = 'auto';
  sheet.role = 'alertdialog';
  sheet.ariaLabel = 'Switch to ' + name;
  sheet.append(
      element('strong', 'Switch to ' + name + '?'),
      element('p', 'Each Profile has different browser data, so this webpage might look a little different.'),
      button('Switch', () => handler.activate(id), 'primary'),
      button('Cancel', () => sheet.hidePopover()));
  sheet.addEventListener('toggle', event => {
    if ((event as ToggleEvent).newState === 'closed') {
      sheet.remove();
    }
  });
  // Outside the root: an update of the window builds the root again.
  document.body.append(sheet);
  sheet.showPopover();
  sheet.querySelector('button')!.focus();
}

function little(model: PanelModel) {
  if (model.backEnabled) {
    const back = button('←', () => handler.back(), 'back-button');
    back.ariaLabel = 'Back';
    root.append(back);
  }
  const containers = model.navigation.filter(item => item.id.startsWith('container:'));
  const profiles = model.navigation.filter(item => item.id.startsWith('profile:'));
  const container = containers.find(item => item.selected);
  if (container) {
    const list = element('div', '', 'picker containers');
    list.popover = 'auto';
    const pill = button(container.label, () => list.togglePopover(), 'container');
    pill.ariaLabel = 'Container ' + container.label;
    for (const item of containers) {
      const option = button(item.label, () => {
        list.hidePopover();
        handler.activate(item.id);
      });
      option.dataset['id'] = item.id;
      option.ariaPressed = String(item.selected);
      list.append(option);
    }
    if (profiles.length) {
      list.append(element('strong', 'Profile'));
    }
    for (const item of profiles) {
      const option = button(item.label, () => {
        list.hidePopover();
        if (!item.selected) {
          confirmProfile(item.id, item.label);
        }
      });
      option.dataset['id'] = item.id;
      option.ariaPressed = String(item.selected);
      list.append(option);
    }
    root.append(pill, list);
  }
  if (model.intro) {
    const intro = element('aside', '', 'intro');
    const dismiss = button('×', () => handler.activate('dismiss-intro'));
    dismiss.ariaLabel = 'Dismiss introduction';
    const shortcut = model.platform === 'mac' ? '⌘W' : 'Ctrl+W';
    intro.append(element('strong', 'Little Open'), dismiss,
                 element('p', 'Open this page in a Space to keep it, or press ' + shortcut + ' to close it.'));
    root.append(intro);
  }
  const downloads = element('div', '', 'downloads');
  for (const item of model.downloads) {
    const card = element('div', '', 'download');
    const reveal = button(item.label, () => handler.activate('reveal:' + item.id));
    reveal.disabled = !item.selected;
    reveal.append(element('small', item.detail));
    const ring = element('div', '', 'ring');
    const progress = item.detail.match(/^(\d+)%/);
    ring.style.setProperty('--progress', item.selected ? '100%' : progress ? progress[0] : '0%');
    const close = button('×', () => handler.activate('dismiss:' + item.id));
    close.ariaLabel = item.selected ? 'Dismiss download' : 'Cancel download';
    card.append(ring, reveal, close);
    downloads.append(card);
  }
  root.append(downloads);
  const active = model.items.find(item => item.selected);
  const name = active?.label || 'Open in Space';
  const segments = Array.from(new Intl.Segmenter().segment(name), part => part.segment);
  const label = segments.length > 12 ?
      segments.slice(0, 6).join('') + '…' + segments.slice(-5).join('') : name;
  const promote = button(label, () => handler.activate(''));
  promote.ariaLabel = active ? 'Open in Space ' + name : name;
  promote.className = 'promote';
  promote.append(element('kbd', model.title));
  root.append(promote);
  if (active) {
    const picker = element('div', '', 'picker');
    picker.popover = 'auto';
    const toggle = button('⌄', () => picker.togglePopover());
    toggle.ariaLabel = 'Choose Space';
    promote.title = active.label;
    for (const item of model.items) {
      const option = button(item.label, () => handler.activate(item.id));
      option.dataset['space'] = item.id;
      picker.append(option);
    }
    root.append(toggle, picker);
  }
}

function render(model: PanelModel) {
  const focused = document.activeElement;
  const filterFocus = focused instanceof HTMLInputElement;
  const selection = filterFocus ? focused.selectionStart : null;
  const sectionChanged = current?.section !== model.section;
  const cardFocus = !!focused?.closest('.layouts');
  const tabFocus = !!focused?.closest('nav');
  const action = focused instanceof HTMLElement ? focused.dataset['id'] : undefined;
  const scroll = root.querySelector('section')?.scrollTop;
  const previous = current?.section;
  current = undefined;
  root.dataset['open'] = model.kind;
  root.dataset['page'] = model.section;
  root.dataset['platform'] = model.platform;
  if (model.kind === 'app-menu') {
    root.style.setProperty('--available', model.maxHeight + 'px');
    root.dataset['layout'] = model.layout;
  }
  root.classList.toggle('right', model.right);
  const sky = model.kind === 'welcome' && root.querySelector('.dawn');
  if (sky) {
    for (const child of Array.from(root.children)) {
      if (child !== sky) {
        child.remove();
      }
    }
  } else {
    root.replaceChildren();
  }
  switch (model.kind) {
    case 'library': library(model); break;
    case 'settings': settings(model); break;
    case 'about': about(model); break;
    case 'welcome': welcome(model, previous); break;
    case 'little': little(model); break;
    default:
      root.classList.add('popover');
      if (model.title) {
        root.append(element('strong', model.title));
      }
      for (const item of model.items) {
        const command = button(item.label, () => handler.activate(item.id));
        command.dataset['id'] = item.id;
        root.append(command);
      }
  }
  if (cardFocus) {
    root.querySelector<HTMLElement>('[role=radio][aria-checked=true]')?.focus();
  } else if (tabFocus) {
    root.querySelector<HTMLElement>('[aria-selected=true]')?.focus();
  } else if (filterFocus || (sectionChanged && model.kind === 'settings')) {
    const input = root.querySelector('input');
    input?.focus();
    if (selection !== null) {
      input?.setSelectionRange(selection, selection);
    }
  } else if (action && (model.kind !== 'welcome' || !sectionChanged)) {
    root.querySelector<HTMLElement>('[data-id="' + CSS.escape(action) + '"]')?.focus();
  }
  if (!sectionChanged && scroll) {
    const content = root.querySelector('section');
    if (content) {
      content.scrollTop = scroll;
    }
  }
  current = model;
}

document.addEventListener('keydown', event => {
  if (!current) {
    return;
  }
  const accel = event.ctrlKey || event.metaKey;
  if (event.key === 'Escape') {
    if (current.query) {
      event.preventDefault();
      handler.filter('');
    } else if (current.kind !== 'settings') {
      handler.dismiss();
    }
  } else if (accel && event.key === 'w' && current.kind === 'settings') {
    event.preventDefault();
    handler.dismiss();
  } else if (accel && event.key === 'f') {
    event.preventDefault();
    root.querySelector('input')?.select();
  }
});
page.update.addListener(render);
// Ordered after Update on the same Mojo pipe. Require a completed render and
// a laid-out control specific to this surface, including the selected pane.
page.readRendered.addListener(() => {
  const selectors: Record<string, string> = {
    settings: 'nav [aria-selected=true]',
    library: 'nav [aria-selected=true]',
    welcome: '.primary',
    about: '.version',
    little: '.promote',
    'app-menu': 'button',
  };
  const selector = current && selectors[current.kind];
  const control = selector && root.querySelector<HTMLElement>(selector);
  const rendered = !!control && control.checkVisibility({visibilityProperty: true}) &&
      control.offsetWidth > 0 && control.offsetHeight > 0 &&
      (!control.matches('[role=tab]') || control.dataset['id'] === current?.section) &&
      (current?.kind !== 'about' ||
       root.querySelector('.hint')?.textContent === (current.copied ? 'Copied' : '')) &&
      (current?.kind !== 'settings' ||
       root.querySelectorAll('.group > :not(.empty)').length === current.items.length);
  let anchorPosition = '';
  if (rendered && root.matches('.popover')) {
    const bounds = root.getBoundingClientRect();
    anchorPosition = root.dataset['layout'] !== 'single' ? 'topleft topleft' :
        bounds.left < innerWidth - bounds.right ?
        'bottomleft topleft' : 'bottomright topright';
  }
  return {rendered, anchorPosition};
});
handler.observe(page.$.bindNewPipeAndPassRemote());
