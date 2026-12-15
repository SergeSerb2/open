import type {PanelModel} from './overlays.mojom-webui.js';
import {PanelHandler, PanelPageCallbackRouter} from './overlays.mojom-webui.js';
import {watchSurface} from './overlays/surface.js';

const handler = PanelHandler.getRemote();
const page = new PanelPageCallbackRouter();
const root = document.querySelector('main')!;
let current: PanelModel|undefined;
watchSurface('main, .picker, .back-button', handler);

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
              element('small', info.detail), hint,
              button('Licenses', () => handler.activate('credits'), 'link'));
}

function welcome(model: PanelModel) {
  if (model.section === 'splash') {
    const title = element('h1');
    for (const [index, char] of Array.from(model.title).entries()) {
      const span = element('span', char);
      span.style.animationDelay = (0.8 + index * 0.035) + 's';
      title.append(char === ' ' && index === 10 ? element('br') : span);
    }
    root.append(mark(), title, button('Get started', () => handler.advance([]), 'primary'));
    return;
  }
  const card = element('div', '', 'wizard');
  const side = element('aside');
  const back = button('← Back', () => handler.back());
  back.disabled = !model.backEnabled;
  const descriptions: Record<string, string> = {
    import: 'Start fresh or bring over data from another browser.',
    colors: 'Pick a color to make your browser feel like yours.',
    search: 'Use this search engine from the address bar.',
    essentials: 'Choose the sites you want at the top of every Space.',
    'default-browser': 'Make Open Desktop your default browser for links from other apps.',
    finish: 'Your Space is ready. You can change these choices in Settings.',
  };
  side.append(back, element('h1', model.title), element('p', descriptions[model.section]));
  const content = element('section', '', model.section);
  const selected = new Set(model.items.filter(x => x.selected).map(x => Number(x.id)));
  if (model.section === 'import') {
    content.append(button('Start fresh', () => handler.advance([]), 'choice'),
                   button('Import browser data', () => handler.activate('import'), 'choice'));
  } else if (model.section === 'colors') {
    for (const [index, color] of ['#527966', '#556aac', '#996889', '#ad6745'].entries()) {
      const swatch = button('', () => {
        handler.activate(String(index));
        root.style.background = color;
      }, 'swatch');
      swatch.ariaLabel = ['Forest', 'Sky', 'Heather', 'Clay'][index]!;
      swatch.style.background = color;
      content.append(swatch);
    }
  } else if (model.section === 'essentials' || model.section === 'search') {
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
          handler.activate(item.id);
        }
      }, 'choice');
      option.ariaPressed = String(item.selected);
      content.append(option);
    }
    if (model.section === 'essentials') {
      side.append(button('Skip', () => handler.advance([])));
    }
  } else if (model.section === 'default-browser') {
    content.append(mark(), button('Set as default', () => {
      handler.activate('default');
      handler.advance([]);
    }, 'choice'));
  } else {
    content.append(mark());
  }
  const next = model.section === 'finish' ? 'Start browsing' :
      model.section === 'default-browser' ? 'Not now' : 'Continue';
  side.append(button(next, () => handler.advance(
      model.section === 'essentials' ? Array.from(selected) : []), 'primary'));
  card.append(side, content);
  root.append(card);
}

function little(model: PanelModel) {
  if (model.backEnabled) {
    const back = button('←', () => handler.back(), 'back-button');
    back.ariaLabel = 'Back';
    root.append(back);
  }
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
      picker.append(button(item.label, () => handler.activate(item.id)));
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
  current = undefined;
  root.dataset['open'] = model.kind;
  root.dataset['page'] = model.section;
  root.classList.toggle('right', model.right);
  root.replaceChildren();
  switch (model.kind) {
    case 'library': library(model); break;
    case 'settings': settings(model); break;
    case 'about': about(model); break;
    case 'welcome': welcome(model); break;
    case 'little': little(model); break;
    default:
      root.classList.add('popover');
      if (model.title) {
        root.append(element('strong', model.title));
      }
      for (const item of model.items) {
        root.append(button(item.label, () => handler.activate(item.id)));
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
  } else if (action) {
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
    'site-control': 'button',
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
    anchorPosition = bounds.left < innerWidth - bounds.right ?
        'bottomleft topleft' : 'bottomright topright';
  }
  return {rendered, anchorPosition};
});
handler.observe(page.$.bindNewPipeAndPassRemote());
