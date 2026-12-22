// Open Desktop isolated-world page translator (ISOLATED_WORLD_ID_OPEN_TRANSLATE).
//
// Runs inside a classic IIFE so Chromium's WebUI ts_library output can be
// executed directly via WebLocalFrame::RequestExecuteScript without module
// syntax, innerHTML, or DOMParser (compatible with strict CSP and Trusted
// Types).
//
// Scope note: iframes (same-origin and cross-origin) are not translated in
// this version; only the primary main document and its open shadow roots are
// walked.

(() => {
  const GLOBAL_KEY = '__openTranslate';
  const g = globalThis as unknown as Record<string, unknown>;
  if (g[GLOBAL_KEY]) {
    return;
  }

  interface StartOptions {
    session: number;
    sourceLang: string;
    targetLang: string;
    htmlMode?: boolean;
    maxBatch?: number;
    maxBatchChars?: number;
    maxPieceChars?: number;
  }

  interface BatchPiece {
    id: number;
    text: string;
  }

  interface NextResult {
    session: number;
    done: boolean;
    batchId?: number;
    htmlMode?: boolean;
    totalPieces?: number;
    pieces?: BatchPiece[];
  }

  interface ApplyBatchInput {
    session: number;
    batchId: number;
    pieces: Array<{id: number; text: string}>;
  }

  interface ApplyResult {
    ok: boolean;
    session: number;
    applied: number;
    error?: string;
  }

  interface StartResult {
    ok: boolean;
    session: number;
    totalPieces: number;
    error?: string;
  }

  interface SimpleResult {
    ok: boolean;
    session: number;
  }

  type ParsedNode =
    | {kind: 'text'; text: string}
    | {kind: 'el'; tag: string; index: number; children: ParsedNode[]};

  interface InlineSnapshot {
    el: Element;
    tag: string;
    originalChildren: Node[];
  }

  interface SegmentPiece {
    kind: 'segment';
    id: number;
    parent: Node;
    // Exact original contiguous slice of child nodes replaced by this segment.
    originalNodes: Node[];
    // Snapshot of every inline element referenced by index i in this segment.
    elements: InlineSnapshot[];
    // Snapshot of every original Text node's value inside this segment.
    textOriginals: Map<Text, string>;
    // Synthetic Text nodes created by apply(), so revert only cleans what we
    // created and preserves unrelated nodes added later by the page.
    createdNodes: Set<Node>;
    // Exact anchor sibling after originalNodes at snapshot time (null = end).
    afterAnchor: Node | null;
    // Original child anchor before originalNodes (null = start).
    beforeAnchor: Node | null;
    leadingSpace: string;
    trailingSpace: string;
    serialized: string;
    applied: boolean;
    // For reverting per-block dir/lang overrides if applied.
    blockEl: Element | null;
  }

  interface SplitTextGroup {
    node: Text;
    originalValue: string;
    chunks: string[];
    translated: Array<string | null>;
    appliedAny: boolean;
  }

  interface TextChunkPiece {
    kind: 'text-chunk';
    id: number;
    group: SplitTextGroup;
    chunkIndex: number;
    leadingSpace: string;
    trailingSpace: string;
    serialized: string;
    applied: boolean;
    blockEl: Element | null;
  }

  interface AttrPiece {
    kind: 'attr';
    id: number;
    el: Element;
    attr: TranslatableAttr;
    originalValue: string;
    appliedValue: string | null;
    serialized: string;
    applied: boolean;
  }

  interface TitlePiece {
    kind: 'title';
    id: number;
    originalValue: string;
    appliedValue: string | null;
    serialized: string;
    applied: boolean;
  }

  type PieceRecord = SegmentPiece | TextChunkPiece | AttrPiece | TitlePiece;

  type TranslatableAttr = 'title' | 'alt' | 'placeholder' | 'aria-label';

  const TRANSLATABLE_ATTRS: readonly TranslatableAttr[] = [
    'title',
    'alt',
    'placeholder',
    'aria-label',
  ];

  // Block-level elements treated as translation roots when they do not wrap
  // nested block-level elements.
  const BLOCK_TAGS = new Set([
    'P',
    'LI',
    'H1',
    'H2',
    'H3',
    'H4',
    'H5',
    'H6',
    'TD',
    'TH',
    'FIGCAPTION',
    'BLOCKQUOTE',
    'BUTTON',
    'LABEL',
    'DT',
    'DD',
    'SUMMARY',
    'CAPTION',
    'LEGEND',
    'ADDRESS',
  ]);

  // Elements that break inline segments (block containers).
  const CONTAINER_BREAK_TAGS = new Set([
    'ADDRESS',
    'ARTICLE',
    'ASIDE',
    'BLOCKQUOTE',
    'BR',
    'CAPTION',
    'DD',
    'DETAILS',
    'DIALOG',
    'DIV',
    'DL',
    'DT',
    'FIELDSET',
    'FIGCAPTION',
    'FIGURE',
    'FOOTER',
    'FORM',
    'H1',
    'H2',
    'H3',
    'H4',
    'H5',
    'H6',
    'HEADER',
    'HR',
    'LI',
    'MAIN',
    'NAV',
    'OL',
    'P',
    'SECTION',
    'SUMMARY',
    'TABLE',
    'TBODY',
    'TD',
    'TFOOT',
    'TH',
    'THEAD',
    'TR',
    'UL',
  ]);

  // Elements whose subtrees are never translated.
  // Note: IFRAME is intentionally skipped; iframes are not translated in this
  // version.
  const SKIP_SUBTREE_TAGS = new Set([
    'SCRIPT',
    'STYLE',
    'NOSCRIPT',
    'TEMPLATE',
    'CODE',
    'PRE',
    'KBD',
    'SAMP',
    'VAR',
    'TEXTAREA',
    'INPUT',
    'SELECT',
    'OPTION',
    'OPTGROUP',
    'SVG',
    'MATH',
    'CANVAS',
    'IFRAME',
    'OBJECT',
    'EMBED',
    'AUDIO',
    'VIDEO',
    'HEAD',
    'TITLE',
    'META',
    'LINK',
    'BASE',
    'SLOT',
  ]);

  // Inline elements serialized with an index so existing DOM nodes, hrefs,
  // event listeners, and focus survive translation.
  const INLINE_TAG_MAP: Readonly<Record<string, string>> = {
    A: 'a',
    B: 'b',
    STRONG: 'b',
    I: 'i',
    EM: 'i',
    U: 'u',
    SPAN: 'span',
  };

  const ALLOWED_RETURN_TAGS = new Set(['a', 'b', 'i', 'u', 'span']);

  const RTL_LANGS = new Set([
    'ar',
    'ckb',
    'dv',
    'fa',
    'he',
    'iw',
    'ps',
    'sd',
    'syr',
    'ug',
    'ur',
    'yi',
  ]);

  const HAS_LETTER_RE = /\p{L}/u;
  const HAS_WORD_CHAR_RE = /[\p{L}\p{N}]/u;
  const SLICE_BUDGET_MS = 8;
  const MAX_OBSERVES_PER_SLICE = 250;
  const MUTATION_DEBOUNCE_MS = 150;
  const BATCH_FLUSH_DELAY_MS = 20;
  const MAX_TOTAL_PIECES = 100000;

  // ---------------------------------------------------------------------------
  // State (scoped to the isolated world)
  // ---------------------------------------------------------------------------

  let activeSession = 0;
  let targetLang = '';
  let targetDir: 'ltr' | 'rtl' = 'ltr';
  let htmlMode = true;
  let maxBatch = 16;
  let maxBatchChars = 1500;
  let maxPieceChars = 600;

  let nextPieceId = 0;
  let nextBatchId = 0;
  let totalEnqueuedPieces = 0;
  let applying = false;

  // Piece lookup and history (kept across stop() so revert() still works).
  const piecesById = new Map<number, PieceRecord>();
  const appliedOrder: PieceRecord[] = [];
  // Tracks the latest piece(s) per DOM block so SPA mutations can re-translate.
  let blockPieces = new WeakMap<Element, PieceRecord[]>();
  let observedElements = new WeakSet<Element>();
  let extractedElements = new WeakSet<Element>();
  let visibleElements = new WeakSet<Element>();
  let observedShadowRoots = new WeakSet<ShadowRoot>();

  // Saved document/element lang & dir attributes for exact revert.
  interface LangDirSnapshot {
    el: Element;
    lang: string | null;
    dir: string | null;
  }
  const langDirSnapshots = new Map<Element, LangDirSnapshot>();
  let docTitleOriginal: string | null = null;
  let docTitleApplied: string | null = null;
  let docTitleEnqueued = false;

  // Ready pieces queue waiting to be pulled by next().
  const readyQueue: BatchPiece[] = [];
  let pendingNextResolve: ((value: NextResult) => void) | null = null;
  let pendingNextSession = 0;
  let batchFlushTimer: number | null = null;

  // Time-sliced DOM scan cursor stack: each entry is either a root/subtree to
  // scan without its siblings (`walkSiblings: false`) or a sibling chain
  // (`walkSiblings: true`). Every pop does O(1) work (never iterates all
  // children of a huge container like a 20,000-child <body> in one tick).
  interface ScanItem {
    node: Node;
    walkSiblings: boolean;
  }
  let scanStack: ScanItem[] = [];
  let scanScheduled = false;
  let scanTimer: number | null = null;
  let scanChannel: MessageChannel | null = null;

  // Elements reported visible by IntersectionObserver, processed in slices.
  let visibleWorkQueue: Element[] = [];
  let visibleWorkScheduled = false;
  let visibleWorkTimer: number | null = null;
  let visibleChannel: MessageChannel | null = null;

  // Observers and timers.
  let intersectionObserver: IntersectionObserver | null = null;
  const mutationObservers: MutationObserver[] = [];
  let dirtyNodes = new Set<Node>();
  let dirtyAttrs = new Map<Element, Set<TranslatableAttr>>();
  let mutationTimer: number | null = null;
  let pageHideListenerAttached = false;

  // ---------------------------------------------------------------------------
  // Utility helpers (zero layout reads)
  // ---------------------------------------------------------------------------

  function isRtlLang(lang: string): boolean {
    const primary = lang.trim().toLowerCase().split(/[-_]/)[0] ?? '';
    return RTL_LANGS.has(primary);
  }

  function hasTranslatableText(text: string): boolean {
    return HAS_LETTER_RE.test(text);
  }

  function escapeHtmlText(text: string): string {
    return text
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;');
  }

  function decodeHtmlEntities(text: string): string {
    if (!text.includes('&')) {
      return text;
    }
    return text.replace(
      /&(#x[0-9a-fA-F]+|#[0-9]+|amp|lt|gt|quot|apos|nbsp);/g,
      (match, entity: string) => {
        if (entity === 'amp') return '&';
        if (entity === 'lt') return '<';
        if (entity === 'gt') return '>';
        if (entity === 'quot') return '"';
        if (entity === 'apos') return "'";
        if (entity === 'nbsp') return '\u00a0';
        if (entity.startsWith('#x') || entity.startsWith('#X')) {
          const cp = parseInt(entity.slice(2), 16);
          if (Number.isFinite(cp) && cp >= 0 && cp <= 0x10ffff) {
            return String.fromCodePoint(cp);
          }
          return match;
        }
        if (entity.startsWith('#')) {
          const cp = parseInt(entity.slice(1), 10);
          if (Number.isFinite(cp) && cp >= 0 && cp <= 0x10ffff) {
            return String.fromCodePoint(cp);
          }
          return match;
        }
        return match;
      },
    );
  }

  function isElementNoTranslate(el: Element): boolean {
    const attr = el.getAttribute('translate');
    if (attr !== null && attr.toLowerCase() === 'no') {
      return true;
    }
    if (el.classList && el.classList.contains('notranslate')) {
      return true;
    }
    return false;
  }

  function isElementContentEditable(el: Element): boolean {
    const attr = el.getAttribute('contenteditable');
    if (attr !== null) {
      const lower = attr.trim().toLowerCase();
      if (lower === '' || lower === 'true' || lower === 'plaintext-only') {
        return true;
      }
      if (lower === 'false') {
        return false;
      }
    }
    return (el as HTMLElement).isContentEditable === true;
  }

  function isSensitiveInput(el: Element): boolean {
    if (el.tagName !== 'INPUT') {
      return false;
    }
    const type = (el.getAttribute('type') ?? 'text').trim().toLowerCase();
    return type === 'password' || type === 'hidden';
  }

  function isElementHiddenAttr(el: Element): boolean {
    return el.hasAttribute('hidden');
  }

  function isSkippedSubtreeElement(el: Element): boolean {
    if (SKIP_SUBTREE_TAGS.has(el.tagName)) {
      return true;
    }
    if (isElementNoTranslate(el) || isElementContentEditable(el)) {
      return true;
    }
    return false;
  }

  function isAncestorSkipped(node: Node): boolean {
    let cur: Node | null = node;
    while (cur) {
      if (cur.nodeType === Node.ELEMENT_NODE) {
        const el = cur as Element;
        if (
          SKIP_SUBTREE_TAGS.has(el.tagName) ||
          isElementNoTranslate(el) ||
          isElementContentEditable(el)
        ) {
          return true;
        }
      } else if (cur.nodeType === Node.DOCUMENT_FRAGMENT_NODE) {
        const host: Element | undefined = (cur as ShadowRoot).host;
        if (host) {
          cur = host;
          continue;
        }
      }
      cur = cur.parentNode;
    }
    return false;
  }

  function canTranslateAttrsOn(el: Element): boolean {
    if (isSensitiveInput(el)) {
      return false;
    }
    if (isElementHiddenAttr(el) || isElementNoTranslate(el)) {
      return false;
    }
    if (isElementContentEditable(el)) {
      return false;
    }
    const tag = el.tagName;
    // Allow title/alt/placeholder/aria-label on visible non-password,
    // non-hidden <input>, <textarea>, <img>, and normal elements, while
    // skipping non-rendered or code elements.
    if (
      tag === 'SCRIPT' ||
      tag === 'STYLE' ||
      tag === 'NOSCRIPT' ||
      tag === 'TEMPLATE' ||
      tag === 'CODE' ||
      tag === 'PRE' ||
      tag === 'IFRAME' ||
      tag === 'HEAD' ||
      tag === 'TITLE' ||
      tag === 'META' ||
      tag === 'LINK' ||
      tag === 'BASE'
    ) {
      return false;
    }
    // Check ancestors for notranslate / contenteditable / code / pre / script.
    let parent: Node | null = el.parentNode;
    while (parent) {
      if (parent.nodeType === Node.ELEMENT_NODE) {
        const pel = parent as Element;
        if (
          SKIP_SUBTREE_TAGS.has(pel.tagName) ||
          isElementNoTranslate(pel) ||
          isElementContentEditable(pel)
        ) {
          return false;
        }
      } else if (parent.nodeType === Node.DOCUMENT_FRAGMENT_NODE) {
        const host: Element | undefined = (parent as ShadowRoot).host;
        if (host) {
          parent = host;
          continue;
        }
      }
      parent = parent.parentNode;
    }
    return true;
  }

  function hasAnyTranslatableAttr(el: Element): boolean {
    if (!canTranslateAttrsOn(el)) {
      return false;
    }
    for (const attr of TRANSLATABLE_ATTRS) {
      const val = el.getAttribute(attr);
      if (val && hasTranslatableText(val)) {
        return true;
      }
    }
    return false;
  }

  function isBlockOrBreakTag(tag: string): boolean {
    return BLOCK_TAGS.has(tag) || CONTAINER_BREAK_TAGS.has(tag);
  }

  function hasDirectTranslatableInlineContent(el: Element): boolean {
    for (let child = el.firstChild; child; child = child.nextSibling) {
      if (child.nodeType === Node.TEXT_NODE) {
        if (hasTranslatableText(child.nodeValue ?? '')) {
          return true;
        }
      } else if (child.nodeType === Node.ELEMENT_NODE) {
        const cel = child as Element;
        if (
          !isBlockOrBreakTag(cel.tagName) &&
          !isSkippedSubtreeElement(cel)
        ) {
          if (hasDirectTranslatableInlineContent(cel)) {
            return true;
          }
        }
      }
    }
    return false;
  }

  function containsBlockDescendant(el: Element): boolean {
    for (let child = el.firstChild; child; child = child.nextSibling) {
      if (child.nodeType === Node.ELEMENT_NODE) {
        const cel = child as Element;
        if (isBlockOrBreakTag(cel.tagName) && cel.tagName !== 'BR') {
          return true;
        }
        if (
          !isSkippedSubtreeElement(cel) &&
          containsBlockDescendant(cel)
        ) {
          return true;
        }
      }
    }
    return false;
  }

  function getDeepActiveElement(): Element | null {
    let active: Element | null = document.activeElement;
    while (active && active.shadowRoot && active.shadowRoot.activeElement) {
      active = active.shadowRoot.activeElement;
    }
    return active;
  }

  function runWithoutMutationFeedback(fn: () => void): void {
    const prev = applying;
    applying = true;
    try {
      fn();
    } finally {
      if (!prev) {
        for (const mo of mutationObservers) {
          mo.takeRecords();
        }
        applying = false;
      }
    }
  }

  // ---------------------------------------------------------------------------
  // Lang / dir management
  // ---------------------------------------------------------------------------

  function saveLangDir(el: Element): void {
    if (langDirSnapshots.has(el)) {
      return;
    }
    langDirSnapshots.set(el, {
      el,
      lang: el.getAttribute('lang'),
      dir: el.getAttribute('dir'),
    });
  }

  function applyDocumentLangDir(): void {
    const root = document.documentElement;
    if (!root || !targetLang) {
      return;
    }
    saveLangDir(root);
    const origDir = langDirSnapshots.get(root)?.dir ?? null;
    root.setAttribute('lang', targetLang);
    if (targetDir === 'rtl' || (origDir && origDir.toLowerCase() === 'rtl')) {
      root.setAttribute('dir', targetDir);
    }
  }

  function applyBlockLangDir(el: Element | null): void {
    if (!el || !targetLang) {
      return;
    }
    const existingDir = el.getAttribute('dir');
    const existingLang = el.getAttribute('lang');
    const needsDir =
      targetDir === 'rtl' ||
      (existingDir !== null && existingDir.toLowerCase() !== targetDir);
    const needsLang = existingLang !== null && existingLang !== targetLang;
    if (!needsDir && !needsLang) {
      return;
    }
    saveLangDir(el);
    if (needsLang || targetDir === 'rtl') {
      el.setAttribute('lang', targetLang);
    }
    if (needsDir) {
      el.setAttribute('dir', targetDir);
    }
  }

  function restoreAllLangDir(): void {
    for (const snap of langDirSnapshots.values()) {
      if (!snap.el.isConnected) {
        continue;
      }
      if (snap.lang === null) {
        snap.el.removeAttribute('lang');
      } else {
        snap.el.setAttribute('lang', snap.lang);
      }
      if (snap.dir === null) {
        snap.el.removeAttribute('dir');
      } else {
        snap.el.setAttribute('dir', snap.dir);
      }
    }
    langDirSnapshots.clear();
  }

  // ---------------------------------------------------------------------------
  // Piece enqueue & batch resolution (8-16 pieces, at most one next() waiting)
  // ---------------------------------------------------------------------------

  function enqueuePiece(record: PieceRecord): boolean {
    if (activeSession === 0 || totalEnqueuedPieces >= MAX_TOTAL_PIECES) {
      return false;
    }
    piecesById.set(record.id, record);
    totalEnqueuedPieces += 1;
    readyQueue.push({id: record.id, text: record.serialized});
    maybeFlushNext();
    return true;
  }

  function clearBatchFlushTimer(): void {
    if (batchFlushTimer !== null) {
      clearTimeout(batchFlushTimer);
      batchFlushTimer = null;
    }
  }

  function flushBatchNow(): void {
    clearBatchFlushTimer();
    if (!pendingNextResolve || activeSession === 0) {
      return;
    }
    if (readyQueue.length === 0) {
      return;
    }
    const batch: BatchPiece[] = [];
    let totalChars = 0;
    while (readyQueue.length > 0 && batch.length < maxBatch) {
      const nextLen = readyQueue[0]!.text.length;
      if (batch.length > 0 && totalChars + nextLen > maxBatchChars) {
        break;
      }
      batch.push(readyQueue.shift()!);
      totalChars += nextLen;
    }
    const resolve = pendingNextResolve;
    const session = pendingNextSession;
    pendingNextResolve = null;
    pendingNextSession = 0;
    nextBatchId += 1;
    resolve({
      session,
      done: false,
      batchId: nextBatchId,
      htmlMode,
      totalPieces: totalEnqueuedPieces,
      pieces: batch,
    });
  }

  function maybeFlushNext(): void {
    if (!pendingNextResolve || activeSession === 0) {
      return;
    }
    if (readyQueue.length >= maxBatch) {
      flushBatchNow();
      return;
    }
    let queuedChars = 0;
    for (const piece of readyQueue) {
      queuedChars += piece.text.length;
      if (queuedChars >= maxBatchChars) {
        flushBatchNow();
        return;
      }
    }
    if (readyQueue.length > 0 && batchFlushTimer === null) {
      batchFlushTimer = setTimeout(() => {
        batchFlushTimer = null;
        flushBatchNow();
      }, BATCH_FLUSH_DELAY_MS) as unknown as number;
    }
  }

  function resolvePendingNextDone(): void {
    clearBatchFlushTimer();
    if (!pendingNextResolve) {
      return;
    }
    const resolve = pendingNextResolve;
    const session = pendingNextSession;
    pendingNextResolve = null;
    pendingNextSession = 0;
    resolve({session, done: true});
  }

  // ---------------------------------------------------------------------------
  // Text splitting (> maxPieceChars) and segment serialization
  // ---------------------------------------------------------------------------

  function splitLongText(text: string, limit: number): string[] {
    if (text.length <= limit) {
      return [text];
    }
    const chunks: string[] = [];
    let start = 0;
    while (start < text.length) {
      if (text.length - start <= limit) {
        chunks.push(text.slice(start));
        break;
      }
      const end = start + limit;
      let splitAt = -1;
      // Prefer sentence boundary in the second half of the window.
      const half = start + Math.floor(limit / 2);
      for (let i = end; i > half; i--) {
        const ch = text[i - 1];
        const next = text[i];
        if ((ch === '.' || ch === '!' || ch === '?' || ch === '。') &&
            (next === ' ' || next === '\n' || next === '\t' || ch === '。')) {
          splitAt = next === ' ' || next === '\n' || next === '\t' ? i + 1 : i;
          break;
        }
      }
      if (splitAt === -1) {
        // Fallback to whitespace boundary.
        for (let i = end; i > half; i--) {
          const ch = text[i - 1];
          if (ch === ' ' || ch === '\n' || ch === '\t') {
            splitAt = i;
            break;
          }
        }
      }
      if (splitAt === -1) {
        splitAt = end;
      }
      chunks.push(text.slice(start, splitAt));
      start = splitAt;
    }
    return chunks;
  }

  function isOpaqueInlineChild(node: Node): boolean {
    if (node.nodeType !== Node.ELEMENT_NODE) {
      return false;
    }
    const el = node as Element;
    if (isBlockOrBreakTag(el.tagName)) {
      return true;
    }
    if (isSkippedSubtreeElement(el)) {
      return true;
    }
    // Only elements in INLINE_TAG_MAP are serialized as indexed inline tags.
    // All other inline elements (e.g. <img>, <mark>, <abbr>, custom elements)
    // stay untouched in place while their translatable text children (if any)
    // are translated independently inside them.
    if (!INLINE_TAG_MAP[el.tagName]) {
      return true;
    }
    // If an inline element contains any skipped, block, or non-indexed
    // descendant, treat it as opaque for the outer segment and translate its
    // translatable children independently without breaking across the barrier.
    return containsSkippedOrBlockDescendant(el);
  }

  function containsSkippedOrBlockDescendant(el: Element): boolean {
    for (let child = el.firstChild; child; child = child.nextSibling) {
      if (child.nodeType === Node.ELEMENT_NODE) {
        const cel = child as Element;
        if (
          isBlockOrBreakTag(cel.tagName) ||
          isSkippedSubtreeElement(cel) ||
          !INLINE_TAG_MAP[cel.tagName]
        ) {
          return true;
        }
        if (containsSkippedOrBlockDescendant(cel)) {
          return true;
        }
      }
    }
    return false;
  }

  function serializeInlineNode(
    node: Node,
    elements: InlineSnapshot[],
    textOriginals: Map<Text, string>,
  ): string {
    if (node.nodeType === Node.TEXT_NODE) {
      const t = node as Text;
      const val = t.nodeValue ?? '';
      textOriginals.set(t, val);
      return htmlMode ? escapeHtmlText(val) : val;
    }
    if (node.nodeType !== Node.ELEMENT_NODE) {
      return '';
    }
    const el = node as Element;
    const mappedTag = INLINE_TAG_MAP[el.tagName];
    if (htmlMode && mappedTag) {
      const idx = elements.length;
      const originalChildren: Node[] = [];
      for (let c = el.firstChild; c; c = c.nextSibling) {
        originalChildren.push(c);
      }
      elements.push({el, tag: mappedTag, originalChildren});
      let inner = '';
      for (const c of originalChildren) {
        inner += serializeInlineNode(c, elements, textOriginals);
      }
      return `<${mappedTag} i="${idx}">${inner}</${mappedTag}>`;
    }
    // Transparent inline element (e.g. <small>, <mark>, <abbr>, <cite>) when
    // not in INLINE_TAG_MAP: serialize children directly.
    let inner = '';
    for (let c = el.firstChild; c; c = c.nextSibling) {
      inner += serializeInlineNode(c, elements, textOriginals);
    }
    return inner;
  }

  function extractSegmentPiece(
    parent: Node,
    nodes: Node[],
    blockEl: Element | null,
    outRecords: PieceRecord[],
  ): void {
    if (nodes.length === 0) {
      return;
    }

    // Fast path: single plain Text node that exceeds maxPieceChars.
    if (nodes.length === 1 && nodes[0]!.nodeType === Node.TEXT_NODE) {
      const textNode = nodes[0] as Text;
      const raw = textNode.nodeValue ?? '';
      if (!hasTranslatableText(raw)) {
        return;
      }
      if (raw.length > maxPieceChars) {
        const chunks = splitLongText(raw, maxPieceChars);
        const group: SplitTextGroup = {
          node: textNode,
          originalValue: raw,
          chunks,
          translated: new Array<string | null>(chunks.length).fill(null),
          appliedAny: false,
        };
        for (let ci = 0; ci < chunks.length; ci++) {
          const chunk = chunks[ci]!;
          if (!hasTranslatableText(chunk)) {
            continue;
          }
          const leadingMatch = /^\s+/.exec(chunk);
          const trailingMatch = /\s+$/.exec(chunk);
          const trimmed = chunk.trim();
          const serialized = htmlMode ? escapeHtmlText(trimmed) : trimmed;
          const record: TextChunkPiece = {
            kind: 'text-chunk',
            id: nextPieceId++,
            group,
            chunkIndex: ci,
            leadingSpace: leadingMatch ? leadingMatch[0] : '',
            trailingSpace: trailingMatch ? trailingMatch[0] : '',
            serialized,
            applied: false,
            blockEl,
          };
          if (enqueuePiece(record)) {
            outRecords.push(record);
          }
        }
        return;
      }
    }

    // Split multi-node segments if serialized length exceeds maxPieceChars.
    const subGroups: Node[][] = [];
    let currentGroup: Node[] = [];
    let currentEstLen = 0;

    for (const node of nodes) {
      const nodeTextLen = (node.textContent ?? '').length + 16;
      if (
        currentGroup.length > 0 &&
        currentEstLen + nodeTextLen > maxPieceChars
      ) {
        subGroups.push(currentGroup);
        currentGroup = [node];
        currentEstLen = nodeTextLen;
      } else {
        currentGroup.push(node);
        currentEstLen += nodeTextLen;
      }
    }
    if (currentGroup.length > 0) {
      subGroups.push(currentGroup);
    }

    for (const groupNodes of subGroups) {
      // Single plain Text node inside a split group that is still > maxPieceChars.
      if (
        groupNodes.length === 1 &&
        groupNodes[0]!.nodeType === Node.TEXT_NODE &&
        (groupNodes[0]!.nodeValue ?? '').length > maxPieceChars
      ) {
        extractSegmentPiece(parent, groupNodes, blockEl, outRecords);
        continue;
      }

      const elements: InlineSnapshot[] = [];
      const textOriginals = new Map<Text, string>();
      let rawSerialized = '';
      for (const n of groupNodes) {
        rawSerialized += serializeInlineNode(n, elements, textOriginals);
      }
      const plain = groupNodes.map(n => n.textContent ?? '').join('');
      if (!hasTranslatableText(plain)) {
        continue;
      }
      const leadingMatch = /^\s+/.exec(rawSerialized);
      const trailingMatch = /\s+$/.exec(rawSerialized);
      const trimmed = rawSerialized.trim();
      if (!trimmed) {
        continue;
      }
      const firstNode = groupNodes[0]!;
      const lastNode = groupNodes[groupNodes.length - 1]!;
      const record: SegmentPiece = {
        kind: 'segment',
        id: nextPieceId++,
        parent,
        originalNodes: groupNodes.slice(),
        elements,
        textOriginals,
        createdNodes: new Set<Node>(),
        beforeAnchor: firstNode.previousSibling,
        afterAnchor: lastNode.nextSibling,
        leadingSpace: leadingMatch ? leadingMatch[0] : '',
        trailingSpace: trailingMatch ? trailingMatch[0] : '',
        serialized: trimmed,
        applied: false,
        blockEl,
      };
      if (enqueuePiece(record)) {
        outRecords.push(record);
      }
    }
  }

  function extractTranslatableAttrs(
    el: Element,
    outRecords: PieceRecord[],
  ): void {
    if (!canTranslateAttrsOn(el)) {
      return;
    }
    for (const attr of TRANSLATABLE_ATTRS) {
      const val = el.getAttribute(attr);
      if (!val || !hasTranslatableText(val)) {
        continue;
      }
      const trimmed = val.trim();
      if (!trimmed || trimmed.length > maxPieceChars) {
        continue;
      }
      const record: AttrPiece = {
        kind: 'attr',
        id: nextPieceId++,
        el,
        attr,
        originalValue: val,
        appliedValue: null,
        serialized: htmlMode ? escapeHtmlText(trimmed) : trimmed,
        applied: false,
      };
      if (enqueuePiece(record)) {
        outRecords.push(record);
      }
    }
  }

  function extractInlineDescendantAttrs(
    el: Element,
    outRecords: PieceRecord[],
  ): void {
    for (let child = el.firstChild; child; child = child.nextSibling) {
      if (child.nodeType !== Node.ELEMENT_NODE) {
        continue;
      }
      const cel = child as Element;
      if (isBlockOrBreakTag(cel.tagName) && cel.tagName !== 'BR') {
        continue;
      }
      if (isSkippedSubtreeElement(cel)) {
        if (
          (cel.tagName === 'INPUT' || cel.tagName === 'TEXTAREA') &&
          !isSensitiveInput(cel)
        ) {
          extractTranslatableAttrs(cel, outRecords);
        }
        continue;
      }
      extractTranslatableAttrs(cel, outRecords);
      extractInlineDescendantAttrs(cel, outRecords);
    }
  }

  function extractBlockElement(el: Element): void {
    if (!el.isConnected || extractedElements.has(el)) {
      return;
    }
    if (isAncestorSkipped(el)) {
      // Even if el itself is <input type="text"> or <textarea>, allow its
      // translatable attributes (never password/hidden or value).
      if (
        (el.tagName === 'INPUT' || el.tagName === 'TEXTAREA') &&
        canTranslateAttrsOn(el)
      ) {
        extractedElements.add(el);
        const attrRecords: PieceRecord[] = [];
        extractTranslatableAttrs(el, attrRecords);
        if (attrRecords.length > 0) {
          blockPieces.set(el, attrRecords);
        }
      }
      return;
    }

    extractedElements.add(el);
    const records: PieceRecord[] = [];

    // Attributes on the block element itself (e.g. title, alt, aria-label).
    extractTranslatableAttrs(el, records);

    // Split children into contiguous inline runs around opaque barriers
    // (such as <code>, [translate="no"], <img>, <br>, or nested block tags).
    let run: Node[] = [];
    const flushRun = () => {
      if (run.length > 0) {
        extractSegmentPiece(el, run, el, records);
        run = [];
      }
    };

    for (let child = el.firstChild; child; child = child.nextSibling) {
      if (child.nodeType === Node.TEXT_NODE) {
        run.push(child);
      } else if (child.nodeType === Node.ELEMENT_NODE) {
        const cel = child as Element;
        if (isOpaqueInlineChild(cel)) {
          flushRun();
          if (cel.tagName === 'IMG') {
            extractTranslatableAttrs(cel, records);
          } else if (
            !isBlockOrBreakTag(cel.tagName) &&
            !isSkippedSubtreeElement(cel)
          ) {
            // An inline element that is not in INLINE_TAG_MAP or contained a
            // skipped child (e.g. <mark>text</mark> or <b>Hi <code>x</code></b>):
            // translate its own children in place without replacing the element.
            extractTranslatableAttrs(cel, records);
            extractInlineSubSegments(cel, el, records);
          }
        } else {
          run.push(cel);
        }
      }
    }
    flushRun();

    // Also extract title/alt/aria-label/placeholder on inline descendants.
    extractInlineDescendantAttrs(el, records);

    if (records.length > 0) {
      blockPieces.set(el, records);
    }
  }

  function extractInlineSubSegments(
    container: Element,
    blockEl: Element,
    records: PieceRecord[],
  ): void {
    let run: Node[] = [];
    const flushRun = () => {
      if (run.length > 0) {
        extractSegmentPiece(container, run, blockEl, records);
        run = [];
      }
    };
    for (let child = container.firstChild; child; child = child.nextSibling) {
      if (child.nodeType === Node.TEXT_NODE) {
        run.push(child);
      } else if (child.nodeType === Node.ELEMENT_NODE) {
        const cel = child as Element;
        if (isOpaqueInlineChild(cel)) {
          flushRun();
          if (
            !isBlockOrBreakTag(cel.tagName) &&
            !isSkippedSubtreeElement(cel)
          ) {
            extractInlineSubSegments(cel, blockEl, records);
          }
        } else {
          run.push(cel);
        }
      }
    }
    flushRun();
  }

  // ---------------------------------------------------------------------------
  // Strict HTML parser for translator output (NO innerHTML, NO DOMParser)
  // ---------------------------------------------------------------------------

  function parseTranslatedHtml(
    input: string,
    expectedTags: readonly string[],
  ): ParsedNode[] {
    const rootChildren: ParsedNode[] = [];
    const stack: Array<{tag: string; index: number; children: ParsedNode[]}> =
      [];

    const pushText = (raw: string) => {
      if (!raw) return;
      const decoded = decodeHtmlEntities(raw);
      const target =
        stack.length > 0 ? stack[stack.length - 1]!.children : rootChildren;
      const prev = target.length > 0 ? target[target.length - 1] : undefined;
      if (prev && prev.kind === 'text') {
        prev.text += decoded;
      } else {
        target.push({kind: 'text', text: decoded});
      }
    };

    let pos = 0;
    const len = input.length;

    while (pos < len) {
      const lt = input.indexOf('<', pos);
      if (lt === -1) {
        pushText(input.slice(pos));
        break;
      }
      if (lt > pos) {
        pushText(input.slice(pos, lt));
      }
      const gt = input.indexOf('>', lt + 1);
      if (gt === -1) {
        pushText(input.slice(lt));
        break;
      }
      const rawTag = input.slice(lt + 1, gt).trim();
      const fullToken = input.slice(lt, gt + 1);

      // Closing tag: </tag>
      const closeMatch = /^\/\s*([a-zA-Z]+)\s*$/.exec(rawTag);
      if (closeMatch) {
        const closeName = closeMatch[1]!.toLowerCase();
        if (!ALLOWED_RETURN_TAGS.has(closeName)) {
          // Unknown closing tag becomes literal text.
          pushText(fullToken);
        } else {
          // Find matching open frame on stack.
          let matchIdx = -1;
          for (let s = stack.length - 1; s >= 0; s--) {
            if (stack[s]!.tag === closeName) {
              matchIdx = s;
              break;
            }
          }
          if (matchIdx !== -1) {
            while (stack.length > matchIdx) {
              const frame = stack.pop()!;
              const parentChildren =
                stack.length > 0
                  ? stack[stack.length - 1]!.children
                  : rootChildren;
              parentChildren.push({
                kind: 'el',
                tag: frame.tag,
                index: frame.index,
                children: frame.children,
              });
            }
          }
          // Stray closing tag for an allowed tag is dropped cleanly.
        }
        pos = gt + 1;
        continue;
      }

      // Opening tag: strictly <tag i="N"> (or self-closing <tag i="N"/>)
      const openMatch =
        /^([a-zA-Z]+)\s+i\s*=\s*(?:"(\d+)"|'(\d+)'|(\d+))\s*(\/?)$/.exec(
          rawTag,
        );
      if (openMatch) {
        const openName = openMatch[1]!.toLowerCase();
        const idxStr = openMatch[2] ?? openMatch[3] ?? openMatch[4] ?? '';
        const idx = Number(idxStr);
        const selfClosing = openMatch[5] === '/';
        if (
          ALLOWED_RETURN_TAGS.has(openName) &&
          Number.isInteger(idx) &&
          idx >= 0 &&
          idx < expectedTags.length &&
          expectedTags[idx] === openName
        ) {
          if (selfClosing) {
            const target =
              stack.length > 0
                ? stack[stack.length - 1]!.children
                : rootChildren;
            target.push({kind: 'el', tag: openName, index: idx, children: []});
          } else {
            stack.push({tag: openName, index: idx, children: []});
          }
          pos = gt + 1;
          continue;
        }
      }

      // Any unknown tag, unexpected attribute, or out-of-range index becomes
      // literal text.
      pushText(fullToken);
      pos = gt + 1;
    }

    // Close any unclosed open frames.
    while (stack.length > 0) {
      const frame = stack.pop()!;
      const parentChildren =
        stack.length > 0 ? stack[stack.length - 1]!.children : rootChildren;
      parentChildren.push({
        kind: 'el',
        tag: frame.tag,
        index: frame.index,
        children: frame.children,
      });
    }

    return rootChildren;
  }

  // ---------------------------------------------------------------------------
  // Reconciling duplicate, empty, and missing inline elements (especially <a>)
  // ---------------------------------------------------------------------------

  function collectPlainText(nodes: readonly ParsedNode[]): string {
    let out = '';
    for (const n of nodes) {
      if (n.kind === 'text') {
        out += n.text;
      } else {
        out += collectPlainText(n.children);
      }
    }
    return out;
  }

  function scoreOccurrence(node: Extract<ParsedNode, {kind: 'el'}>): number {
    const trimmed = collectPlainText(node.children).trim();
    if (trimmed.length === 0) {
      return 0;
    }
    if (!HAS_WORD_CHAR_RE.test(trimmed)) {
      return 1;
    }
    return 10 + trimmed.length;
  }

  function deduplicateTree(
    nodes: ParsedNode[],
    winnerByIndex: Map<number, Extract<ParsedNode, {kind: 'el'}>>,
  ): ParsedNode[] {
    const out: ParsedNode[] = [];
    for (const node of nodes) {
      if (node.kind === 'text') {
        out.push(node);
        continue;
      }
      const cleanedChildren = deduplicateTree(node.children, winnerByIndex);
      if (winnerByIndex.get(node.index) === node) {
        out.push({
          kind: 'el',
          tag: node.tag,
          index: node.index,
          children: cleanedChildren,
        });
      } else {
        // Unwrap duplicate occurrence so its text stays in place as plain text.
        for (const child of cleanedChildren) {
          out.push(child);
        }
      }
    }
    return out;
  }

  function isLinkElement(snap: InlineSnapshot): boolean {
    return snap.tag === 'a' || snap.el.tagName === 'A';
  }

  function originalTextOfSnapshot(
    snap: InlineSnapshot,
    textOriginals: Map<Text, string>,
  ): string {
    const collect = (nodes: readonly Node[]): string => {
      let s = '';
      for (const n of nodes) {
        if (n.nodeType === Node.TEXT_NODE) {
          s += textOriginals.get(n as Text) ?? n.nodeValue ?? '';
        } else if (n.nodeType === Node.ELEMENT_NODE) {
          s += n.textContent ?? '';
        }
      }
      return s;
    };
    return collect(snap.originalChildren);
  }

  function reconcileParsedTree(
    nodes: ParsedNode[],
    elements: readonly InlineSnapshot[],
    textOriginals: Map<Text, string>,
  ): ParsedNode[] {
    // 1. Collect all occurrences of each element index and pick the best one.
    const winnerByIndex = new Map<number, Extract<ParsedNode, {kind: 'el'}>>();
    const scoreByIndex = new Map<number, number>();

    const walk = (list: readonly ParsedNode[]) => {
      for (const n of list) {
        if (n.kind === 'el') {
          const sc = scoreOccurrence(n);
          const prev = scoreByIndex.get(n.index);
          if (prev === undefined || sc > prev) {
            scoreByIndex.set(n.index, sc);
            winnerByIndex.set(n.index, n);
          }
          walk(n.children);
        }
      }
    };
    walk(nodes);

    // 2. Unwrap duplicates so each original element is kept at most once.
    let result = deduplicateTree(nodes, winnerByIndex);

    // 3. Ensure every link that came back empty gets its original text back so
    //    it remains visible and clickable in place; drop empty non-link tags.
    const fixEmpty = (list: ParsedNode[]): ParsedNode[] => {
      const out: ParsedNode[] = [];
      for (const n of list) {
        if (n.kind === 'text') {
          out.push(n);
          continue;
        }
        const fixedChildren = fixEmpty(n.children);
        const snap = elements[n.index]!;
        const text = collectPlainText(fixedChildren).trim();
        if (text.length === 0) {
          if (isLinkElement(snap)) {
            const fallbackText = originalTextOfSnapshot(
              snap,
              textOriginals,
            ).trim();
            out.push({
              kind: 'el',
              tag: n.tag,
              index: n.index,
              children: fallbackText
                ? [{kind: 'text', text: fallbackText}]
                : [],
            });
          }
          // Non-link empty tags from alignment drift are dropped.
        } else {
          out.push({
            kind: 'el',
            tag: n.tag,
            index: n.index,
            children: fixedChildren,
          });
        }
      }
      return out;
    };
    result = fixEmpty(result);

    // 4. Never lose a link that the translator omitted completely (0 occurrences):
    //    insert the original link once at the best proportional position.
    const presentIndices = new Set<number>();
    const markPresent = (list: readonly ParsedNode[]) => {
      for (const n of list) {
        if (n.kind === 'el') {
          presentIndices.add(n.index);
          markPresent(n.children);
        }
      }
    };
    markPresent(result);

    for (let idx = 0; idx < elements.length; idx++) {
      const snap = elements[idx]!;
      if (!isLinkElement(snap) || presentIndices.has(idx)) {
        continue;
      }
      const fallbackText = originalTextOfSnapshot(snap, textOriginals).trim();
      const linkNode: Extract<ParsedNode, {kind: 'el'}> = {
        kind: 'el',
        tag: snap.tag,
        index: idx,
        children: fallbackText ? [{kind: 'text', text: fallbackText}] : [],
      };
      // Insert proportionally based on index position among elements.
      const ratio = elements.length > 1 ? idx / (elements.length - 1) : 1;
      const insertPos = Math.min(
        result.length,
        Math.max(0, Math.round(ratio * result.length)),
      );
      const needsSpaceBefore =
        insertPos > 0 &&
        !/\s$/.test(collectPlainText(result.slice(0, insertPos)));
      const needsSpaceAfter =
        insertPos < result.length &&
        !/^\s/.test(collectPlainText(result.slice(insertPos)));
      const insertion: ParsedNode[] = [];
      if (needsSpaceBefore) {
        insertion.push({kind: 'text', text: ' '});
      }
      insertion.push(linkNode);
      if (needsSpaceAfter) {
        insertion.push({kind: 'text', text: ' '});
      }
      result.splice(insertPos, 0, ...insertion);
      presentIndices.add(idx);
    }

    return result;
  }

  // ---------------------------------------------------------------------------
  // DOM put-back without innerHTML/DOMParser, keeping existing elements & focus
  // ---------------------------------------------------------------------------

  function findSegmentRange(piece: SegmentPiece): {
    insertBeforeNode: Node | null;
    managedNodes: Set<Node>;
  } {
    const managed = new Set<Node>(piece.originalNodes);
    for (const c of piece.createdNodes) {
      managed.add(c);
    }
    for (const snap of piece.elements) {
      managed.add(snap.el);
    }
    // Prefer the recorded afterAnchor if still attached to piece.parent.
    if (piece.afterAnchor && piece.afterAnchor.parentNode === piece.parent) {
      return {insertBeforeNode: piece.afterAnchor, managedNodes: managed};
    }
    // Otherwise locate the next sibling after the last currently attached
    // managed node of this segment.
    let lastManaged: Node | null = null;
    for (let c = piece.parent.firstChild; c; c = c.nextSibling) {
      if (managed.has(c)) {
        lastManaged = c;
      }
    }
    if (lastManaged) {
      return {insertBeforeNode: lastManaged.nextSibling, managedNodes: managed};
    }
    // Fallback to after beforeAnchor if still attached.
    if (piece.beforeAnchor && piece.beforeAnchor.parentNode === piece.parent) {
      return {
        insertBeforeNode: piece.beforeAnchor.nextSibling,
        managedNodes: managed,
      };
    }
    return {insertBeforeNode: null, managedNodes: managed};
  }

  function buildElementContentsInPlace(
    container: Node,
    parsedChildren: readonly ParsedNode[],
    piece: SegmentPiece,
    anchor: Node | null,
    managedAtThisLevel: Set<Node> | null,
  ): void {
    // Build desired node sequence using EXISTING elements by index and reusing
    // existing Text nodes where possible.
    const desired: Node[] = [];
    const usedNodes = new Set<Node>();

    // Collect existing text nodes directly under this container that we own.
    const reusableTextNodes: Text[] = [];
    for (let c = container.firstChild; c; c = c.nextSibling) {
      if (
        c.nodeType === Node.TEXT_NODE &&
        (!managedAtThisLevel || managedAtThisLevel.has(c))
      ) {
        reusableTextNodes.push(c as Text);
      }
    }
    let nextReusableText = 0;

    for (const node of parsedChildren) {
      if (node.kind === 'text') {
        if (nextReusableText < reusableTextNodes.length) {
          const tn = reusableTextNodes[nextReusableText++]!;
          if (tn.nodeValue !== node.text) {
            tn.nodeValue = node.text;
          }
          desired.push(tn);
          usedNodes.add(tn);
        } else {
          const tn = document.createTextNode(node.text);
          piece.createdNodes.add(tn);
          desired.push(tn);
          usedNodes.add(tn);
        }
      } else {
        const snap = piece.elements[node.index]!;
        const el = snap.el;
        // Recursively update el's children in place without detaching el.
        buildElementContentsInPlace(el, node.children, piece, null, null);
        desired.push(el);
        usedNodes.add(el);
      }
    }

    // Remove unused managed nodes at this level (never touch unrelated nodes
    // that the page inserted outside our segment).
    const toRemove: Node[] = [];
    for (let c = container.firstChild; c; c = c.nextSibling) {
      if (usedNodes.has(c)) {
        continue;
      }
      if (!managedAtThisLevel || managedAtThisLevel.has(c)) {
        toRemove.push(c);
      }
    }
    for (const rem of toRemove) {
      if (rem.parentNode === container) {
        container.removeChild(rem);
      }
    }

    // Reconcile order relative to `anchor` with minimal DOM moves so existing
    // focused elements stay attached whenever their relative order is unchanged.
    let ref: Node | null = anchor;
    for (let i = desired.length - 1; i >= 0; i--) {
      const target = desired[i]!;
      const alreadyInPlace =
        target.parentNode === container && target.nextSibling === ref;
      if (!alreadyInPlace) {
        container.insertBefore(target, ref);
      }
      ref = target;
    }
  }

  function applyPiece(piece: PieceRecord, translatedText: string): boolean {
    if (piece.kind === 'title') {
      const cleaned = htmlMode
        ? decodeHtmlEntities(translatedText)
        : translatedText;
      if (docTitleOriginal === null) {
        docTitleOriginal = piece.originalValue;
      }
      docTitleApplied = cleaned;
      piece.appliedValue = cleaned;
      piece.applied = true;
      document.title = cleaned;
      appliedOrder.push(piece);
      return true;
    }

    if (piece.kind === 'attr') {
      if (!piece.el.isConnected) {
        return false;
      }
      const cleaned = htmlMode
        ? decodeHtmlEntities(translatedText)
        : translatedText;
      piece.appliedValue = cleaned;
      piece.applied = true;
      piece.el.setAttribute(piece.attr, cleaned);
      appliedOrder.push(piece);
      return true;
    }

    if (piece.kind === 'text-chunk') {
      if (!piece.group.node.isConnected) {
        return false;
      }
      const cleaned = htmlMode
        ? decodeHtmlEntities(translatedText)
        : translatedText;
      piece.group.translated[piece.chunkIndex] =
        piece.leadingSpace + cleaned + piece.trailingSpace;
      piece.group.appliedAny = true;
      piece.applied = true;
      let merged = '';
      for (let i = 0; i < piece.group.chunks.length; i++) {
        merged += piece.group.translated[i] ?? piece.group.chunks[i]!;
      }
      piece.group.node.nodeValue = merged;
      applyBlockLangDir(piece.blockEl);
      appliedOrder.push(piece);
      return true;
    }

    // SegmentPiece
    if (!piece.parent.isConnected) {
      return false;
    }

    const activeBefore = getDeepActiveElement();
    const focusInside =
      activeBefore !== null &&
      (piece.parent === activeBefore || piece.parent.contains(activeBefore));

    const expectedTags = piece.elements.map(e => e.tag);
    let parsed: ParsedNode[];
    if (htmlMode && expectedTags.length > 0) {
      parsed = parseTranslatedHtml(translatedText, expectedTags);
      parsed = reconcileParsedTree(parsed, piece.elements, piece.textOriginals);
    } else {
      const plain = htmlMode
        ? decodeHtmlEntities(translatedText)
        : translatedText;
      parsed = plain ? [{kind: 'text', text: plain}] : [];
      if (expectedTags.length > 0) {
        parsed = reconcileParsedTree(
          parsed,
          piece.elements,
          piece.textOriginals,
        );
      }
    }

    if (piece.leadingSpace) {
      parsed.unshift({kind: 'text', text: piece.leadingSpace});
    }
    if (piece.trailingSpace) {
      parsed.push({kind: 'text', text: piece.trailingSpace});
    }

    const {insertBeforeNode, managedNodes} = findSegmentRange(piece);
    buildElementContentsInPlace(
      piece.parent,
      parsed,
      piece,
      insertBeforeNode,
      managedNodes,
    );

    if (focusInside && activeBefore && activeBefore.isConnected) {
      const activeAfter = getDeepActiveElement();
      if (activeAfter !== activeBefore && activeBefore instanceof HTMLElement) {
        activeBefore.focus({preventScroll: true});
      }
    }

    applyBlockLangDir(piece.blockEl);
    piece.applied = true;
    appliedOrder.push(piece);
    return true;
  }

  // ---------------------------------------------------------------------------
  // Exact revert (restores exact original DOM while preserving page mutations)
  // ---------------------------------------------------------------------------

  function revertSegmentPiece(piece: SegmentPiece): void {
    if (!piece.applied || !piece.parent.isConnected) {
      return;
    }

    // Restore original text node values first.
    for (const [textNode, origVal] of piece.textOriginals) {
      if (textNode.nodeValue !== origVal) {
        textNode.nodeValue = origVal;
      }
    }

    // Restore every inline element's original child nodes in exact order,
    // without disturbing unrelated nodes the page added outside our created set.
    const restoreElChildren = (snap: InlineSnapshot) => {
      const el = snap.el;
      for (const created of piece.createdNodes) {
        if (created.parentNode === el) {
          el.removeChild(created);
        }
      }
      // Remove any child of el that belongs to our managed set and isn't in
      // snap.originalChildren (e.g. a moved nested element).
      const origSet = new Set<Node>(snap.originalChildren);
      const toRemove: Node[] = [];
      for (let c = el.firstChild; c; c = c.nextSibling) {
        if (
          !origSet.has(c) &&
          (piece.createdNodes.has(c) || piece.textOriginals.has(c as Text))
        ) {
          toRemove.push(c);
        }
      }
      for (const rem of toRemove) {
        if (rem.parentNode === el) {
          el.removeChild(rem);
        }
      }
      let ref: Node | null = null;
      // Preserve any unrelated trailing nodes the page added to el.
      for (let c = el.firstChild; c; c = c.nextSibling) {
        if (!origSet.has(c)) {
          ref = c;
          break;
        }
      }
      for (let i = snap.originalChildren.length - 1; i >= 0; i--) {
        const origChild = snap.originalChildren[i]!;
        if (origChild.parentNode !== el || origChild.nextSibling !== ref) {
          el.insertBefore(origChild, ref);
        }
        ref = origChild;
      }
    };

    // Restore deeper inline elements first, then outer ones.
    for (let i = piece.elements.length - 1; i >= 0; i--) {
      restoreElChildren(piece.elements[i]!);
    }

    // Determine anchor in piece.parent before removing synthetic nodes.
    const {insertBeforeNode} = findSegmentRange(piece);

    // Remove synthetic text nodes we created under piece.parent.
    for (const created of piece.createdNodes) {
      if (created.parentNode === piece.parent) {
        piece.parent.removeChild(created);
      }
    }
    piece.createdNodes.clear();

    // Remove any element of this segment that ended up directly under parent
    // even though it wasn't originally a direct child of parent.
    const origDirectSet = new Set<Node>(piece.originalNodes);
    for (const snap of piece.elements) {
      if (!origDirectSet.has(snap.el) && snap.el.parentNode === piece.parent) {
        piece.parent.removeChild(snap.el);
      }
    }

    // Re-insert the exact original nodes of this segment at the anchor.
    let ref: Node | null =
      insertBeforeNode && insertBeforeNode.parentNode === piece.parent
        ? insertBeforeNode
        : null;
    for (let i = piece.originalNodes.length - 1; i >= 0; i--) {
      const origNode = piece.originalNodes[i]!;
      if (origNode.parentNode !== piece.parent || origNode.nextSibling !== ref) {
        piece.parent.insertBefore(origNode, ref);
      }
      ref = origNode;
    }

    piece.applied = false;
  }

  function revertAll(): void {
    const activeBefore = getDeepActiveElement();

    runWithoutMutationFeedback(() => {
      // Revert in reverse order of application so overlapping/adjacent segments
      // return to their exact original positions.
      const revertedGroups = new Set<SplitTextGroup>();
      for (let i = appliedOrder.length - 1; i >= 0; i--) {
        const piece = appliedOrder[i]!;
        if (!piece.applied) {
          continue;
        }
        if (piece.kind === 'title') {
          if (
            docTitleOriginal !== null &&
            document.title === docTitleApplied
          ) {
            document.title = docTitleOriginal;
          }
          piece.applied = false;
        } else if (piece.kind === 'attr') {
          if (
            piece.el.isConnected &&
            piece.el.getAttribute(piece.attr) === piece.appliedValue
          ) {
            piece.el.setAttribute(piece.attr, piece.originalValue);
          }
          piece.applied = false;
        } else if (piece.kind === 'text-chunk') {
          if (
            !revertedGroups.has(piece.group) &&
            piece.group.node.isConnected
          ) {
            piece.group.node.nodeValue = piece.group.originalValue;
            piece.group.appliedAny = false;
            revertedGroups.add(piece.group);
          }
          piece.applied = false;
        } else {
          revertSegmentPiece(piece);
        }
      }

      if (docTitleOriginal !== null && document.title === docTitleApplied) {
        document.title = docTitleOriginal;
      }

      restoreAllLangDir();
    });

    if (
      activeBefore &&
      activeBefore.isConnected &&
      activeBefore instanceof HTMLElement &&
      getDeepActiveElement() !== activeBefore
    ) {
      activeBefore.focus({preventScroll: true});
    }

    appliedOrder.length = 0;
    piecesById.clear();
    blockPieces = new WeakMap<Element, PieceRecord[]>();
    observedElements = new WeakSet<Element>();
    extractedElements = new WeakSet<Element>();
    visibleElements = new WeakSet<Element>();
    docTitleOriginal = null;
    docTitleApplied = null;
    docTitleEnqueued = false;
    totalEnqueuedPieces = 0;
  }

  // ---------------------------------------------------------------------------
  // Time-sliced DOM scanning, IntersectionObserver & MutationObserver
  // ---------------------------------------------------------------------------

  function observeElement(el: Element): void {
    if (observedElements.has(el) || !intersectionObserver) {
      return;
    }
    observedElements.add(el);
    intersectionObserver.observe(el);
  }

  function attachMutationObserver(root: Node): void {
    if (root.nodeType === Node.DOCUMENT_FRAGMENT_NODE) {
      const sr = root as ShadowRoot;
      if (observedShadowRoots.has(sr)) {
        return;
      }
      observedShadowRoots.add(sr);
    }
    const mo = new MutationObserver(records => {
      if (applying || activeSession === 0) {
        return;
      }
      for (const rec of records) {
        if (rec.type === 'childList') {
          if (rec.target.nodeType === Node.ELEMENT_NODE) {
            const targetEl = rec.target as Element;
            if (targetEl.tagName === 'TITLE') {
              handleTitleMutation();
              continue;
            }
          }
          for (const added of rec.addedNodes) {
            dirtyNodes.add(added);
          }
          if (rec.addedNodes.length > 0 || rec.removedNodes.length > 0) {
            dirtyNodes.add(rec.target);
          }
        } else if (rec.type === 'characterData') {
          dirtyNodes.add(rec.target);
        } else if (
          rec.type === 'attributes' &&
          rec.target.nodeType === Node.ELEMENT_NODE &&
          rec.attributeName
        ) {
          const attr = rec.attributeName as TranslatableAttr;
          if (TRANSLATABLE_ATTRS.includes(attr)) {
            const el = rec.target as Element;
            let set = dirtyAttrs.get(el);
            if (!set) {
              set = new Set<TranslatableAttr>();
              dirtyAttrs.set(el, set);
            }
            set.add(attr);
          }
        }
      }
      scheduleMutationFlush();
    });

    mo.observe(root, {
      childList: true,
      characterData: true,
      subtree: true,
      attributes: true,
      attributeFilter: ['title', 'alt', 'placeholder', 'aria-label'],
    });
    mutationObservers.push(mo);
  }

  function handleTitleMutation(): void {
    const current = document.title;
    if (
      !current ||
      current === docTitleApplied ||
      !hasTranslatableText(current)
    ) {
      return;
    }
    docTitleOriginal = current;
    const trimmed = current.trim();
    if (!trimmed || trimmed.length > maxPieceChars) {
      return;
    }
    const record: TitlePiece = {
      kind: 'title',
      id: nextPieceId++,
      originalValue: current,
      appliedValue: null,
      serialized: htmlMode ? escapeHtmlText(trimmed) : trimmed,
      applied: false,
    };
    enqueuePiece(record);
  }

  function scheduleMutationFlush(): void {
    if (mutationTimer !== null || activeSession === 0) {
      return;
    }
    mutationTimer = setTimeout(() => {
      mutationTimer = null;
      flushMutations();
    }, MUTATION_DEBOUNCE_MS) as unknown as number;
  }

  function findEnclosingBlock(node: Node): Element | null {
    let cur: Node | null =
      node.nodeType === Node.ELEMENT_NODE ? node : node.parentNode;
    while (cur && cur.nodeType === Node.ELEMENT_NODE) {
      const el = cur as Element;
      if (BLOCK_TAGS.has(el.tagName) || observedElements.has(el)) {
        return el;
      }
      if (CONTAINER_BREAK_TAGS.has(el.tagName)) {
        return el;
      }
      cur = cur.parentNode;
    }
    return null;
  }

  function flushMutations(): void {
    if (activeSession === 0) {
      dirtyNodes.clear();
      dirtyAttrs.clear();
      return;
    }

    const nodesToProcess = Array.from(dirtyNodes);
    dirtyNodes.clear();
    const attrsToProcess = Array.from(dirtyAttrs.entries());
    dirtyAttrs.clear();

    const blocksToReextract = new Set<Element>();

    for (const node of nodesToProcess) {
      if (!node.isConnected) {
        continue;
      }
      if (node.nodeType === Node.TEXT_NODE) {
        const parentEl = node.parentElement;
        if (parentEl && parentEl.tagName === 'TITLE') {
          handleTitleMutation();
          continue;
        }
        const block = findEnclosingBlock(node);
        if (block && !isAncestorSkipped(block)) {
          blocksToReextract.add(block);
        }
        continue;
      }
      if (node.nodeType === Node.ELEMENT_NODE) {
        const el = node as Element;
        if (el.tagName === 'TITLE') {
          handleTitleMutation();
          continue;
        }
        if (observedElements.has(el) && extractedElements.has(el)) {
          // Existing block mutated by the page: re-extract if its direct
          // text/inline content changed.
          blocksToReextract.add(el);
        }
        if (!isSkippedSubtreeElement(el) || canTranslateAttrsOn(el)) {
          scanStack.push({node: el, walkSiblings: false});
        }
      } else if (node.nodeType === Node.DOCUMENT_FRAGMENT_NODE) {
        scanStack.push({node, walkSiblings: false});
      }
    }

    for (const block of blocksToReextract) {
      if (!block.isConnected || isAncestorSkipped(block)) {
        continue;
      }
      // Mark old pieces for this block inactive for revert so revert restores
      // the latest page-supplied text rather than stale text.
      const prev = blockPieces.get(block);
      if (prev) {
        for (const p of prev) {
          p.applied = false;
        }
        blockPieces.delete(block);
      }
      extractedElements.delete(block);
      if (visibleElements.has(block)) {
        visibleWorkQueue.push(block);
        scheduleVisibleWork();
      } else {
        observeElement(block);
      }
    }

    for (const [el, attrSet] of attrsToProcess) {
      if (!el.isConnected || !canTranslateAttrsOn(el)) {
        continue;
      }
      for (const attr of attrSet) {
        const val = el.getAttribute(attr);
        if (!val || !hasTranslatableText(val)) {
          continue;
        }
        // Skip if this matches an already-applied translation.
        const existing = blockPieces.get(el);
        let matchesApplied = false;
        if (existing) {
          for (const p of existing) {
            if (p.kind === 'attr' && p.attr === attr && p.appliedValue === val) {
              matchesApplied = true;
              break;
            }
          }
        }
        if (matchesApplied) {
          continue;
        }
        if (visibleElements.has(el)) {
          const trimmed = val.trim();
          if (trimmed && trimmed.length <= maxPieceChars) {
            const record: AttrPiece = {
              kind: 'attr',
              id: nextPieceId++,
              el,
              attr,
              originalValue: val,
              appliedValue: null,
              serialized: htmlMode ? escapeHtmlText(trimmed) : trimmed,
              applied: false,
            };
            if (enqueuePiece(record)) {
              const list = blockPieces.get(el) ?? [];
              list.push(record);
              blockPieces.set(el, list);
            }
          }
        } else {
          extractedElements.delete(el);
          observeElement(el);
        }
      }
    }

    if (scanStack.length > 0) {
      scheduleScanSlice();
    }
  }

  function scheduleScanSlice(): void {
    if (scanScheduled || activeSession === 0) {
      return;
    }
    scanScheduled = true;
    if (typeof MessageChannel !== 'undefined') {
      if (!scanChannel) {
        scanChannel = new MessageChannel();
        scanChannel.port1.onmessage = () => {
          scanScheduled = false;
          runScanSlice();
        };
      }
      scanChannel.port2.postMessage(null);
      return;
    }
    scanTimer = setTimeout(() => {
      scanScheduled = false;
      scanTimer = null;
      runScanSlice();
    }, 0) as unknown as number;
  }

  function findDirectInlineHost(textNode: Node): Element | null {
    let cur: Node | null = textNode.parentNode;
    while (cur && cur.nodeType === Node.ELEMENT_NODE) {
      const el = cur as Element;
      if (isSkippedSubtreeElement(el)) {
        return null;
      }
      if (isBlockOrBreakTag(el.tagName)) {
        return el;
      }
      const parent = el.parentNode;
      if (!parent || parent.nodeType !== Node.ELEMENT_NODE) {
        return el;
      }
      cur = parent;
    }
    return null;
  }

  function runScanSlice(): void {
    if (activeSession === 0 || scanStack.length === 0) {
      return;
    }
    const start = performance.now();
    let visited = 0;
    let observedThisSlice = 0;

    while (scanStack.length > 0) {
      if (
        observedThisSlice >= MAX_OBSERVES_PER_SLICE ||
        ((visited & 31) === 0 &&
          visited > 0 &&
          performance.now() - start >= SLICE_BUDGET_MS)
      ) {
        scheduleScanSlice();
        return;
      }
      visited++;

      const item = scanStack.pop()!;
      const node = item.node;

      // Push next sibling FIRST so DFS stays strictly top-to-bottom in O(1).
      if (item.walkSiblings && node.nextSibling) {
        scanStack.push({node: node.nextSibling, walkSiblings: true});
      }

      if (node.nodeType === Node.DOCUMENT_FRAGMENT_NODE) {
        const sr = node as ShadowRoot;
        attachMutationObserver(sr);
        if (sr.firstChild) {
          scanStack.push({node: sr.firstChild, walkSiblings: true});
        }
        continue;
      }

      if (node.nodeType === Node.TEXT_NODE) {
        const val = node.nodeValue ?? '';
        if (val && hasTranslatableText(val)) {
          const host = findDirectInlineHost(node);
          if (host && host.isConnected && !observedElements.has(host)) {
            observeElement(host);
            observedThisSlice++;
          }
        }
        continue;
      }

      if (node.nodeType !== Node.ELEMENT_NODE) {
        continue;
      }
      const el = node as Element;
      if (!el.isConnected) {
        continue;
      }

      // Open shadow roots: walk and observe their internals.
      if (el.shadowRoot && !isElementNoTranslate(el)) {
        scanStack.push({node: el.shadowRoot, walkSiblings: false});
      }

      if (isSkippedSubtreeElement(el)) {
        // Non-password, non-hidden <input> and <textarea> may still have
        // translatable placeholder / aria-label / title attributes.
        if (
          (el.tagName === 'INPUT' || el.tagName === 'TEXTAREA') &&
          hasAnyTranslatableAttr(el) &&
          !observedElements.has(el)
        ) {
          observeElement(el);
          observedThisSlice++;
        }
        continue;
      }

      if (el.tagName === 'IMG') {
        if (hasAnyTranslatableAttr(el) && !observedElements.has(el)) {
          observeElement(el);
          observedThisSlice++;
        }
        continue;
      }

      // Fast path for leaf block roots (no nested block children): O(1) when
      // there are no element children, avoiding walking into simple <p> nodes.
      if (
        BLOCK_TAGS.has(el.tagName) &&
        (!el.firstElementChild || !containsBlockDescendant(el))
      ) {
        if (
          !observedElements.has(el) &&
          (hasDirectTranslatableInlineContent(el) || hasAnyTranslatableAttr(el))
        ) {
          observeElement(el);
          observedThisSlice++;
        }
        // Only descend if an inline child could host an open shadow root.
        if (el.firstElementChild) {
          for (let c = el.lastElementChild; c; c = c.previousElementSibling) {
            if (c.shadowRoot) {
              scanStack.push({node: c, walkSiblings: false});
            }
          }
        }
        continue;
      }

      // Container element: observe attributes on the container itself if any,
      // and walk children incrementally via sibling pointers (O(1) push).
      if (hasAnyTranslatableAttr(el) && !observedElements.has(el)) {
        observeElement(el);
        observedThisSlice++;
      }
      if (el.firstChild) {
        scanStack.push({node: el.firstChild, walkSiblings: true});
      }
    }
  }

  function scheduleVisibleWork(): void {
    if (visibleWorkScheduled || activeSession === 0) {
      return;
    }
    visibleWorkScheduled = true;
    if (typeof MessageChannel !== 'undefined') {
      if (!visibleChannel) {
        visibleChannel = new MessageChannel();
        visibleChannel.port1.onmessage = () => {
          visibleWorkScheduled = false;
          runVisibleWorkSlice();
        };
      }
      visibleChannel.port2.postMessage(null);
      return;
    }
    visibleWorkTimer = setTimeout(() => {
      visibleWorkScheduled = false;
      visibleWorkTimer = null;
      runVisibleWorkSlice();
    }, 0) as unknown as number;
  }

  function runVisibleWorkSlice(): void {
    if (activeSession === 0 || visibleWorkQueue.length === 0) {
      maybeFlushNext();
      return;
    }
    const start = performance.now();
    let count = 0;

    while (visibleWorkQueue.length > 0) {
      // Stop early once we have enough pieces ready for multiple micro-batches
      // or once we reach our per-slice time budget.
      if (
        (count & 7) === 0 &&
        count > 0 &&
        (performance.now() - start >= SLICE_BUDGET_MS ||
          readyQueue.length >= maxBatch * 2)
      ) {
        scheduleVisibleWork();
        maybeFlushNext();
        return;
      }
      count++;
      const el = visibleWorkQueue.shift()!;
      if (!el.isConnected || extractedElements.has(el)) {
        continue;
      }
      extractBlockElement(el);
    }

    maybeFlushNext();
  }

  // ---------------------------------------------------------------------------
  // Lifecycle: stop(), revert(), start(), next(), apply(), pagehide
  // ---------------------------------------------------------------------------

  function disconnectObserversAndTimers(): void {
    if (scanTimer !== null) {
      clearTimeout(scanTimer);
      scanTimer = null;
    }
    if (scanChannel) {
      scanChannel.port1.onmessage = null;
      scanChannel.port1.close();
      scanChannel.port2.close();
      scanChannel = null;
    }
    scanScheduled = false;
    scanStack = [];

    if (visibleWorkTimer !== null) {
      clearTimeout(visibleWorkTimer);
      visibleWorkTimer = null;
    }
    if (visibleChannel) {
      visibleChannel.port1.onmessage = null;
      visibleChannel.port1.close();
      visibleChannel.port2.close();
      visibleChannel = null;
    }
    visibleWorkScheduled = false;
    visibleWorkQueue = [];

    if (mutationTimer !== null) {
      clearTimeout(mutationTimer);
      mutationTimer = null;
    }
    dirtyNodes.clear();
    dirtyAttrs.clear();

    if (intersectionObserver) {
      intersectionObserver.disconnect();
      intersectionObserver = null;
    }
    for (const mo of mutationObservers) {
      mo.disconnect();
    }
    mutationObservers.length = 0;
    observedShadowRoots = new WeakSet<ShadowRoot>();

    readyQueue.length = 0;
    clearBatchFlushTimer();
  }

  function stopInternal(session?: number): SimpleResult {
    const reported =
      typeof session === 'number' && session > 0 ? session : activeSession;
    activeSession = 0;
    disconnectObserversAndTimers();
    resolvePendingNextDone();
    return {ok: true, session: reported};
  }

  function onPageHide(): void {
    if (activeSession !== 0 || pendingNextResolve !== null) {
      stopInternal(activeSession);
    }
  }

  function start(options: StartOptions): StartResult {
    if (
      !options ||
      typeof options.session !== 'number' ||
      !Number.isInteger(options.session) ||
      options.session <= 0 ||
      typeof options.targetLang !== 'string' ||
      options.targetLang.trim() === ''
    ) {
      return {
        ok: false,
        session: typeof options?.session === 'number' ? options.session : 0,
        totalPieces: 0,
        error: 'Invalid translation start options.',
      };
    }

    // End any previous active session cleanly before starting a new one.
    if (activeSession !== 0) {
      stopInternal(activeSession);
    }

    activeSession = options.session;
    targetLang = options.targetLang.trim();
    targetDir = isRtlLang(targetLang) ? 'rtl' : 'ltr';
    htmlMode = options.htmlMode !== false;
    maxBatch = Math.max(1, Math.min(16, options.maxBatch ?? 16));
    maxBatchChars = Math.max(400, Math.min(4000, options.maxBatchChars ?? 1500));
    maxPieceChars = Math.max(100, Math.min(2000, options.maxPieceChars ?? 600));
    nextBatchId = 0;

    if (!pageHideListenerAttached) {
      pageHideListenerAttached = true;
      window.addEventListener('pagehide', onPageHide, {capture: true});
    }

    intersectionObserver = new IntersectionObserver(
      entries => {
        if (activeSession === 0) {
          return;
        }
        for (const entry of entries) {
          const target = entry.target;
          if (entry.isIntersecting) {
            visibleElements.add(target);
            if (!extractedElements.has(target)) {
              visibleWorkQueue.push(target);
            }
          } else {
            visibleElements.delete(target);
          }
        }
        if (visibleWorkQueue.length > 0) {
          scheduleVisibleWork();
        }
      },
      {rootMargin: '250px 0px', threshold: 0},
    );

    if (document.documentElement) {
      attachMutationObserver(document.documentElement);
    }

    // Enqueue document.title immediately when translatable.
    if (
      !docTitleEnqueued &&
      document.title &&
      hasTranslatableText(document.title)
    ) {
      const trimmedTitle = document.title.trim();
      if (trimmedTitle && trimmedTitle.length <= maxPieceChars) {
        docTitleEnqueued = true;
        docTitleOriginal = document.title;
        const titleRecord: TitlePiece = {
          kind: 'title',
          id: nextPieceId++,
          originalValue: document.title,
          appliedValue: null,
          serialized: htmlMode ? escapeHtmlText(trimmedTitle) : trimmedTitle,
          applied: false,
        };
        enqueuePiece(titleRecord);
      }
    }

    // Kick off the first time-sliced DOM scan (O(1) per step, <= 6 ms).
    if (document.body) {
      scanStack = [{node: document.body, walkSiblings: false}];
      runScanSlice();
    }

    return {
      ok: true,
      session: activeSession,
      totalPieces: totalEnqueuedPieces,
    };
  }

  function next(session?: number): Promise<NextResult> {
    const reqSession =
      typeof session === 'number' && session > 0 ? session : activeSession;
    if (activeSession === 0 || reqSession !== activeSession) {
      return Promise.resolve({session: reqSession, done: true});
    }

    // Enforce at most one waiting next() at a time.
    if (pendingNextResolve) {
      resolvePendingNextDone();
    }

    return new Promise<NextResult>(resolve => {
      pendingNextResolve = resolve;
      pendingNextSession = reqSession;
      maybeFlushNext();
    });
  }

  function apply(batch: ApplyBatchInput): ApplyResult {
    if (
      !batch ||
      typeof batch.session !== 'number' ||
      batch.session !== activeSession ||
      !Array.isArray(batch.pieces)
    ) {
      return {
        ok: false,
        session: typeof batch?.session === 'number' ? batch.session : 0,
        applied: 0,
        error: 'Invalid or stale apply batch.',
      };
    }

    let appliedCount = 0;
    runWithoutMutationFeedback(() => {
      if (batch.pieces.length > 0) {
        applyDocumentLangDir();
      }
      for (const item of batch.pieces) {
        if (
          !item ||
          typeof item.id !== 'number' ||
          typeof item.text !== 'string'
        ) {
          continue;
        }
        const record = piecesById.get(item.id);
        if (!record) {
          continue;
        }
        if (applyPiece(record, item.text)) {
          appliedCount += 1;
        }
      }
    });

    // If more visible work is waiting in the queue, pump it now.
    if (visibleWorkQueue.length > 0) {
      scheduleVisibleWork();
    }

    return {
      ok: true,
      session: activeSession,
      applied: appliedCount,
    };
  }

  function revert(session?: number): SimpleResult {
    const reported =
      typeof session === 'number' && session > 0 ? session : activeSession;
    activeSession = 0;
    disconnectObserversAndTimers();
    resolvePendingNextDone();
    revertAll();
    return {ok: true, session: reported};
  }

  function stop(session?: number): SimpleResult {
    return stopInternal(session);
  }

  g[GLOBAL_KEY] = {
    start,
    next,
    apply,
    revert,
    stop,
  };
})();
