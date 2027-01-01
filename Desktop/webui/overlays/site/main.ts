// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Adapted from src/zen/urlbar/ZenSiteDataPanel.sys.mjs and
// src/browser/base/content/zen-panels/site-data.inc at a9b6d24f.

import {SitePageCallbackRouter} from '../../overlays.mojom-webui.js';
import type {SiteModel} from '../../overlays.mojom-webui.js';
import {watchSurface} from '../surface.js';
import {button, handler, icon, node, popup} from './controls.js';
import type {Icon} from './controls.js';
import {editor} from './editor.js';
import type {Style} from './editor.js';

interface State {
  editing: boolean;
  editor_id: string;
  share_enabled: boolean;
  boost_enabled: boolean;
  adblock_available: boolean;
  adblock: boolean;
  adblock_reload: boolean;
  blocked_count: number;
  bookmarked: boolean;
  reader: boolean;
  internal: boolean;
  security_identity: 'secure'|'not-secure'|'extension';
  addons: Array<{id: string, name: string, icon: string, enabled: boolean}>;
  styles: {boosts: Style[]};
  // Chromium's setting for all sites. While it is off, a site has no exception.
  blocks_third_party_cookies: boolean;
  permissions: Array<{id: string, state: 'allow'|'block'}>;
  sharing: string[];
}

const names: Record<string, string> = {
  'geo': 'Location', 'desktop-notification': 'Notifications', 'camera': 'Camera',
  'microphone': 'Microphone', 'screen': 'Screen sharing', 'midi': 'MIDI devices',
  'popup': 'Pop-up windows', 'autoplay': 'Autoplay', 'clipboard': 'Clipboard',
  'sensors': 'Sensors', 'sound': 'Sound', 'usb': 'USB devices',
  'serial': 'Serial ports', 'hid': 'HID devices',
  'site-protection': 'Third-party cookies', 'developer-mode': 'Developer Mode',
  'protected-media': 'Protected media',
};

