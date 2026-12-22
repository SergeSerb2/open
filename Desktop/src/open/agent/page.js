// The only script that runs for an agent. It runs in an isolated world, so the
// page cannot change it. open-agent (isolated mode) and the browser (connected
// mode) both compile in this file. `this` is the control or the document.
//
// It never returns markup, a link target or the value of a protected field.
// A string result is an error code. See errors.go.
function openAgent(command, arg) {
  // A password, a code or card data. Once such a field, always such a field: a
  // "show password" button only changes the type. The browser also knows fields
  // that changed before this script saw them. See 0118.
  const secrets = globalThis.openAgentSecrets ??= new WeakSet();
  const isSecret = el => {
    if (el.matches('input,select,textarea') && (el.type === 'password' ||
        /password|one-time-code|cc-/i.test(el.getAttribute('autocomplete')))) secrets.add(el);
    return secrets.has(el);
  };
  // Where a control leads. A change between the snapshot and the action means
  // that the agent chose something else.
  const target = el => {
    const form = el.type === 'submit' || el.type === 'image' ? el.form : null;
    if (form) {
      return [el.hasAttribute('formaction') ? el.formAction : form.action,
              el.formMethod || form.method].join(' ');
    }
    return el instanceof HTMLAnchorElement ? el.href : '';
  };
  const seen = globalThis.openAgentTargets ??= new WeakMap();

  // The element under the pointer, or with the focus, also inside shadow trees.
  // A bare :hover matches only links on pages without a doctype.
  const deepest = (root, find) => {
    for (let found = null;;) {
      const next = root && find(root);
      if (!next || next === found) return found;
      found = next;
      root = next.shadowRoot;
    }
  };
  // The browser sees what is inside a control, but not what is around it when a
  // page keeps its shadow root closed.
  const inClosed = el => {
    for (let root = el.getRootNode(); root instanceof ShadowRoot; root = root.host.getRootNode()) {
      if (!root.host.shadowRoot) return true;
    }
    return false;
  };
  const isFrame = el => ['iframe', 'frame', 'embed', 'object', 'fencedframe'].includes(el?.localName);

  // What the browser must know before it presses here. It decides if the person
  // has to answer first. `from` is the element that gets the press, and `el`
  // the control that the agent chose.
  const facts = (from, el, enter) => {
    const roles = ['button', 'link', 'menuitem', 'menuitemcheckbox', 'menuitemradio', 'tab', 'option',
      'checkbox', 'switch', 'radio', 'combobox', 'textbox', 'searchbox', 'treeitem', 'gridcell'];
    const isControl = n => n.matches('a,area,button,input,select,textarea,summary,label,[onclick],[tabindex]') ||
        n.isContentEditable || roles.includes(n.getAttribute('role'));
    const isNative = n => n.matches('a[href],area,button,input,select,textarea,summary');
    const up = n => n.assignedSlot ?? n.parentElement ?? n.getRootNode().host;
    const chain = n => {
      const nodes = [];
      for (; n; n = up(n)) nodes.push(n);
      return nodes;
    };
    let above = chain(from);
    if (inClosed(el)) {
      // The document names only the host. The press goes to the control in it.
      const inside = chain(el);
      if (inside.includes(from)) above = inside;
    }
    let last = Math.max(above.findIndex(isControl), above.indexOf(el));
    // A press also reaches the button or label around a control.
    above.forEach((n, i) => {
      if (i > last && (n.localName === 'button' ||
          n.localName === 'label' && !above.slice(0, i).some(isNative))) last = i;
    });
    const path = above.slice(0, last + 1);
    if (!path.includes(el)) path.push(el);
    let top = above[last] ?? el;
    if (top instanceof HTMLLabelElement && top.control) path.push(top = top.control);
    globalThis.openAgentTop = top;

    // `partial` means that there is more than the browser gets to see.
    let partial = false;
    const cut = text => {
      const clean = (text ?? '').trim().replace(/\s+/g, ' ');
      partial ||= clean.length > 300;
      return clean.slice(0, 300);
    };
    const isEditor = top.isContentEditable || top instanceof HTMLTextAreaElement ||
        ['textbox', 'searchbox'].includes(top.getAttribute('role')) ||
        top instanceof HTMLInputElement &&
            !['button', 'submit', 'image', 'reset', 'checkbox', 'radio', 'file', 'range', 'color'].includes(top.type);
    // All names of these controls, first what the person sees.
    const namesOf = (path, top, withText) => {
      const names = new Set(withText ? [cut(top.innerText), cut(path[0].innerText)] : []);
      const add = n => {
        if (n instanceof HTMLInputElement && ['button', 'submit', 'reset'].includes(n.type) && !isSecret(n)) names.add(cut(n.value));
        for (const label of n.labels ?? []) names.add(cut(label.innerText));
        for (const key of ['aria-label', 'title', 'alt', 'placeholder']) names.add(cut(n.getAttribute(key)));
        for (const id of (n.getAttribute('aria-labelledby') ?? '').split(/\s+/)) {
          if (id) names.add(cut(n.getRootNode().getElementById?.(id)?.textContent));
        }
      };
      path.forEach(add);
      if (withText) {
        Array.from(top.querySelectorAll('[aria-label],[title],[alt]'))
            .filter(n => { while (n !== top && !isControl(n)) n = up(n); return n === top; }).forEach(add);
        names.add(cut(top.querySelector('svg title')?.textContent));
      }
      names.delete('');
      partial ||= names.size > 16;
      return [...names].slice(0, 16);
    };
    // The text of a field is what somebody wrote, not its name.
    const names = namesOf(path, top, !isEditor && !(top instanceof HTMLSelectElement));

    // A field with the name "method" hides the form's own property.
    const own = (form, key) => Object.getOwnPropertyDescriptor(HTMLFormElement.prototype, key).get.call(form);
    const isSubmit = n => ['submit', 'image'].includes(n.type) && n.matches('button,input');
    // Enter in a field presses the first of these. form.elements has no images.
    const submitsOf = form => Array.from(form.getRootNode().querySelectorAll('button,input'))
        .filter(n => n.form === form && isSubmit(n));
    const isButton = isSubmit(top) || top.matches('button,input[type=button],input[type=reset]');
    const form = (isButton ? isSubmit(top) : enter && top instanceof HTMLInputElement) ? top.form : null;
    const fields = form ? Array.from(own(form, 'elements')) : [];
    const button = isButton ? top : form && submitsOf(form)[0];
    const method = form && ((button?.hasAttribute('formmethod') && button.formMethod) || own(form, 'method'));
    // In a form with a submit button, these only choose what the button sends.
    const isField = !enter && !!top.form && (top instanceof HTMLSelectElement ||
        top instanceof HTMLInputElement && ['checkbox', 'radio'].includes(top.type)) &&
        submitsOf(top.form).some(b => !b.matches(':disabled') && b.checkVisibility({visibilityProperty: true, opacityProperty: true}));
    const action = form && ((button?.hasAttribute('formaction') && button.formAction) || own(form, 'action'));
    // An amount helps only if there is no doubt which one counts.
    const money = /(?:R?\$|[€£¥₹₩]|\b(?:USD|EUR|GBP|JPY|INR|KRW|CNY|CHF|CAD|AUD|BRL)\b)\s?\d[\d.,]*|\d[\d.,]*\s?(?:[€£¥₹₩元円원]|\b(?:USD|EUR|GBP|JPY|INR|KRW|CNY|CHF|CAD|AUD|BRL)\b)/g;
    let amounts = new Set();
    for (let n = top, i = 0; n && i < 8 && !amounts.size; n = up(n), ++i) {
      const text = n.innerText ?? '';
      amounts = new Set(text.match(money));
      if (text.length > 5000) break;
    }
    const link = above.find(n => n.matches('a,area'))?.href?.toString() ?? '';
    return {
      names,
      hidden: inClosed(from) || inClosed(el),
      button: button && button !== top ? namesOf([button], button, true) : null,
      language: path.concat(above).map(n => n.lang || n.getAttribute('lang')).find(Boolean) ?? '',
      link: link.slice(0, 2000),
      submits: !!form && method !== 'dialog',
      to: action ? action.slice(0, 2000) : '',
      chosen: fields.filter(f => f instanceof HTMLSelectElement)
          .flatMap(f => Array.from(f.selectedOptions).filter(o => !o.defaultSelected && o.index > 0))
          .slice(0, 8).map(o => cut(o.label)),
      field: isField,
      plain: method === 'get' && !fields.some(isSecret),
      fields: fields.filter(f => f.checkVisibility() && f.type !== 'submit' && f.localName !== 'button')
          .map(f => cut(f.labels?.[0]?.innerText || f.getAttribute('aria-label') || f.placeholder || f.name)
              .slice(0, 40)).filter(Boolean).slice(0, 8),
      editor: isEditor,
      search: top instanceof HTMLInputElement && (top.type === 'search' ||
          top.getAttribute('role') === 'searchbox' || !!top.closest('search,[role="search"]')),
      amount: amounts.size === 1 ? [...amounts][0] : '',
      partial: partial || link.length > 2000,
    };
  };

  if (command === 'mark') {
    const visit = root => {
      for (const el of root.querySelectorAll('*')) {
        if (el.matches('a,button,input')) seen.set(el, target(el));
        isSecret(el);
        if (el.shadowRoot) visit(el.shadowRoot);
      }
    };
    visit(this);
    return null;
  }

  if (command === 'top') return globalThis.openAgentTop;  // The control of the last facts.
  if (command === 'focus') {
    const found = deepest(this, root => root.activeElement);
    if (isFrame(found)) return 'covered';
    return found && found !== this.body ? facts(found, found, arg === 'Enter') : {names: [], none: true};
  }

  const el = this.nodeType === Node.ELEMENT_NODE ? this : this.parentElement;
  if (command === 'cover') {
    // Hides this field while the browser takes a picture.
    const styles = globalThis.openAgentStyles ??= new WeakMap();
    if (arg === 'check') {
      return getComputedStyle(el).opacity === '0' ? {ok: true} : 'cover_lost';
    }
    if (arg) {
      if (!styles.has(el)) styles.set(el, el.getAttribute('style'));
      el.style.setProperty('transition', 'none', 'important');
      el.style.setProperty('opacity', '0', 'important');
    } else if (styles.has(el)) {
      const style = styles.get(el);
      el.style.cssText = style ?? '';
      if (style === null) el.removeAttribute('style');
      styles.delete(el);
    }
    return {ok: true};
  }
  const isStale = !el?.isConnected || seen.has(el) && seen.get(el) !== target(el);
  // Between two presses, a changed control is no error. The browser stops there.
  if (isStale) return arg === 'again' ? {ok: false} : 'stale_ref';
  const disabled = el.matches(':disabled') || !!el.closest('[aria-disabled="true"]');

  if (command === 'files') {
    if (!(el instanceof HTMLInputElement) || el.type !== 'file') return 'not_a_file_field';
    return {files: Array.from(el.files, f => f.name), multiple: el.multiple};
  }
  if (command === 'value') {
    if (isSecret(el)) return 'protected_field';
    if (el instanceof HTMLInputElement || el instanceof HTMLTextAreaElement ||
        el instanceof HTMLSelectElement) return {text: el.value};
    return el.isContentEditable ? {text: el.innerText} : 'wrong_control';
  }
  if (command === 'over') {
    const ok = [el, ...(el.labels ?? [])].some(e => e.matches(CSS.escape(e.localName) + ':hover'));
    if (!ok || !arg) return {ok};
    const under = deepest(document, root => Array.from(root.querySelectorAll(':not(x):hover')).at(-1)) ?? el;
    // The control under the pointer is in another document, with its own refs.
    if (isFrame(under)) return arg === 'again' ? {ok: false} : 'wrong_control';
    return {ok, ...facts(under, el, false)};
  }
  if (command === 'facts') {
    const chosen = arg && el instanceof HTMLSelectElement ?
        Array.from(el.options).filter(o => arg.includes(o.label.trim()) || arg.includes(o.value)).map(o => o.label) : [];
    const found = facts(el, el, false);
    return {...found, names: found.names.concat(chosen)};
  }
  if (disabled) return 'disabled';
  if (command === 'select') {
    if (!(el instanceof HTMLSelectElement)) return 'wrong_control';
    if (isSecret(el)) return 'protected_field';
    const wanted = arg.map(name => Array.from(el.options).find(o =>
        !o.disabled && (o.label.trim() === name || o.value === name)));
    if (wanted.includes(undefined) || (wanted.length > 1 && !el.multiple)) return 'no_option';
    for (const o of el.options) o.selected = wanted.includes(o);
    el.dispatchEvent(new Event('input', {bubbles: true}));
    el.dispatchEvent(new Event('change', {bubbles: true}));
    return {ok: true};
  }
  if (command === 'type') {
    if (isSecret(el)) return 'protected_field';
    if (el.readOnly) return 'disabled';
    if (el instanceof HTMLInputElement) {
      if (['date', 'time', 'month', 'week', 'datetime-local', 'color', 'range'].includes(el.type)) {
        // These have no text to type into.
        el.focus();
        el.value = arg;
        el.dispatchEvent(new Event('input', {bubbles: true}));
        el.dispatchEvent(new Event('change', {bubbles: true}));
        return {ok: true};
      }
      if (!['text', 'search', 'email', 'url', 'tel', 'number'].includes(el.type)) return 'wrong_control';
    } else if (!(el instanceof HTMLTextAreaElement) && !el.isContentEditable) {
      return 'wrong_control';
    }
    el.scrollIntoView({block: 'center', inline: 'center', behavior: 'instant'});
    el.focus({preventScroll: true});
    return el.matches(':focus') || el.contains(el.getRootNode().activeElement) ?
        {focused: true} : 'covered';
  }

  // 'click', 'download', 'upload' and 'show': return the element to aim at.
  const file = el instanceof HTMLInputElement && el.type === 'file';
  if (command === 'click') {
    if (file) return 'use_upload';
    if (el instanceof HTMLSelectElement && !el.multiple) return 'use_select';
    if (el instanceof HTMLAnchorElement && el.hasAttribute('download')) return 'use_download';
  }
  if (command === 'upload') return file ? el : 'not_a_file_field';
  const box = node => Array.from(node.getClientRects()).find(r => r.width > 1 && r.height > 1);
  const usable = node => box(node) &&
      node.checkVisibility({visibilityProperty: true, opacityProperty: true});
  // Styled checkboxes hide the input and show its label.
  const aim = [el, ...(el.labels ?? [])].find(usable);
  if (!aim) return 'hidden';
  aim.scrollIntoView({block: 'nearest', inline: 'nearest', behavior: 'instant'});
  if (command === 'show') return {ok: true};
  const hits = () => {
    const r = box(aim);
    const hit = r && aim.getRootNode().elementFromPoint(r.x + r.width / 2, r.y + r.height / 2);
    return hit && (aim.contains(hit) || Array.from(el.labels ?? []).some(l => l.contains(hit)));
  };
  if (!hits()) aim.scrollIntoView({block: 'center', inline: 'center', behavior: 'instant'});
  return hits() ? aim : 'covered';
}
