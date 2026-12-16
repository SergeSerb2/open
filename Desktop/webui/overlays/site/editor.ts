// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Adapted from src/zen/boosts/{ZenBoostsEditor.mjs,zen-boost-editor.inc.xhtml,
// ZenBoostShareDialog.mjs,ZenBoostReceiveDialog.mjs,ZenZapBar.mjs,ZenSelectorComponent.sys.mjs} at a9b6d24f.

import type {SiteModel} from '../../overlays.mojom-webui.js';
import {button, handler, node, popup} from './controls.js';

export interface Style {
  id: string;
  name: string;
  active: boolean;
  custom_css: string;
  zap_selectors: string[];
  focus_selectors: string[];
  font_family: string;
  text_case_override: string;
  size_override: number;
  dot_angle_deg: number;
  dot_distance: number;
  secondary_dot_angle_deg_delta: number;
  contrast: number;
  brightness: number;
  saturation: number;
  enable_color_boost: boolean;
  smart_invert: boolean;
  auto_theme: boolean;
}

interface Pick {
  selector: string;
  rects: number[][];
}

type Mode = 'zap'|'focus'|'picker'|'';

const families = [
  ['system-ui'],
  [
    'Helvetica Neue',
    'Segoe UI',
    'Noto Sans',
    'Liberation Sans',
    'sans-serif',
  ],
  ['Avenir', 'Nunito', 'Century Gothic', 'URW Gothic', 'sans-serif'],
  ['Futura', 'Jost', 'Century Gothic', 'Trebuchet MS', 'sans-serif'],
  [
    'DIN Alternate',
    'Bahnschrift',
    'Roboto Condensed',
    'Arial Narrow',
    'sans-serif',
  ],
  [
    'Arial Rounded MT Bold',
    'Varela Round',
    'Nunito',
    'Verdana',
    'sans-serif',
  ],
  [
    'PT Mono',
    'Consolas',
    'DejaVu Sans Mono',
    'Liberation Mono',
    'monospace',
  ],
  ['Courier', 'Courier New', 'Liberation Mono', 'monospace'],
  ['Times New Roman', 'Liberation Serif', 'Tinos', 'serif'],
  ['Charter', 'Bitstream Charter', 'Charis SIL', 'Georgia', 'serif'],
  ['Baskerville', 'Libre Baskerville', 'Book Antiqua', 'Georgia', 'serif'],
  ['Hoefler Text', 'EB Garamond', 'Garamond', 'Cambria', 'serif'],
  ['Palatino', 'Palatino Linotype', 'Book Antiqua', 'P052', 'serif'],
  ['Chalkboard', 'Comic Neue', 'Comic Sans MS', 'Segoe Print', 'cursive'],
  [
    'SignPainter',
    'Segoe Script',
    'Brush Script MT',
    'URW Chancery L',
    'cursive',
  ],
  [
    'Snell Roundhand',
    'Edwardian Script ITC',
    'Monotype Corsiva',
    'Z003',
    'cursive',
  ],
  ['Papyrus', 'Segoe Script', 'cursive'],
  [
    'Apple Chancery',
    'Monotype Corsiva',
    'URW Chancery L',
    'Z003',
    'cursive',
  ],
  ['Luminari', 'Algerian', 'Old English Text MT', 'Cinzel', 'fantasy'],
  ['Wingdings', 'Dingbats', 'Symbola', 'fantasy'],
];

const genericLabels: Record<string, string> = {
  'system-ui': 'System', 'sans-serif': 'Sans Serif', 'serif': 'Serif',
  'monospace': 'Monospace', 'cursive': 'Cursive', 'fantasy': 'Fantasy',
};

function installed(options: string[]) {
  const ctx = node('canvas').getContext('2d')!;
  function measure(font: string) {
    ctx.font = '48px ' + font;
    return ctx.measureText('AaMiWgl0123').width;
  }
  const normal = measure('monospace');
  return options.find(name => Object.hasOwn(genericLabels, name) ||
      measure(name + ',monospace') !== normal ||
      measure(name + ',serif') !== measure('serif'))!;
}