function render(model: SiteModel) {
  const state: State = JSON.parse(model.state);
  document.documentElement.classList.toggle('mac', model.mac);
  document.documentElement.classList.toggle('right', model.right);
  const panel = node('main', 'solid');
  panel.id = 'site-control';
  panel.style.left = Math.max(6, Math.min(innerWidth - 226,
      model.right ? model.x - 194 : model.x + 5)) + 'px';
  panel.style.top = Math.max(6, model.y - 4) + 'px';
  const action = (name: string, id = '') => () => handler.action(name, id);
  const header = node('header');
  const edit = async (style?: Style) => {
    if ((await handler.edit(style ? style.id : '')).accepted) {
      editor(model, style);
    }
  };
  if (state.editing) {
    editor(model, state.styles.boosts.find(b => b.id === state.editor_id));
    return;
  }
  const share = button('share', 'Share', action('share'), 'share');
  share.disabled = !state.share_enabled;
  const boost = button('boost', 'New Boost', () => edit(), 'boost');
  boost.disabled = !state.boost_enabled;
  const star = button('bookmark', 'Bookmark this page', action('bookmark'), 'bookmark');
  star.classList.toggle('active', state.bookmarked);
  header.append(share, button('screenshot', 'Take a screenshot', action('screenshot'), 'screenshot'), boost, star);
  panel.append(header);

  function section(title: string, more?: HTMLButtonElement) {
    const box = node('section');
    const heading = node('h2', '', title);
    if (more) {
      heading.append(more);
    }
    box.append(heading);
    panel.append(box);
    return box;
  }

  const grid = node('div');
  grid.id = 'extensions';
  for (const addon of state.addons) {
    const tile = button('addon-' + addon.id, addon.name, action('extension', addon.id));
    tile.addEventListener('contextmenu', e => {
      e.preventDefault();
      handler.action('extension-menu', addon.id);
    });
    tile.disabled = !addon.enabled;
    if (addon.icon) {
      const img = node('img');
      img.src = addon.icon;
      img.alt = addon.name;
      tile.append(img);
    } else {
      tile.textContent = addon.name.charAt(0);
    }
    grid.append(tile);
  }
  grid.append(button('get-extension', 'Get extensions', action('store'), 'add'));
  section('Extensions', button('manage', 'Manage extensions', action('manage'), undefined, 'Manage')).append(grid);

  function row(id: string, title: string, label: string, status: string,
               glyph: Icon, click: () => void) {
    const wrap = node('div', 'row');
    const control = button(id, title, click);
    control.setAttribute('state', status);
    const badge = node('span', 'badge');
    badge.append(icon(glyph));
    const name = node('span', 'name', title);
    name.append(node('small', '', label));
    control.append(badge, name);
    wrap.append(control);
    return wrap;
  }
  if (state.boost_enabled && state.styles.boosts.length) {
    const boosts = section('Boosts');
    for (const item of state.styles.boosts) {
      const status = item.active ? 'Enabled' : 'Disabled';
      const wrap = row('toggle-' + item.id, item.name, status, status.toLowerCase(), 'boost', action('toggle', item.id));
      wrap.append(button('edit-' + item.id, 'Edit Boost', () => edit(item), 'edit'));
      boosts.append(wrap);
    }
  }
  if (state.permissions.length || state.share_enabled) {
    const settings = section('Settings', button('more', 'Site settings', action('settings'), undefined, 'More'));
    if (state.share_enabled) {
      const title = 'Block ads and trackers';
      const toggle = button('adblock', title, action('adblock', model.domain));
      toggle.setAttribute('role', 'switch');
      toggle.setAttribute('aria-checked', String(state.adblock));
      toggle.disabled = !state.adblock_available;
      const label = node('span', 'name', title);
      // A page keeps what it started with until it loads again.
      const detail = node('small', '',
          state.adblock_reload ? `Reload to turn ${state.adblock ? 'on' : 'off'}` :
          !state.adblock_available ? 'Off in Settings' :
          !state.adblock ? 'Off for this site' :
          `${state.blocked_count} blocked on this page`);
      detail.id = 'adblock-count';
      toggle.setAttribute('aria-describedby', detail.id);
      label.append(detail);
      toggle.append(label, node('span', 'switch'));
      settings.append(toggle);
    }
    const glyphs: Record<string, Icon> = {
      'geo': 'location', 'camera': 'camera', 'microphone': 'mic',
      'screen': 'reader', 'developer-mode': 'code',
    };
    for (const {id, state: status} of state.permissions) {
      const enabled = status === 'allow';
      let label = enabled ? 'Allow' : 'Block';
      let click = action('permission', id);
      if (id === 'developer-mode') {
        label = enabled ? 'Enabled' : 'Disabled';
      } else if (id === 'site-protection') {
        // Here "allow" means that the protection is on.
        label = enabled ? 'Blocked' : 'Allowed on this site';
        if (!state.blocks_third_party_cookies) {
          label = 'Allowed on all sites';
          click = action('cookies');
        }
      }
      if (state.sharing.includes(id)) {
        label = 'In use · Stop sharing';
      }
      settings.append(row('permission-' + id, names[id]!, label, status,
                          glyphs[id] ?? 'shield', click));
    }
  }
  if (!state.internal) {
    const footer = node('footer');
    const identity = state.security_identity;
    const security = button('security', 'Security information', action('security'));
    security.setAttribute('identity', identity);
    security.append(icon(identity === 'not-secure' ? 'warning' : 'secure'),
                    {'secure': 'Secure', 'not-secure': 'Not Secure', 'extension': 'Extension'}[identity]);
    const reader = button('reader', 'Reader Mode', action('reader'), 'reader');
    reader.disabled = !state.reader;
    const actions = button('actions', 'Actions', () => {
      const menu = popup(actions, 'actions-menu');
      for (const [key, title] of Object.entries({
        clear: 'Clear Site Data', manage: 'Manage Extensions',
        store: 'Get Extensions', settings: 'Site Settings',
      })) {
        const item = button('menu-' + key, title, action(key), undefined, title);
        item.disabled = key === 'clear' && !state.share_enabled;
        menu.append(item);
      }
    }, 'actions');
    footer.append(security, reader, actions);
    panel.append(footer);
  }
  document.onkeydown = event => {
    if (event.key === 'Escape' && !document.querySelector(':popover-open')) {
      handler.dismiss();
    }
  };
  document.body.replaceChildren(panel);
}

const page = new SitePageCallbackRouter();
watchSurface('.solid', handler, page.update);
page.update.addListener(render);
handler.observe(page.$.bindNewPipeAndPassRemote());
