// The only script that runs for an agent. It runs in an isolated world, so the
// page cannot change it. open-agent (isolated mode) and the browser (connected
// mode) both compile in this file. `this` is the control or the document.
//
// It never returns markup, a link target or the value of a protected field.
// A string result is an error code. See errors.go.
function openAgent(command, arg) {
  const protectedHint = /password|one-time-code|\bcc-/;
  const isPassword = el => el instanceof HTMLInputElement &&
      (el.type === 'password' || protectedHint.test(el.autocomplete));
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

  if (command === 'mark') {
    const visit = root => {
      for (const el of root.querySelectorAll('*')) {
        if (el.matches('a,button,input')) seen.set(el, target(el));
        if (el.shadowRoot) visit(el.shadowRoot);
      }
    };
    visit(this);
    return null;
  }

  const el = this.nodeType === Node.ELEMENT_NODE ? this : this.parentElement;
  if (!el?.isConnected) return 'stale_ref';
  if (seen.has(el) && seen.get(el) !== target(el)) return 'stale_ref';
  const disabled = el.matches(':disabled') || !!el.closest('[aria-disabled="true"]');

  if (command === 'files') {
    if (!(el instanceof HTMLInputElement) || el.type !== 'file') return 'not_a_file_field';
    return {files: Array.from(el.files, f => f.name), multiple: el.multiple};
  }
  if (command === 'value') {
    if (isPassword(el)) return 'protected_field';
    if (el instanceof HTMLInputElement || el instanceof HTMLTextAreaElement ||
        el instanceof HTMLSelectElement) return {text: el.value};
    return el.isContentEditable ? {text: el.innerText} : 'wrong_control';
  }
  if (command === 'over') {
    // A bare :hover matches only links on pages without a doctype.
    return {ok: [el, ...(el.labels ?? [])].some(e => e.matches(CSS.escape(e.localName) + ':hover'))};
  }
  if (disabled) return 'disabled';
  if (command === 'select') {
    if (!(el instanceof HTMLSelectElement)) return 'wrong_control';
    const wanted = arg.map(name => Array.from(el.options).find(o =>
        !o.disabled && (o.label.trim() === name || o.value === name)));
    if (wanted.includes(undefined) || (wanted.length > 1 && !el.multiple)) return 'no_option';
    for (const o of el.options) o.selected = wanted.includes(o);
    el.dispatchEvent(new Event('input', {bubbles: true}));
    el.dispatchEvent(new Event('change', {bubbles: true}));
    return {ok: true};
  }
  if (command === 'type') {
    if (isPassword(el)) return 'protected_field';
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
