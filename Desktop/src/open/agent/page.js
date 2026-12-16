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
    for (let node; content.length < limit && (node = walker.nextNode());) {
      if (!node.parentElement || !visible(node.parentElement)) continue;
      const part = node.data.replace(/\s+/g, ' ').trim();
      if (!part) continue;
      if (content) content += ' ';
      content += part.slice(0, limit - content.length);
    }
    return content;
  }

  // codePointAt combines a high surrogate with the following low surrogate.
  const splitsPair = (s, index) => s.codePointAt(index - 1) > 0xffff;

  if (command === 'open') {
    resetAgentState();
    return {origin: location.origin};
  }
  if (command === 'wait') {
    return visibleText(document.body, 100000).includes(arg) ?
        {ok: true} : {error: 'waiting'};
  }
  if (command === 'read' || command === 'changes') {
    const offset = Number(arg || 0);
    let end = offset + 4000;
    // Look ahead one unit to detect a split pair or more text.
    const content = visibleText(document.body, end + 1);
    if (offset > content.length || splitsPair(content, offset))
      return {error: 'invalid_offset'};
    if (splitsPair(content, end)) end--;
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
    if (el.getRootNode() !== document || !visible(el) ||
        el.matches(':disabled,[aria-disabled="true"]') ||
        !el.getClientRects().length) return;
    let role, destination, method;
    if (el instanceof HTMLAnchorElement) {
      if (!safeURL(el.href) || el.hasAttribute('download') ||
          !['', '_self'].includes(el.target)) return;
      role = 'link';
      destination = el.href;
    } else if (el instanceof HTMLButtonElement ||
               (el instanceof HTMLInputElement && el.type === 'submit')) {
      if (el.form && el.type === 'submit') {
        destination = el.hasAttribute('formaction') ? el.formAction : el.form.action;
        if (!safeURL(destination) ||
            !['', '_self'].includes(el.formTarget || el.form.target)) return;
        method = el.hasAttribute('formmethod') ? el.formMethod : el.form.method;
      }
      role = 'button';
    } else if (el instanceof HTMLInputElement && ['checkbox', 'radio'].includes(el.type)) {
      role = el.type;
    } else if (el instanceof HTMLInputElement && ['search', 'text'].includes(el.type) &&
               !el.readOnly && ['', 'on', 'off'].includes(el.autocomplete)) {
      role = 'textbox';
    } else {
      return;
    }
    const label = el.getAttribute('aria-label') || visibleText(el.labels?.[0] || el, 101) ||
        el.placeholder || el.title || '';
    const normalized = label.replace(/\s+/g, ' ').trim();
    const name = normalized.slice(0, splitsPair(normalized, 100) ? 99 : 100);
    if (/password|passcode|secret|token|credit.card|one.time.code|\botp\b/i.test(
        [name, el.name, el.id].join(' '))) return;
    const item = {el, role, name, type: el.type, form: el.form, destination, method};
    if (role === 'checkbox' || role === 'radio') item.checked = el.checked;
    if (role === 'checkbox') item.indeterminate = el.indeterminate;
    return item;
  }

  if (command === 'snapshot') {
    const refs = globalThis[key] = new Map();
    const controls = [];
    for (const el of document.querySelectorAll('a[href],button,input')) {
      const item = describe(el);
      if (!item) continue;
      if (controls.length === 80) return {controls, truncated: true};
      const ref = '@' + (++nextRef);
      refs.set(ref, item);
      // Keep action details private to this document.
      const {role, name, checked} = item;
      controls.push({ref, role, name, checked});
    }
    return {controls};
  }

  const item = globalThis[key]?.get(arg);
  if (!item) return {error: 'stale_ref'};
  const {el, role} = item;
  const current = describe(el);
  if (!current || Object.keys(item).some(k => item[k] !== current[k]))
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

// A same-document route change can reuse controls. History restoration
// must not resurrect old references either.
function resetAgentState() {
  delete globalThis[Symbol.for('open.agent.refs')];
  delete openAgent.last;
}
navigation.addEventListener('currententrychange', resetAgentState);
addEventListener('pagehide', resetAgentState);