export function editor(model: SiteModel, entry?: Style) {
  let style: Style = entry || JSON.parse(model.defaults);
  let revision = 0;
  let mode: Mode = '';
  const panel = node('main', 'solid');
  panel.id = 'boost-editor';
  const header = node('header');
  const filters = node('section');
  const footer = node('footer');
  const code = node('section');
  code.id = 'code-editor';
  code.hidden = true;
  const error = node('output', 'solid');
  error.hidden = true;
  const picker = node('div', 'solid');
  picker.id = 'selection';
  const bar = node('div', 'solid');
  bar.id = 'zap-bar';
  const css = node('textarea');
  css.spellcheck = false;
  css.id = 'css';
  css.setAttribute('aria-label', 'Custom CSS');
  panel.append(header, filters, footer, code);
  document.body.replaceChildren(picker, panel, bar, error);

  async function save(data = style, shared = false) {
    const seq = ++revision;
    const {saved} = await handler.save(JSON.stringify(data), shared);
    if (seq !== revision) {
      return;
    }
    error.hidden = !!saved;
    if (!saved) {
      error.textContent = 'Cannot apply this Boost. Check the site, style and selectors.';
      return;
    }
    style = JSON.parse(saved);
    if (shared) {
      refresh();
    }
    return true;
  }

  function change(update: Partial<Style>) {
    Object.assign(style, update);
    refresh();
    void save();
  }

  const title = button('boost-name', 'Boost options', () => {
    const menu = popup(title, 'boost-menu');
    function item(key: string, text: string, run: () => void, needsSave = false) {
      const control = button(key, text, () => {
        menu.hidePopover();
        run();
      }, undefined, text);
      control.disabled = needsSave && !style.id;
      menu.append(control);
    }
    item('rename', 'Rename', () => {
      const input = node('input');
      input.id = 'rename-input';
      input.value = style.name;
      input.maxLength = 64;
      title.replaceWith(input);
      input.onblur = () => {
        input.replaceWith(title);
        if (input.value.trim()) {
          change({name: input.value.trim()});
        }
      };
      input.onkeydown = event => {
        if (event.key === 'Escape') {
          event.stopPropagation();
          input.onblur = null;
          input.replaceWith(title);
          title.focus();
        } else if (event.key === 'Enter') {
          input.blur();
        }
      };
      input.select();
    }, true);
    item('randomize', 'Shuffle', shuffle);
    item('reset', 'Reset', () => {
      setMode('');
      change({...JSON.parse(model.defaults), id: style.id});
    }, true);
    item('receive', 'Receive Boost…', () => transfer(true));
    item('export', 'Save JSON…', () => {
      const link = node('a');
      link.download = style.name.replace(/[^a-zA-Z0-9 ._-]/g, '_') + '.json';
      link.href = URL.createObjectURL(new Blob([JSON.stringify({...style, domain: model.domain}, null, 2)],
                                              {type: 'application/json'}));
      link.click();
      setTimeout(() => URL.revokeObjectURL(link.href), 1000);
    }, true);
    item('delete', 'Delete', () => handler.action('delete', ''), true);
  }, 'down');
  const label = node('span');
  title.prepend(label);
  header.append(button('close', 'Close', () => handler.dismiss(), 'close'),
                title, button('shuffle', 'Shuffle', shuffle, 'shuffle'));

  const wheel = node('div');
  wheel.id = 'wheel';
  const ring = node('div');
  ring.id = 'ring';
  const primary = node('div', 'dot');
  const secondary = node('div', 'dot');
  secondary.id = 'secondary';
  const magic = button('magic', 'Magic Theme', () => change({
    auto_theme: !style.auto_theme, enable_color_boost: true,
  }), 'magic');
  wheel.append(ring, primary, secondary, magic);
  wheel.onpointerdown = e => {
    if (magic.contains(e.target as Node) || e.button !== 0) {
      return;
    }
    const rotate = e.target === secondary;
    const box = wheel.getBoundingClientRect();
    wheel.setPointerCapture(e.pointerId);
    const drag = (event: PointerEvent) => {
      const x = event.clientX - box.x - box.width / 2;
      const y = event.clientY - box.y - box.height / 2;
      const angle = (Math.atan2(y, x) * 180 / Math.PI + 460) % 360;
      const delta = angle - style.dot_angle_deg;
      change({auto_theme: false, enable_color_boost: true, ...rotate ? {
        secondary_dot_angle_deg_delta: delta,
      } : {
        dot_angle_deg: angle,
        dot_distance: Math.min(1, Math.hypot(x, y) / ((box.width - 50) / 2)),
      }});
    };
    wheel.onpointermove = drag;
    wheel.onlostpointercapture = () => wheel.onpointermove = null;
    if (!rotate) {
      drag(e);
    }
  };

  const invert = button('invert', 'Smart Invert', () =>
    change({smart_invert: !style.smart_invert}), 'invert');
  const controls = button('controls', 'Color controls', () => {
    const box = popup(controls, 'sliders');
    for (const key of ['contrast', 'brightness', 'saturation'] as const) {
      const caption = node('label', '', key === 'saturation' ? 'Original saturation' : key);
      const range = node('input');
      range.type = 'range';
      range.id = key;
      range.min = key === 'contrast' ? '0.05' : '0';
      range.max = key === 'contrast' ? '0.9' : '1';
      range.step = '0.01';
      range.value = String(style[key]);
      range.oninput = () => change({[key]: range.valueAsNumber, enable_color_boost: true});
      caption.append(range);
      box.append(caption);
    }
  }, 'controls');
  const disable = button('disable', 'Disable colors', () =>
    change({enable_color_boost: false, auto_theme: false}), 'disable');
  const colors = node('div', 'tools');
  colors.append(invert, controls, disable);

  const fonts = node('div');
  fonts.id = 'fonts';
  const slots = families.map(installed);
  slots.forEach((font, index) => {
    const tile = button('font-' + index, genericLabels[font] ?? font, () =>
      change({font_family: style.font_family === font ? '' : font}), undefined, 'Aa');
    tile.style.fontFamily = font;
    fonts.append(tile);
  });

  function shuffle() {
    change({font_family: slots[Math.floor(Math.random() * slots.length)]!,
      brightness: Math.random(), saturation: Math.random(),
      contrast: 0.05 + Math.random() * .85, dot_angle_deg: Math.random() * 360,
      dot_distance: Math.random(), secondary_dot_angle_deg_delta: Math.random() * 360,
      smart_invert: Math.random() < .5, enable_color_boost: true, auto_theme: false});
  }
  const sizes = [1, 1.1, 1.25, 1.5, .9];
  const cases = ['none', 'uppercase', 'lowercase', 'capitalize'];
  const size = button('size', 'Size', () => change({
    size_override: sizes[(sizes.indexOf(style.size_override) + 1) % sizes.length]!,
  }));
  const casing = button('case', 'Case', () => change({
    text_case_override: cases[(cases.indexOf(style.text_case_override) + 1) % cases.length]!,
  }), undefined, 'Case');
  const text = node('div', 'tools');
  text.append(size, casing);
  const zap = button('zap', 'Zap', () => setMode(mode === 'zap' ? '' : 'zap'), 'zap', 'Zap');
  const focus = button('focus', 'Focus', () => {
    if (style.focus_selectors.length) {
      change({focus_selectors: []});
    } else {
      setMode(mode === 'focus' ? '' : 'focus');
    }
  }, 'focus', 'Focus');
  filters.append(wheel, colors, fonts, text, zap, focus,
                 button('code', 'Code', () => showCode(true), 'code', 'Code'));
  footer.append(button('boost-share', 'Share Boost', () => transfer(false), 'share', 'Share'));

  function transfer(receive: boolean) {
    if (!receive && !style.id) {
      error.textContent = 'Make a change before sharing this Boost.';
      error.hidden = false;
      return;
    }
    const box = node('dialog', 'solid');
    box.id = 'transfer';
    box.append(node('h2', '', (receive ? 'Receive Boost · ' : 'Share Boost · ') + model.domain));
    const cancel = button('cancel', 'Cancel', () => box.close(), undefined, 'Cancel');
    if (receive) {
      const payload = node('textarea');
      payload.id = 'received';
      payload.placeholder = 'Paste a shared Boost for ' + model.domain;
      payload.oninput = () => payload.setCustomValidity('');
      const load = node('input');
      load.type = 'file';
      load.accept = '.json,application/json';
      load.onchange = async () => {
        if (load.files?.length) {
          payload.value = await load.files[0]!.text();
          payload.setCustomValidity('');
        }
      };
      const submit = button('transfer-submit', 'Receive', async () => {
        let data;
        try {
          data = JSON.parse(payload.value);
        } catch {
          payload.setCustomValidity('Invalid Boost JSON');
          payload.reportValidity();
          return;
        }
        if (!await save(data, true)) {
          payload.setCustomValidity('Check the site, style and selectors.');
          payload.reportValidity();
          return;
        }
        box.close();
      }, undefined, 'Receive');
      box.append(load, payload, cancel, submit);
    } else {
      const name = node('input');
      name.value = style.name;
      name.maxLength = 64;
      name.required = true;
      name.setAttribute('aria-label', 'Boost name');
      const author = node('input');
      author.placeholder = 'Your name';
      author.maxLength = 64;
      author.setAttribute('aria-label', 'Your name');
      author.value = localStorage.getItem('boost-author') ?? '';
      const preview = node('canvas');
      preview.width = 800;
      preview.height = 440;
      const ctx = preview.getContext('2d')!;
      const photo = node('img');
      let scale = 1;
      let x = 0;
      let y = 0;
      function draw() {
        const ratio = scale * Math.max(preview.width / photo.width, preview.height / photo.height);
        const width = photo.width * ratio;
        const height = photo.height * ratio;
        x = Math.max(preview.width - width, Math.min(0, x));
        y = Math.max(preview.height - height, Math.min(0, y));
        ctx.drawImage(photo, x, y, width, height);
      }
      preview.onwheel = event => {
        event.preventDefault();
        const previous = scale;
        scale = Math.min(4, Math.max(1, scale * Math.exp(-event.deltaY / 500)));
        x = (x - preview.width / 2) * scale / previous + preview.width / 2;
        y = (y - preview.height / 2) * scale / previous + preview.height / 2;
        draw();
      };
      preview.onpointerdown = e => preview.setPointerCapture(e.pointerId);
      preview.onpointermove = e => {
        if (preview.hasPointerCapture(e.pointerId)) {
          x += e.movementX * preview.width / preview.clientWidth;
          y += e.movementY * preview.height / preview.clientHeight;
          draw();
        }
      };
      const pad = node('canvas');
      pad.width = preview.width;
      pad.height = preview.height;
      pad.hidden = true;
      const ink = pad.getContext('2d')!;
      ink.lineWidth = 6;
      ink.lineCap = 'round';
      let signed = false;
      pad.onpointerdown = e => {
        pad.setPointerCapture(e.pointerId);
        ink.beginPath();
        ink.moveTo(e.offsetX * pad.width / pad.clientWidth, e.offsetY * pad.height / pad.clientHeight);
      };
      pad.onpointermove = e => {
        if (pad.hasPointerCapture(e.pointerId)) {
          signed = true;
          ink.lineTo(e.offsetX * pad.width / pad.clientWidth, e.offsetY * pad.height / pad.clientHeight);
          ink.stroke();
        }
      };
      const include = node('input');
      include.type = 'checkbox';
      include.disabled = true;
      preview.hidden = true;
      include.onchange = () => preview.hidden = !include.checked || !pad.hidden;
      const caption = node('label', '', 'Include screenshot');
      caption.prepend(include);
      photo.onload = () => {
        draw();
        include.disabled = false;
        include.checked = true;
        preview.hidden = !pad.hidden;
      };
      handler.capture().then(({image}) => {
        if (image) {
          photo.src = image;
        }
      });
      const sign = button('sign', 'Signature', () => {
        pad.hidden = !pad.hidden;
        preview.hidden = !pad.hidden || !include.checked;
        sign.textContent = pad.hidden ? 'Sign' : 'Done';
      }, undefined, 'Sign');
      const submit = button('transfer-submit', 'Copy Boost', () => {
        if (!name.reportValidity()) {
          return;
        }
        localStorage.setItem('boost-author', author.value);
        handler.action('copy-boost', JSON.stringify({
          ...style, domain: model.domain, version: '1', name: name.value,
          author: author.value, preview: include.checked ? preview.toDataURL('image/jpeg', .85) : undefined,
          signature: signed ? pad.toDataURL() : undefined,
        }));
        box.close();
      }, undefined, 'Copy Boost');
      box.append(name, author, preview, pad, caption, sign, cancel, submit);
    }
    box.onclose = () => box.remove();
    document.body.append(box);
    box.showModal();
  }

  const lines = node('pre');
  const area = node('div');
  area.append(lines, css);
  css.wrap = 'off';
  function numberLines() {
    lines.textContent = css.value.split('\n').map((_, i) => i + 1).join('\n');
  }
  css.onscroll = () => lines.scrollTop = css.scrollTop;
  css.oninput = () => {
    numberLines();
    style.custom_css = css.value;
    void save();
  };
  const tools = node('div', 'tools');
  tools.append(button('picker', 'Pick a selector', () =>
      setMode(mode === 'picker' ? '' : 'picker'), 'picker', 'Picker'),
      button('inspector', 'Inspect', () => handler.action('inspector', ''), 'code', 'Inspector'));
  code.append(button('back', 'Back', () => showCode(false), undefined, '‹ Back'), area, tools);

  function showCode(visible: boolean) {
    setMode('');
    panel.classList.toggle('wide', visible);
    code.hidden = !visible;
    header.hidden = filters.hidden = footer.hidden = visible;
    if (visible) {
      css.value = style.custom_css;
      numberLines();
      css.focus();
    }
  }

  let preview = '';
  let serial = 0;
  let selected = false;
  function unpreview() {
    if (preview) {
      handler.preview(preview, false);
      preview = '';
    }
  }
  function setMode(next: Mode) {
    ++serial;
    selected = false;
    unpreview();
    mode = next;
    picker.replaceChildren();
    picker.hidden = !mode;
    bar.hidden = mode !== 'zap';
    refresh();
  }
  function highlight(pick: Pick) {
    picker.querySelectorAll('.highlight').forEach(n => n.remove());
    for (const [x, y, w, h] of pick.rects) {
      const rect = node('div', 'highlight');
      Object.assign(rect.style, {left: x! - 5 + 'px', top: y! - 5 + 'px',
        width: w! + 10 + 'px', height: h! + 10 + 'px'});
      picker.append(rect);
    }
  }
  async function target(x: number, y: number, level = 0): Promise<Pick|null> {
    const token = ++serial;
    const {selection} = await handler.pick(x, y, level);
    if (serial !== token) {
      return null;
    }
    if (!selection) {
      picker.replaceChildren();
      return null;
    }
    const result: Pick = JSON.parse(selection);
    highlight(result);
    return result;
  }
  picker.onpointermove = event => {
    if (!selected) {
      void target(event.clientX, event.clientY);
    }
  };
  picker.onclick = async event => {
    if (selected) {
      return;
    }
    const {clientX: x, clientY: y} = event;
    selected = true;
    const pick = await target(x, y);
    if (!pick) {
      selected = false;
      return;
    }
    if (mode === 'focus') {
      change({focus_selectors: [...style.focus_selectors, pick.selector]});
      setMode('');
    } else if (mode === 'picker') {
      setMode('');
      css.value += '\n' + pick.selector + ' {\n\n}';
      css.dispatchEvent(new Event('input'));
      css.focus();
      css.selectionStart = css.selectionEnd = css.value.length - 2;
    } else {
      const choice = node('div');
      choice.id = 'confirm-zap';
      choice.style.left = Math.max(6, Math.min(x - 180, innerWidth - 390)) + 'px';
      choice.style.top = Math.max(6, Math.min(y + 15, innerHeight - 140)) + 'px';
      const caption = node('code', '', pick.selector);
      const related = node('input');
      related.type = 'range';
      related.min = related.value = '0';
      related.max = '7';
      related.setAttribute('aria-label', 'Related elements');
      related.oninput = async () => {
        const match = await target(x, y, related.valueAsNumber);
        if (match) {
          caption.textContent = match.selector;
        }
      };
      const remove = (selector: string) => {
        change({zap_selectors: [...style.zap_selectors, selector]});
        setMode('zap');
      };
      choice.append(caption, related,
          button('zap-this', 'Zap This', () => remove(pick.selector), undefined, 'Zap This'),
          button('zap-related', 'Zap Related', () => remove(caption.textContent), undefined, 'Zap Related'),
          button('cancel-zap', 'Cancel', () => setMode('zap'), undefined, 'Cancel'));
      choice.onclick = e => e.stopPropagation();
      picker.append(choice);
    }
  };

  function refresh() {
    label.textContent = style.name;
    wheel.classList.toggle('disabled', !style.enable_color_boost);
    const radius = style.dot_distance * 51;
    ring.style.width = ring.style.height = (radius * 2) + 'px';
    function dot(el: HTMLElement, angle: number) {
      const rad = (angle - 100) * Math.PI / 180;
      el.style.left = 76 + Math.cos(rad) * radius + 'px';
      el.style.top = 76 + Math.sin(rad) * radius + 'px';
      const lightness = el === primary ? 55 : 20;
      el.style.background = 'hsl(' + angle + ' ' + style.dot_distance * 100 + '% ' + lightness + '%)';
    }
    dot(primary, style.dot_angle_deg);
    dot(secondary, style.dot_angle_deg + style.secondary_dot_angle_deg_delta);
    magic.classList.toggle('active', style.auto_theme);
    invert.classList.toggle('active', style.smart_invert);
    disable.disabled = !style.enable_color_boost;
    Array.from(fonts.children).forEach((el, i) => {
      el.classList.toggle('active', slots[i] === style.font_family);
    });
    casing.style.textTransform = style.text_case_override;
    size.textContent = style.size_override === 1 ? 'Size' : Math.round(style.size_override * 100) + '%';
    zap.classList.toggle('active', mode === 'zap');
    focus.classList.toggle('active', mode === 'focus' || !!style.focus_selectors.length);
    bar.replaceChildren(node('strong', '', 'Zap'));
    style.zap_selectors.forEach((selector, i) => {
      const item = button('unhide-' + i, 'Unhide ' + selector, () => {
        unpreview();
        change({zap_selectors: style.zap_selectors.filter((_, j) => j !== i)});
      }, undefined, String(i + 1));
      item.onpointerenter = () => {
        item.textContent = '×';
        preview = selector;
        handler.preview(selector, true);
      };
      item.onpointerleave = () => {
        item.textContent = String(i + 1);
        unpreview();
      };
      bar.append(item);
    });
    bar.append(button('done', 'Done', () => setMode(''), undefined, 'Done'));
  }

  document.onkeydown = event => {
    if (event.key !== 'Escape' || document.querySelector(':popover-open, dialog[open]')) {
      return;
    }
    if (mode) {
      setMode('');
    } else if (!code.hidden) {
      showCode(false);
    } else {
      handler.dismiss();
    }
  };
  setMode('');
}
