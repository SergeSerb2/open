// Small helpers for the pages that the browser draws.

export function element<K extends keyof HTMLElementTagNameMap>(
    tag: K, text = '', className = ''): HTMLElementTagNameMap[K] {
  const node = document.createElement(tag);
  node.className = className;
  node.textContent = text;
  return node;
}

export function button(label: string, run: () => void, style = '') {
  const node = element('button', label, style);
  node.onclick = run;
  return node;
}
