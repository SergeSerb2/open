import type {PanelModel} from './overlays.mojom-webui.js';
import {PanelHandler, PanelPageCallbackRouter} from './overlays.mojom-webui.js';
import {button, element} from './overlays/elements.js';
import {watchSurface} from './overlays/surface.js';
import type {Welcome} from './welcome/welcome.js';

const handler = PanelHandler.getRemote();
const page = new PanelPageCallbackRouter();
const root = document.querySelector('main')!;
let current: PanelModel|undefined;
watchSurface('main, .picker, .back-button, .intro, .download, .container', handler, page.update);

function closeButton() {
  const close = button('×', () => handler.dismiss(), 'close');
  close.ariaLabel = 'Close';
  return close;
}

function mark() {
  const logo = element('div', '', 'mark');
  logo.ariaHidden = 'true';
  return logo;
}

function about(model: PanelModel) {
  if (model.platform === 'mac') {
    root.style.setProperty('--titlebar-height', model.titlebarHeight + 'px');
    root.onmousedown = event => {
      if (event.button === 0 && event.target === root &&
          event.clientY < model.titlebarHeight) {
        void handler.command('settings.start_drag', JSON.stringify({
          offset_x: Math.round(event.clientX),
          offset_y: Math.round(event.clientY),
        }));
      }
    };
  } else {
    root.append(closeButton());
  }
  const info = model.items[0]!;
  const copy = button(info.label, () => {
    if (window.getSelection()!.isCollapsed) {
      handler.activate('copy');
    }
  }, 'version');
  copy.title = 'Copy build information';
  const hint = element('p', model.copied ? 'Copied' : '', 'hint');
  hint.role = 'status';
  root.append(mark(), element('h1', model.title), copy,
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
    if (event.newState === 'closed') {
      sheet.remove();
    }
  });
  // Outside the root: an update of the window builds the root again.
  document.body.append(sheet);
  sheet.showPopover();
  sheet.querySelector('button')!.focus();
}

function stripIcon(path: string) {
  const ns = 'http://www.w3.org/2000/svg';
  const icon = document.createElementNS(ns, 'svg');
  icon.setAttribute('viewBox', '0 0 16 16');
  icon.setAttribute('aria-hidden', 'true');
  const line = document.createElementNS(ns, 'path');
  line.setAttribute('d', path);
  icon.append(line);
  return icon;
}

function little(model: PanelModel) {
  const mac = model.platform === 'mac';
  if (model.backEnabled) {
    const back = button(mac ? '' : '←', () => handler.back(), 'back-button');
    back.ariaLabel = 'Back';
    if (mac) {
      back.append(stripIcon('M13.75 8H2.25M7 3.25 2.25 8 7 12.75'));
    }
    root.append(back);
  }
  const containers = model.navigation.filter(item => item.id.startsWith('container:'));
  const profiles = model.navigation.filter(item => item.id.startsWith('profile:'));
  const container = containers.find(item => item.selected);
  const named = container?.id !== 'container:';
  if (container && (!mac || named || containers.length > 1 || profiles.length)) {
    const list = element('div', '', 'picker containers');
    list.popover = 'auto';
    const showName = !mac || named;
    const pill = button(showName ? container.label : '', () => list.togglePopover(),
                        showName ? 'container' : 'choose-container');
    if (mac) {
      pill.prepend(stripIcon('M2 5 8 2l6 3-6 3zM2 8l6 3 6-3M2 11l6 3 6-3'));
      pill.title = showName ? container.label : 'Choose container';
    }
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
  if (model.title) {
    promote.append(element('kbd', model.title));
  }
  root.append(promote);
  if (active) {
    const picker = element('div', '', 'picker');
    picker.popover = 'auto';
    const toggle = button(mac ? '' : '⌄', () => picker.togglePopover());
    if (mac) {
      toggle.append(stripIcon('M4 6 8 10 12 6'));
    }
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

// Only the first start needs the setup and its balloon.
let welcome: Welcome|undefined;
let ready: Promise<void>|undefined;
function setUp(model: PanelModel) {
  current = model;
  welcome?.update(model);
  ready ??= import('./welcome/welcome.js').then(({Welcome}) => {
    welcome = new Welcome(root, handler);
    welcome.update(current!);
  });
}

function render(model: PanelModel) {
  const focused = document.activeElement;
  const sectionChanged = current?.section !== model.section;
  const action = focused instanceof HTMLElement ? focused.dataset['id'] : undefined;
  const scroll = root.querySelector('section')?.scrollTop;
  current = undefined;
  root.dataset['open'] = model.kind;
  root.dataset['page'] = model.section;
  root.dataset['platform'] = model.platform;
  if (model.kind === 'app-menu') {
    root.style.setProperty('--available', model.maxHeight + 'px');
    root.dataset['layout'] = model.layout;
  }
  root.classList.toggle('right', model.right);
  if (model.kind === 'welcome') {
    setUp(model);
    return;
  }
  root.replaceChildren();
  switch (model.kind) {
    case 'about': about(model); break;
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
  if (action) {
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
  if (current && current.kind !== 'welcome' && event.key === 'Escape') {
    handler.dismiss();
  }
});
page.update.addListener(render);
// Ordered after Update on the same Mojo pipe. Require a completed render and
// a laid-out control specific to this surface, including the selected pane.
page.readRendered.addListener(async () => {
  await ready;
  const selectors: Record<string, string> = {
    welcome: '.primary',
    about: '.version',
    little: '.promote',
    'app-menu': 'button',
  };
  const selector = current && selectors[current.kind];
  const control = selector && root.querySelector<HTMLElement>(selector);
  const rendered = !!control && control.checkVisibility({visibilityProperty: true}) &&
      control.offsetWidth > 0 && control.offsetHeight > 0 &&
      (current?.kind !== 'about' ||
       root.querySelector('.hint')?.textContent === (current.copied ? 'Copied' : ''));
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
