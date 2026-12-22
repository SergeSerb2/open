// Open Desktop translate bar overlay: DOM renderer and interaction state.

import type {TranslateBarModel, TranslateLanguage} from '../../translate.mojom-webui.js';
import {TranslateState} from '../../translate.mojom-webui.js';
import type {TranslateBarActions, TranslateBarKind, TranslateBarOptions, TranslateBarSide} from './model.js';
import {downloadLanguageLabel, failureCopy, formatMegabytes, languageName, resolveBarKind, sortLanguages} from './model.js';

const kSvgNs = 'http://www.w3.org/2000/svg';
const kDefaultAutoLeaveMs = 4000;
const kTranslateGlyphPath =
    'M2.5 4.5h7M6 2.75V4.5M8.4 4.5C7.7 7.6 5.6 9.9 2.9 11M3.9 6.7c.8 1.7 2.3 3 4.2 3.8M9 15.25l3.25-7.5 3.25 7.5M10.1 12.75h4.3';
const kClosePath = 'm4.5 4.5 7 7m0-7-7 7';
const kMorePath = 'M3.5 8h.01M8 8h.01M12.5 8h.01';

export interface TranslateBarController {
  render(model: TranslateBarModel): void;
  close(): void;
  setSide(side: TranslateBarSide): void;
  focusBar(): void;
}

function makeSvg(
    viewBox: string, pathData: string, className = '',
    strokeWidth = ''): SVGSVGElement {
  const svg = document.createElementNS(kSvgNs, 'svg');
  svg.setAttribute('viewBox', viewBox);
  svg.setAttribute('aria-hidden', 'true');
  if (className) {
    svg.setAttribute('class', className);
  }
  const path = document.createElementNS(kSvgNs, 'path');
  path.setAttribute('d', pathData);
  if (strokeWidth) {
    path.setAttribute('stroke-width', strokeWidth);
  }
  svg.append(path);
  return svg;
}

function makeGlyph(breathing = false): SVGSVGElement {
  return makeSvg(
      '0 0 18 18', kTranslateGlyphPath, breathing ? 'glyph breathing' : 'glyph');
}

function makeIconButton(
    label: string, pathData: string, strokeWidth = ''): HTMLButtonElement {
  const button = document.createElement('button');
  button.type = 'button';
  button.className = 'icon';
  button.setAttribute('aria-label', label);
  button.append(makeSvg('0 0 16 16', pathData, '', strokeWidth));
  return button;
}

function selectSignature(
    languages: readonly TranslateLanguage[], selectedCode: string,
    placeholder: string): string {
  const sorted = sortLanguages(languages);
  const parts = sorted.map(lang => `${lang.code}\u0000${lang.name}`);
  const hasSelected = !selectedCode || sorted.some(l => l.code === selectedCode);
  return `${placeholder && !selectedCode ? '1' : '0'}|${hasSelected ? '' : selectedCode}|${parts.join('\u0001')}`;
}

function populateSelect(
    select: HTMLSelectElement, languages: readonly TranslateLanguage[],
    selectedCode: string, placeholder: string): void {
  select.replaceChildren();
  if (placeholder && !selectedCode) {
    const empty = document.createElement('option');
    empty.value = '';
    empty.textContent = placeholder;
    empty.selected = true;
    empty.disabled = true;
    select.append(empty);
  }
  const sorted = sortLanguages(languages);
  let found = false;
  for (const lang of sorted) {
    const option = document.createElement('option');
    option.value = lang.code;
    option.textContent = lang.name;
    if (lang.code === selectedCode) {
      option.selected = true;
      found = true;
    }
    select.append(option);
  }
  if (selectedCode && !found) {
    const option = document.createElement('option');
    option.value = selectedCode;
    option.textContent = languageName(selectedCode);
    option.selected = true;
    select.prepend(option);
  }
}

function makeSelect(
    ariaLabel: string, languages: readonly TranslateLanguage[],
    selectedCode: string, placeholder: string): HTMLSelectElement {
  const select = document.createElement('select');
  select.className = placeholder && !selectedCode ? 'lang empty' : 'lang';
  select.setAttribute('aria-label', ariaLabel);
  populateSelect(select, languages, selectedCode, placeholder);
  return select;
}

function prefersReducedMotion(): boolean {
  return matchMedia('(prefers-reduced-motion: reduce)').matches;
}

