// Run in an isolated world. The CLI calls this only on the top document.
// Return neither markup nor form values, link targets or full URLs.
function openAgent([command, arg, text], nextRef) {
  if (!['http:', 'https:'].includes(location.protocol) ||
      location.username || location.password || !document.body) {
    return {error: 'unsupported_page'};
  }

  const key = Symbol.for('open.agent.refs');
  const hidden = '[hidden],[inert],[aria-hidden="true"],[contenteditable],' +
      'script,style,template,noscript,textarea,select,iframe';
  const visible = el => !el.closest(hidden) &&
      el.checkVisibility({visibilityProperty: true, opacityProperty: true});

  function visibleText(root, limit) {
    const walker = document.createTreeWalker(root, NodeFilter.SHOW_TEXT);
    let content = '';
    for (let node; (node = walker.nextNode()) && content.length <= limit;) {
      if (!node.parentElement || !visible(node.parentElement)) continue;
      const part = node.data.replace(/\s+/g, ' ').trim();
      if (part) content += (content ? ' ' : '') + part.slice(0, limit + 1 - content.length);
    }
    return content;
  }

  if (command === 'open') {
    delete globalThis[key];
    delete openAgent.last;
    return {origin: location.origin};
  }
  if (command === 'wait') {
    return visibleText(document.body, 100000).includes(arg) ?
        {ok: true} : {error: 'waiting'};
  }
  if (command === 'read' || command === 'changes') {
    const offset = Number(arg || 0);
    let end = offset + 4000;
    const content = visibleText(document.body, end);
    if (offset > content.length) return {error: 'invalid_offset'};
    if (content.length > end && /[\uD800-\uDBFF]/.test(content[end - 1])) end--;
    const result = {text: content.slice(offset, end)};
    if (content.length > end) result.next = end;
    if (!offset) {
      if (command === 'changes' && openAgent.last?.text === result.text &&
          openAgent.last.next === result.next) return {unchanged: true};
      openAgent.last = result;
    }
    return result;
  }

  function safeURL(value) {
    const url = URL.parse(value);
    return url && ['http:', 'https:'].includes(url.protocol) &&
        !url.username && !url.password;
  }

  function describe(el) {
    if (!el.isConnected || !visible(el) || el.matches(':disabled,[aria-disabled="true"]') ||
        !el.getClientRects().length) return;
    let role;
    if (el instanceof HTMLAnchorElement) {
      if (!safeURL(el.href) || el.hasAttribute('download') ||
          !['', '_self'].includes(el.target)) return;
      role = 'link';
    } else if (el instanceof HTMLButtonElement ||
               (el instanceof HTMLInputElement && el.type === 'submit')) {
      if (el.form && el.type === 'submit' &&
          (!safeURL(el.hasAttribute('formaction') ? el.formAction : el.form.action) ||
           !['', '_self'].includes(el.formTarget || el.form.target))) return;
      role = 'button';
    } else if (el instanceof HTMLInputElement && ['checkbox', 'radio'].includes(el.type)) {
      role = el.type;
    } else if (el instanceof HTMLInputElement && ['search', 'text'].includes(el.type) &&
               !el.readOnly && ['', 'on', 'off'].includes(el.autocomplete)) {
      role = 'textbox';
    } else {
      return;
    }
    const label = el.getAttribute('aria-label') || visibleText(el.labels?.[0] || el, 100) ||
        el.placeholder || el.title || '';
    const name = label.replace(/\s+/g, ' ').trim().slice(0, 100);
    if (/password|passcode|secret|token|credit.card|one.time.code|\botp\b/i.test(
        [name, el.name, el.id].join(' '))) return;
    const info = {role, name};
    if (role === 'checkbox' || role === 'radio') info.checked = el.checked;
    return info;
  }

  if (command === 'snapshot') {
    const refs = globalThis[key] = new Map();
    const controls = [];
    for (const el of document.querySelectorAll('a[href],button,input')) {
      const info = describe(el);
      if (!info) continue;
      if (controls.length === 80) return {controls, truncated: true};
      const ref = '@' + (++nextRef);
      refs.set(ref, {el, ...info, href: el.href});
      controls.push({ref, ...info});
    }
    return {controls};
  }

  const item = globalThis[key]?.get(arg);
  if (!item) return {error: 'stale_ref'};
  const {el, role, name, href} = item;
  const current = describe(el);
  if (current?.role !== role || current.name !== name || el.href !== href)
    return {error: 'stale_ref'};
  if (command === 'fill' && role === 'textbox') {
    el.value = text;
    el.dispatchEvent(new Event('input', {bubbles: true}));
    el.dispatchEvent(new Event('change', {bubbles: true}));
    return {ok: true};
  }
  if (command === 'click' && role !== 'textbox') {
    el.click();
    return {ok: true};
  }
  return {error: 'wrong_control'};
}

// A history restoration must not resurrect old references.
addEventListener('pagehide', () => {
  delete globalThis[Symbol.for('open.agent.refs')];
  delete openAgent.last;
});