export function mountTranslateBar(
    host: HTMLElement, actions: TranslateBarActions,
    options: TranslateBarOptions = {}): TranslateBarController {
  host.dataset['open'] = 'translate-overlay';
  const autoLeaveMs = options.autoLeaveMs ?? kDefaultAutoLeaveMs;

  const bar = document.createElement('div');
  bar.className = 'bar';
  bar.dataset['open'] = 'translate-bar';
  bar.tabIndex = -1;
  bar.setAttribute('role', 'region');
  bar.setAttribute('aria-label', 'Translate');
  bar.setAttribute('side', options.side ?? 'right');

  const live = document.createElement('div');
  live.className = 'sr-only';
  live.dataset['open'] = 'translate-live';
  live.setAttribute('role', 'status');
  live.setAttribute('aria-live', 'polite');
  live.setAttribute('aria-atomic', 'true');

  host.append(bar, live);

  let currentModel: TranslateBarModel | null = null;
  let currentKind: TranslateBarKind | null = null;
  let renderedMenuOpen = false;
  let renderedPrivate = false;
  let renderedFailedOriginal = false;
  let renderedFailedDetail = false;
  let renderedMenuHost = false;
  let renderedMenuPivot = false;
  let sourceSelectSig = '';
  let targetSelectSig = '';
  let menuOpen = false;
  let showingOriginal = false;
  let userChoseSource = false;
  let pointerInside = false;
  let focusInside = false;
  let closing = false;
  let hasMounted = false;
  let leaveTimer: number | null = null;
  let lastProgressBucket = -1;
  let lastAnnouncement = '';

  // Live references for in-place updates so progress ticks and state refreshes
  // keep buttons, focus, and pointer clicks intact.
  let fillEl: HTMLDivElement | null = null;
  let titleEl: HTMLElement | null = null;
  let detailEl: HTMLElement | null = null;
  let sourceSelectEl: HTMLSelectElement | null = null;
  let targetSelectEl: HTMLSelectElement | null = null;
  let translateBtnEl: HTMLButtonElement | null = null;
  let switchSourceBtnEl: HTMLButtonElement | null = null;
  let switchTargetBtnEl: HTMLButtonElement | null = null;
  let menuAlwaysEl: HTMLButtonElement | null = null;
  let menuNeverEl: HTMLButtonElement | null = null;
  let menuSiteEl: HTMLButtonElement | null = null;
  let menuPivotEl: HTMLParagraphElement | null = null;

  function clearLiveRefs(): void {
    fillEl = null;
    titleEl = null;
    detailEl = null;
    sourceSelectEl = null;
    targetSelectEl = null;
    translateBtnEl = null;
    switchSourceBtnEl = null;
    switchTargetBtnEl = null;
    menuAlwaysEl = null;
    menuNeverEl = null;
    menuSiteEl = null;
    menuPivotEl = null;
    sourceSelectSig = '';
    targetSelectSig = '';
  }

  function announce(text: string): void {
    if (!text || text === lastAnnouncement) {
      return;
    }
    lastAnnouncement = text;
    live.textContent = text;
  }

  function clearLeaveTimer(): void {
    if (leaveTimer !== null) {
      window.clearTimeout(leaveTimer);
      leaveTimer = null;
    }
  }

  function hasBarFocus(): boolean {
    return focusInside ||
        (document.activeElement !== null &&
         bar.contains(document.activeElement));
  }

  function syncLeaveTimer(): void {
    clearLeaveTimer();
    if (closing || currentKind !== 'translated' || pointerInside ||
        hasBarFocus() || menuOpen) {
      return;
    }
    leaveTimer = window.setTimeout(() => {
      leaveTimer = null;
      if (closing || currentKind !== 'translated' || pointerInside ||
          hasBarFocus() || menuOpen) {
        return;
      }
      beginClose();
      actions.dismiss();
    }, autoLeaveMs);
  }

  function beginClose(): void {
    if (closing) {
      return;
    }
    closing = true;
    clearLeaveTimer();
    bar.setAttribute('closing', '');
  }

  function triggerMainAction(): void {
    const primary =
        bar.querySelector<HTMLButtonElement>('.row .do[data-primary="1"]') ??
        bar.querySelector<HTMLButtonElement>('.row .do');
    if (primary && !primary.disabled) {
      primary.click();
    }
  }

  bar.addEventListener('pointerenter', () => {
    pointerInside = true;
    clearLeaveTimer();
  });

  bar.addEventListener('pointerleave', () => {
    pointerInside = false;
    syncLeaveTimer();
  });

  bar.addEventListener('focusin', () => {
    focusInside = true;
    clearLeaveTimer();
  });

  bar.addEventListener('focusout', event => {
    const next = event.relatedTarget as Node | null;
    if (!next || !bar.contains(next)) {
      focusInside = false;
      syncLeaveTimer();
    }
  });

  document.addEventListener('keydown', event => {
    if (closing) {
      return;
    }
    if (event.key === 'Escape') {
      event.preventDefault();
      beginClose();
      actions.dismiss();
      return;
    }
    if (event.key === 'Enter') {
      const target = event.target as HTMLElement | null;
      if (target &&
          (target.tagName === 'BUTTON' || target.tagName === 'SELECT')) {
        return;
      }
      event.preventDefault();
      triggerMainAction();
    }
  });

  function buildMoreButton(): HTMLButtonElement {
    const more = makeIconButton('More', kMorePath, '2.2');
    more.dataset['action'] = 'more';
    more.setAttribute('aria-haspopup', 'menu');
    more.setAttribute('aria-expanded', String(menuOpen));
    more.addEventListener('click', () => {
      menuOpen = !menuOpen;
      if (currentModel) {
        render(currentModel);
      }
    });
    return more;
  }

  function buildCloseButton(): HTMLButtonElement {
    const closeBtn = makeIconButton('Close', kClosePath);
    closeBtn.dataset['action'] = 'close';
    closeBtn.addEventListener('click', () => {
      beginClose();
      actions.dismiss();
    });
    return closeBtn;
  }

  function buildMenu(
      model: TranslateBarModel, sourceName: string,
      targetName: string): HTMLDivElement {
    const menu = document.createElement('div');
    menu.className = 'menu';
    menu.setAttribute('role', 'menu');

    const alwaysBtn = document.createElement('button');
    alwaysBtn.type = 'button';
    alwaysBtn.dataset['action'] = 'always-lang';
    alwaysBtn.setAttribute('role', 'menuitemcheckbox');
    alwaysBtn.setAttribute('aria-checked', String(model.alwaysTranslateLang));
    alwaysBtn.textContent = `Always translate ${sourceName}`;
    alwaysBtn.addEventListener('click', () => {
      if (currentModel) {
        actions.setAlwaysTranslateLanguage(!currentModel.alwaysTranslateLang);
      }
    });
    menuAlwaysEl = alwaysBtn;
    menu.append(alwaysBtn);

    const neverBtn = document.createElement('button');
    neverBtn.type = 'button';
    neverBtn.dataset['action'] = 'never-lang';
    neverBtn.setAttribute('role', 'menuitemcheckbox');
    neverBtn.setAttribute('aria-checked', String(model.neverTranslateLang));
    neverBtn.textContent = `Never translate ${sourceName}`;
    neverBtn.addEventListener('click', () => {
      if (currentModel) {
        actions.setNeverTranslateLanguage(!currentModel.neverTranslateLang);
      }
    });
    menuNeverEl = neverBtn;
    menu.append(neverBtn);

    menuSiteEl = null;
    if (model.pageHost) {
      const siteBtn = document.createElement('button');
      siteBtn.type = 'button';
      siteBtn.dataset['action'] = 'never-site';
      siteBtn.setAttribute('role', 'menuitemcheckbox');
      siteBtn.setAttribute('aria-checked', String(model.neverTranslateSite));
      siteBtn.textContent = `Never on ${model.pageHost}`;
      siteBtn.addEventListener('click', () => {
        if (currentModel) {
          actions.setNeverTranslateSite(!currentModel.neverTranslateSite);
        }
      });
      menuSiteEl = siteBtn;
      menu.append(siteBtn);
    }

    menuPivotEl = null;
    if (model.usingPivot && sourceName && targetName) {
      const note = document.createElement('p');
      note.textContent =
          `${sourceName} to ${targetName} goes through English. The result can be less exact.`;
      menuPivotEl = note;
      menu.append(note);
    }

    return menu;
  }

  function buildSwitch(
      sourceName: string, targetName: string,
      translated: boolean): HTMLDivElement {
    const group = document.createElement('div');
    group.className = translated ? 'switch translated' : 'switch';
    group.setAttribute('role', 'group');
    group.setAttribute('aria-label', 'Language of this page');

    const sourceBtn = document.createElement('button');
    sourceBtn.type = 'button';
    sourceBtn.dataset['action'] = 'original';
    sourceBtn.setAttribute('aria-pressed', String(!translated));
    sourceBtn.textContent = sourceName;
    sourceBtn.addEventListener('click', () => {
      if (currentKind !== 'original') {
        showingOriginal = true;
        actions.showOriginal();
      }
    });

    const targetBtn = document.createElement('button');
    targetBtn.type = 'button';
    targetBtn.dataset['action'] = 'translate';
    targetBtn.setAttribute('aria-pressed', String(translated));
    targetBtn.textContent = targetName;
    targetBtn.addEventListener('click', () => {
      if (currentKind === 'original') {
        showingOriginal = false;
        actions.translate();
      }
    });

    switchSourceBtnEl = sourceBtn;
    switchTargetBtnEl = targetBtn;
    group.append(sourceBtn, targetBtn);
    return group;
  }

  function buildRow(
      model: TranslateBarModel, kind: TranslateBarKind, sourceName: string,
      targetName: string): {
    row: HTMLDivElement;
    fill: HTMLDivElement | null;
    announcement: string;
  } {
    const row = document.createElement('div');
    row.className = 'row';
    const dlLabel = downloadLanguageLabel(model, sourceName, targetName);

    if (kind === 'offered' || kind === 'choose') {
      row.append(makeGlyph());
      const selectedSource = kind === 'choose' ? '' : model.sourceLang;
      const sourceSelect = makeSelect(
          'Source language', model.sourceLanguages, selectedSource,
          'Choose language');
      sourceSelect.dataset['field'] = 'source';
      sourceSelectEl = sourceSelect;
      sourceSelectSig = selectSignature(
          model.sourceLanguages, selectedSource, 'Choose language');

      const arrow = document.createElement('span');
      arrow.className = 'arrow';
      arrow.setAttribute('aria-hidden', 'true');
      arrow.textContent = '\u2192';

      const targetSelect = makeSelect(
          'Target language', model.targetLanguages, model.targetLang, '');
      targetSelect.dataset['field'] = 'target';
      targetSelectEl = targetSelect;
      targetSelectSig =
          selectSignature(model.targetLanguages, model.targetLang, '');

      sourceSelect.addEventListener('change', () => {
        if (!sourceSelect.value) {
          return;
        }
        userChoseSource = true;
        showingOriginal = false;
        actions.selectLanguages(sourceSelect.value, targetSelect.value);
      });
      targetSelect.addEventListener('change', () => {
        if (!targetSelect.value) {
          return;
        }
        showingOriginal = false;
        actions.selectLanguages(
            currentKind === 'choose' ? '' : sourceSelect.value,
            targetSelect.value);
      });

      row.append(sourceSelect, arrow, targetSelect);

      if (kind === 'offered') {
        const gap = document.createElement('span');
        gap.className = 'gap';
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'do';
        btn.dataset['action'] = 'translate';
        btn.dataset['primary'] = '1';
        btn.textContent = 'Translate';
        btn.disabled = !model.canTranslate;
        btn.addEventListener('click', () => {
          showingOriginal = false;
          actions.translate();
        });
        translateBtnEl = btn;
        row.append(gap, btn);
        if (!model.isPrivateWindow) {
          row.append(buildMoreButton());
        }
        row.append(buildCloseButton());
        return {
          row,
          fill: null,
          announcement: `Translate ${sourceName} to ${targetName}`,
        };
      }

      row.append(buildCloseButton());
      return {
        row,
        fill: null,
        announcement: `Choose language to translate to ${targetName}`,
      };
    }

    if (kind === 'unsupported') {
      row.append(makeGlyph());
      const say = document.createElement('span');
      say.className = 'say';
      const bold = document.createElement('b');
      bold.textContent = sourceName ?
          `Open cannot translate ${sourceName} yet` :
          'Open cannot translate this language yet';
      titleEl = bold;
      say.append(bold);
      row.append(say, buildCloseButton());
      return {row, fill: null, announcement: bold.textContent};
    }

    if (kind === 'needs-download') {
      row.classList.add('two');
      row.append(makeGlyph());
      const mb = formatMegabytes(model.downloadBytes);
      const say = document.createElement('span');
      say.className = 'say';
      const bold = document.createElement('b');
      bold.textContent = `Get ${dlLabel}, ${mb} MB`;
      titleEl = bold;
      const small = document.createElement('small');
      small.textContent = 'Once, for offline use.';
      detailEl = small;
      say.append(bold, small);

      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'do';
      btn.dataset['action'] = 'download';
      btn.dataset['primary'] = '1';
      btn.textContent = 'Download';
      btn.addEventListener('click', () => actions.confirmDownload());

      row.append(say, btn, buildCloseButton());
      return {
        row,
        fill: null,
        announcement: `${bold.textContent}. ${small.textContent}`,
      };
    }

    if (kind === 'downloading') {
      row.classList.add('two');
      const fill = document.createElement('div');
      fill.className = 'fill';
      const progress = Math.max(0, Math.min(1, model.downloadProgress));
      fill.style.setProperty('--done', String(progress));
      fillEl = fill;

      row.append(makeGlyph());
      const doneMb = formatMegabytes(model.downloadedBytes);
      const totalMb = formatMegabytes(model.downloadBytes);
      const say = document.createElement('span');
      say.className = 'say';
      const bold = document.createElement('b');
      bold.textContent = `Getting ${dlLabel}`;
      titleEl = bold;
      const small = document.createElement('small');
      small.textContent = `${doneMb} of ${totalMb} MB`;
      detailEl = small;
      say.append(bold, small);

      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'do quiet';
      btn.dataset['action'] = 'cancel';
      btn.dataset['primary'] = '1';
      btn.textContent = 'Cancel';
      btn.addEventListener('click', () => actions.cancelDownload());

      row.append(say, btn);
      return {row, fill, announcement: bold.textContent};
    }

    if (kind === 'translating') {
      row.append(
          makeGlyph(/*breathing=*/ true),
          buildSwitch(sourceName, targetName, /*translated=*/ true));
      if (!model.isPrivateWindow) {
        row.append(buildMoreButton());
      }
      row.append(buildCloseButton());
      return {
        row,
        fill: null,
        announcement: `Translating to ${targetName}`,
      };
    }

    if (kind === 'translated' || kind === 'original') {
      row.classList.add('small');
      const isTranslated = kind === 'translated';
      row.append(buildSwitch(sourceName, targetName, isTranslated));
      if (!model.isPrivateWindow) {
        row.append(buildMoreButton());
      }
      row.append(buildCloseButton());
      return {
        row,
        fill: null,
        announcement: isTranslated ?
            `Translated to ${targetName}` :
            `Showing original ${sourceName}`,
      };
    }

    // kind === 'failed'
    const hasApplied = model.translatedPieces > 0;
    row.classList.add('two');
    if (hasApplied) {
      row.classList.add('has-original');
    }
    row.append(makeGlyph());
    const copy = failureCopy(model, dlLabel);
    const say = document.createElement('span');
    say.className = 'say';
    const bold = document.createElement('b');
    bold.textContent = copy.title;
    titleEl = bold;
    say.append(bold);
    if (copy.detail) {
      const small = document.createElement('small');
      small.textContent = copy.detail;
      detailEl = small;
      say.append(small);
    }

    if (hasApplied) {
      const origBtn = document.createElement('button');
      origBtn.type = 'button';
      origBtn.className = 'do quiet';
      origBtn.dataset['action'] = 'original';
      origBtn.textContent = 'Show original';
      origBtn.addEventListener('click', () => {
        showingOriginal = false;
        actions.showOriginal();
      });
      row.append(say, origBtn);
    } else {
      row.append(say);
    }

    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'do quiet';
    btn.dataset['action'] = 'retry';
    btn.dataset['primary'] = '1';
    btn.textContent = 'Try again';
    btn.addEventListener('click', () => actions.retry());

    row.append(btn, buildCloseButton());
    return {
      row,
      fill: null,
      announcement: copy.detail ? `${copy.title} ${copy.detail}` : copy.title,
    };
  }

  function patchInPlace(
      model: TranslateBarModel, kind: TranslateBarKind, showMenu: boolean,
      sourceName: string, targetName: string): void {
    const dlLabel = downloadLanguageLabel(model, sourceName, targetName);

    if (kind === 'downloading') {
      const progress = Math.max(0, Math.min(1, model.downloadProgress));
      fillEl?.style.setProperty('--done', String(progress));
      if (titleEl) {
        const nextTitle = `Getting ${dlLabel}`;
        if (titleEl.textContent !== nextTitle) {
          titleEl.textContent = nextTitle;
        }
      }
      if (detailEl) {
        const doneMb = formatMegabytes(model.downloadedBytes);
        const totalMb = formatMegabytes(model.downloadBytes);
        const nextDetail = `${doneMb} of ${totalMb} MB`;
        if (detailEl.textContent !== nextDetail) {
          detailEl.textContent = nextDetail;
        }
      }
      const bucket = Math.floor(progress * 4);
      if (bucket > lastProgressBucket && bucket > 0) {
        lastProgressBucket = bucket;
        const pct = Math.min(100, bucket * 25);
        announce(`Getting ${dlLabel}, ${pct}%`);
      }
    } else if (kind === 'offered' || kind === 'choose') {
      const selectedSource = kind === 'choose' ? '' : model.sourceLang;
      if (sourceSelectEl) {
        const nextSig = selectSignature(
            model.sourceLanguages, selectedSource, 'Choose language');
        if (nextSig !== sourceSelectSig) {
          populateSelect(
              sourceSelectEl, model.sourceLanguages, selectedSource,
              'Choose language');
          sourceSelectSig = nextSig;
        }
        sourceSelectEl.className =
            !selectedSource ? 'lang empty' : 'lang';
        if (sourceSelectEl.value !== selectedSource) {
          sourceSelectEl.value = selectedSource;
        }
      }
      if (targetSelectEl) {
        const nextSig =
            selectSignature(model.targetLanguages, model.targetLang, '');
        if (nextSig !== targetSelectSig) {
          populateSelect(
              targetSelectEl, model.targetLanguages, model.targetLang, '');
          targetSelectSig = nextSig;
        }
        if (targetSelectEl.value !== model.targetLang) {
          targetSelectEl.value = model.targetLang;
        }
      }
      if (translateBtnEl) {
        translateBtnEl.disabled = !model.canTranslate;
      }
    } else if (
        kind === 'translating' || kind === 'translated' ||
        kind === 'original') {
      if (switchSourceBtnEl && switchSourceBtnEl.textContent !== sourceName) {
        switchSourceBtnEl.textContent = sourceName;
      }
      if (switchTargetBtnEl && switchTargetBtnEl.textContent !== targetName) {
        switchTargetBtnEl.textContent = targetName;
      }
    } else if (kind === 'needs-download') {
      if (titleEl) {
        const mb = formatMegabytes(model.downloadBytes);
        const nextTitle = `Get ${dlLabel}, ${mb} MB`;
        if (titleEl.textContent !== nextTitle) {
          titleEl.textContent = nextTitle;
        }
      }
    } else if (kind === 'unsupported') {
      if (titleEl) {
        const nextTitle = sourceName ?
            `Open cannot translate ${sourceName} yet` :
            'Open cannot translate this language yet';
        if (titleEl.textContent !== nextTitle) {
          titleEl.textContent = nextTitle;
        }
      }
    } else if (kind === 'failed') {
      const copy = failureCopy(model, dlLabel);
      if (titleEl && titleEl.textContent !== copy.title) {
        titleEl.textContent = copy.title;
      }
      if (detailEl && detailEl.textContent !== copy.detail) {
        detailEl.textContent = copy.detail;
      }
    }

    if (showMenu) {
      if (menuAlwaysEl) {
        menuAlwaysEl.setAttribute(
            'aria-checked', String(model.alwaysTranslateLang));
        const nextText = `Always translate ${sourceName}`;
        if (menuAlwaysEl.textContent !== nextText) {
          menuAlwaysEl.textContent = nextText;
        }
      }
      if (menuNeverEl) {
        menuNeverEl.setAttribute(
            'aria-checked', String(model.neverTranslateLang));
        const nextText = `Never translate ${sourceName}`;
        if (menuNeverEl.textContent !== nextText) {
          menuNeverEl.textContent = nextText;
        }
      }
      if (menuSiteEl && model.pageHost) {
        menuSiteEl.setAttribute(
            'aria-checked', String(model.neverTranslateSite));
        const nextText = `Never on ${model.pageHost}`;
        if (menuSiteEl.textContent !== nextText) {
          menuSiteEl.textContent = nextText;
        }
      }
      if (menuPivotEl && model.usingPivot && sourceName && targetName) {
        const nextText =
            `${sourceName} to ${targetName} goes through English. The result can be less exact.`;
        if (menuPivotEl.textContent !== nextText) {
          menuPivotEl.textContent = nextText;
        }
      }
    }
  }

  function render(model: TranslateBarModel): void {
    currentModel = model;
    if (closing) {
      closing = false;
      bar.removeAttribute('closing');
    }
    if (model.isPrivateWindow) {
      menuOpen = false;
    }
    if (model.state === TranslateState.kTranslating ||
        model.state === TranslateState.kTranslated) {
      showingOriginal = false;
    }
    const kind = resolveBarKind(model, showingOriginal, userChoseSource);
    const showMenu = menuOpen && !model.isPrivateWindow &&
        (kind === 'offered' || kind === 'translating' ||
         kind === 'translated' || kind === 'original');
    if (!showMenu && menuOpen) {
      menuOpen = false;
    }

    const sourceName =
        languageName(model.sourceLang, model.sourceLanguages,
                     model.targetLanguages);
    const targetName =
        languageName(model.targetLang, model.targetLanguages,
                     model.sourceLanguages);
    const dlLabel = downloadLanguageLabel(model, sourceName, targetName);
    const hasApplied = model.translatedPieces > 0;
    const failedDetail = kind === 'failed' ?
        Boolean(failureCopy(model, dlLabel).detail) :
        false;
    const menuHasHost = Boolean(model.pageHost);
    const menuHasPivot = Boolean(model.usingPivot && sourceName && targetName);
    const menuShapeMatches = !showMenu ||
        (renderedMenuHost === menuHasHost &&
         renderedMenuPivot === menuHasPivot);

    if (hasMounted && currentKind === kind && renderedMenuOpen === showMenu &&
        renderedPrivate === model.isPrivateWindow &&
        (kind !== 'failed' ||
         (renderedFailedOriginal === hasApplied &&
          renderedFailedDetail === failedDetail)) &&
        menuShapeMatches) {
      patchInPlace(model, kind, showMenu, sourceName, targetName);
      syncLeaveTimer();
      return;
    }

    const prevKind = currentKind;
    const prevMenuOpen = renderedMenuOpen;
    const prevRect = hasMounted ? bar.getBoundingClientRect() : null;

    clearLiveRefs();
    currentKind = kind;
    renderedMenuOpen = showMenu;
    renderedPrivate = model.isPrivateWindow;
    renderedFailedOriginal = kind === 'failed' && hasApplied;
    renderedFailedDetail = failedDetail;
    renderedMenuHost = showMenu && menuHasHost;
    renderedMenuPivot = showMenu && menuHasPivot;
    if (kind !== 'downloading') {
      lastProgressBucket = -1;
    } else {
      lastProgressBucket = Math.floor(
          Math.max(0, Math.min(1, model.downloadProgress)) * 4);
    }

    bar.dataset['state'] = kind;
    bar.classList.toggle('failed', kind === 'failed');

    const {row, fill, announcement} =
        buildRow(model, kind, sourceName, targetName);
    const nodes: Node[] = [];
    if (fill) {
      nodes.push(fill);
    }
    nodes.push(row);
    if (showMenu) {
      nodes.push(buildMenu(model, sourceName, targetName));
    }
    bar.replaceChildren(...nodes);

    if (prevRect && (prevKind !== kind || prevMenuOpen !== showMenu)) {
      const reduced = prefersReducedMotion();
      const nextRect = bar.getBoundingClientRect();
      if (!reduced &&
          (Math.abs(prevRect.width - nextRect.width) > 0.5 ||
           Math.abs(prevRect.height - nextRect.height) > 0.5)) {
        bar.animate(
            [
              {width: `${prevRect.width}px`, height: `${prevRect.height}px`},
              {width: `${nextRect.width}px`, height: `${nextRect.height}px`},
            ],
            {duration: 180, easing: 'cubic-bezier(0.2, 0.8, 0.2, 1)'});
      }
      if (prevKind !== kind) {
        row.animate(
            [{opacity: 0}, {opacity: 1}],
            reduced ?
                {duration: 100, easing: 'ease-out'} :
                {duration: 180, easing: 'cubic-bezier(0.2, 0.8, 0.2, 1)'});
      }
    }

    if (!hasMounted) {
      hasMounted = true;
      if (options.focusOnOpen) {
        bar.focus({preventScroll: true});
      }
    }

    if (prevKind !== kind) {
      announce(announcement);
    }

    syncLeaveTimer();
  }

  return {
    render,
    close: beginClose,
    setSide(side: TranslateBarSide): void {
      bar.setAttribute('side', side);
    },
    focusBar(): void {
      bar.focus({preventScroll: true});
    },
  };
}
