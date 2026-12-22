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
    resume?: boolean;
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
  }

  interface SegmentPiece {
    kind: 'segment';
    parent: Element;
    originalNodes: Node[];
    elements: InlineSnapshot[];
    leadingSpace: string;
    trailingSpace: string;
    serialized: string;
  }

  interface SplitTextGroup {
    node: Text;
    chunks: string[];
    translated: Array<string | null>;
  }

  interface TextChunkPiece {
    kind: 'text-chunk';
    group: SplitTextGroup;
    chunkIndex: number;
    leadingSpace: string;
    trailingSpace: string;
    serialized: string;
  }

  interface AttrPiece {
    kind: 'attr';
    el: Element;
    attr: TranslatableAttr;
    serialized: string;
  }

  type PieceRecord = SegmentPiece | TextChunkPiece | AttrPiece;

  // All batches for a block share one snapshot. Only our own writes advance
  // the expected values. A page edit starts a new snapshot after restoration.
  interface Value {
    original: string;
    expected: string;
  }

  interface Block {
    root: Element;
    parent: Node | null;
    ref: WeakRef<Element>;
    count: number;
    pending: Set<number>;
    children: Map<Element, Node[]>;
    originalOrder: Map<Element, Node[]>;
    text: Map<Text, Value>;
    added: Set<Node>;
    attrs: Map<Element, Map<string, Value>>;
  }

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
    'p',
    'li',
    'h1',
    'h2',
    'h3',
    'h4',
    'h5',
    'h6',
    'td',
    'th',
    'figcaption',
    'blockquote',
    'button',
    'label',
    'dt',
    'dd',
    'summary',
    'caption',
    'legend',
    'address',
  ]);

  // Elements that break inline segments (block containers).
  const CONTAINER_BREAK_TAGS = new Set([
    'body',
    'address',
    'article',
    'aside',
    'blockquote',
    'br',
    'caption',
    'dd',
    'details',
    'dialog',
    'div',
    'dl',
    'dt',
    'fieldset',
    'figcaption',
    'figure',
    'footer',
    'form',
    'h1',
    'h2',
    'h3',
    'h4',
    'h5',
    'h6',
    'header',
    'hr',
    'li',
    'main',
    'nav',
    'ol',
    'p',
    'section',
    'summary',
    'table',
    'tbody',
    'td',
    'tfoot',
    'th',
    'thead',
    'tr',
    'ul',
  ]);

  // Elements whose subtrees are never translated.
  // Note: IFRAME is intentionally skipped; iframes are not translated in this
  // version.
  const SKIP_SUBTREE_TAGS = new Set([
    'script',
    'style',
    'noscript',
    'template',
    'code',
    'pre',
    'kbd',
    'samp',
    'var',
    'textarea',
    'input',
    'select',
    'option',
    'optgroup',
    'svg',
    'math',
    'canvas',
    'iframe',
    'object',
    'embed',
    'audio',
    'video',
    'head',
    'title',
    'meta',
    'link',
    'base',
    'slot',
  ]);

  // Inline elements serialized with an index so existing DOM nodes, hrefs,
  // event listeners, and focus survive translation.
  const INLINE_TAG_MAP = new Map([
    ['a', 'a'],
    ['b', 'b'],
    ['strong', 'b'],
    ['i', 'i'],
    ['em', 'i'],
    ['u', 'u'],
    ['span', 'span'],
  ]);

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
  const SLICE_BUDGET_MS = 4;
  const MAX_OBSERVES_PER_SLICE = 250;
  // A quiet period starts a new burst. A running clock never goes quiet.
  const QUIET_MS = 3000;
  const MAX_RETRIES = 3;
  const MAX_PIECE_BYTES = 4096;
  const MAX_TOTAL_PIECES = 100000;
  const MAX_PIECE_ID = 1000000;  // PageSide's wire limit.
  const encoder = new TextEncoder();

  // ---------------------------------------------------------------------------
  // State (scoped to the isolated world)
  // ---------------------------------------------------------------------------

  let activeSession = 0;
  let hasPreviousSession = false;
  let targetLang = '';
  let targetDir: 'ltr' | 'rtl' = 'ltr';
  let htmlMode = true;
  let maxBatch = 16;
  let maxBatchChars = 1500;
  let maxPieceChars = 600;

  let nextPieceId = 0;
  let nextBatchId = 0;
  let totalEnqueuedPieces = 0;
  const piecesById = new Map<number, {
    block: Block;
    piece: PieceRecord;
    batchId: number;
  }>();
  // The key keeps its snapshot alive while the page still owns the node.
  // The iterable index for Show original must not keep the key alive.
  const blocks = new WeakMap<Element, Block>();
  const roots = new Set<WeakRef<Element>>();
  let retries = new WeakMap<Element, {count: number; last: number}>();
  let observedElements = new WeakSet<Element>();
  let visibleElements = new WeakSet<Element>();
  let observedShadowRoots = new WeakSet<ShadowRoot>();

  // Saved document/element lang & dir attributes for exact revert.
  const langDirSnapshots = new WeakMap<Element, Map<string, {
    original: string | null;
    written: string;
  }>>();

  // Ready pieces queue waiting to be pulled by next().
  const readyQueue = new Map<number, BatchPiece>();
  let pendingNextResolve: ((value: NextResult) => void) | null = null;
  let pendingNextSession = 0;

  // Time-sliced DOM scan cursor stack: each entry is either a root/subtree to
  // scan without its siblings (`walkSiblings: false`) or a sibling chain
  // (`walkSiblings: true`). Every pop does O(1) work (never iterates all
  // children of a huge container like a 20,000-child <body> in one tick).
  interface ScanItem {
    node: Node;
    walkSiblings: boolean;
  }
  let scanStack: ScanItem[] = [];
  // Elements reported visible by IntersectionObserver, processed in slices.
  let visibleWorkQueue: Element[] = [];
  let intersectionObserver: IntersectionObserver | null = null;
  const mutations = new MutationObserver(flushMutations);
  const cooling = new Set<WeakRef<Element>>();
  let nextQuietCheck = Infinity;
  let frameRequest = 0;
  let designing = false;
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

  // Named form controls and named document items can hide even the links
  // used for traversal. Bind the native getters once in the isolated world.
  function getter<T, K extends keyof T>(prototype: T, key: K): (target: T) => T[K] {
    const read = Object.getOwnPropertyDescriptor(prototype, key)!.get!;
    return target => read.call(target);
  }

  const parentNode = getter(Node.prototype, 'parentNode');
  const parentElement = getter(Node.prototype, 'parentElement');
  const firstChild = getter(Node.prototype, 'firstChild');
  const nextSibling = getter(Node.prototype, 'nextSibling');
  const childNodes = getter(Node.prototype, 'childNodes');
  const nodeType = getter(Node.prototype, 'nodeType');
  const readValue = getter(Node.prototype, 'nodeValue');
  const isConnected = getter(Node.prototype, 'isConnected');
  const ownerDocument = getter(Node.prototype, 'ownerDocument');
  const textContent = getter(Node.prototype, 'textContent');
  const localName = getter(Element.prototype, 'localName');
  const firstElementChild = getter(Element.prototype, 'firstElementChild');
  const lastElementChild = getter(Element.prototype, 'lastElementChild');
  const previousElementSibling = getter(Element.prototype, 'previousElementSibling');
  const openShadow = getter(Element.prototype, 'shadowRoot');
  const shadowHost = getter(ShadowRoot.prototype, 'host');
  const docHead = getter(Document.prototype, 'head');
  const docBody = getter(Document.prototype, 'body');
  const documentElement = getter(Document.prototype, 'documentElement');
  const designMode = getter(Document.prototype, 'designMode');
  const editable = getter(HTMLElement.prototype, 'isContentEditable');
  const data = getter(CharacterData.prototype, 'data');
  const setData = Object.getOwnPropertyDescriptor(CharacterData.prototype, 'data')!.set!;

  function getAttr(el: Element, name: string): string | null {
    return Element.prototype.getAttribute.call(el, name);
  }

  function setAttr(el: Element, name: string, value: string): void {
    Element.prototype.setAttribute.call(el, name, value);
  }

  function isElementNoTranslate(el: Element): boolean {
    return getAttr(el, 'translate')?.toLowerCase() === 'no' ||
      /(?:^|\s)notranslate(?:$|\s)/.test(getAttr(el, 'class') ?? '');
  }

  function isElementContentEditable(el: Element): boolean {
    const attr = getAttr(el, 'contenteditable');
    if (attr !== null) {
      const lower = attr.trim().toLowerCase();
      if (lower === '' || lower === 'true' || lower === 'plaintext-only') {
        return true;
      }
      if (lower === 'false') {
        return false;
      }
    }
    return el instanceof HTMLElement && editable(el);
  }

  function isSensitiveInput(el: Element): boolean {
    if (localName(el) !== 'input') {
      return false;
    }
    const type = (getAttr(el, 'type') ?? 'text').trim().toLowerCase();
    return type === 'password' || type === 'hidden';
  }

  function excluded(el: Element): boolean {
    return getAttr(el, 'hidden') !== null || isElementNoTranslate(el) ||
      isElementContentEditable(el);
  }

  function isSkippedSubtreeElement(el: Element): boolean {
    return SKIP_SUBTREE_TAGS.has(localName(el)) || excluded(el);
  }

  function isAncestorSkipped(node: Node | null): boolean {
    for (let cur = node; cur; cur = cur instanceof ShadowRoot ?
        shadowHost(cur) : parentNode(cur)) {
      if (cur instanceof Element && isSkippedSubtreeElement(cur)) {
        return true;
      }
    }
    return false;
  }

  function canTranslateAttrsOn(el: Element): boolean {
    return (!SKIP_SUBTREE_TAGS.has(localName(el)) ||
        localName(el) === 'input' || localName(el) === 'textarea') &&
      !isSensitiveInput(el) && !excluded(el) && !isAncestorSkipped(parentNode(el));
  }

  function hasAnyTranslatableAttr(el: Element): boolean {
    if (!canTranslateAttrsOn(el)) {
      return false;
    }
    for (const attr of TRANSLATABLE_ATTRS) {
      const val = getAttr(el, attr);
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
    for (let child = firstChild(el); child; child = nextSibling(child)) {
      if (nodeType(child) === Node.TEXT_NODE) {
        if (hasTranslatableText(readValue(child) ?? '')) {
          return true;
        }
      } else if (nodeType(child) === Node.ELEMENT_NODE) {
        const cel = child as Element;
        if (!isBlockOrBreakTag(localName(cel)) &&
            (hasAnyTranslatableAttr(cel) ||
             (!isSkippedSubtreeElement(cel) && hasDirectTranslatableInlineContent(cel)))) {
          return true;
        }
      }
    }
    return false;
  }

  function containsBlockDescendant(el: Element): boolean {
    for (let child = firstChild(el); child; child = nextSibling(child)) {
      if (nodeType(child) === Node.ELEMENT_NODE) {
        const cel = child as Element;
        if (isBlockOrBreakTag(localName(cel)) && localName(cel) !== 'br') {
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

  function writeLanguage(el: Element, name: string, value: string): void {
    let saved = langDirSnapshots.get(el);
    if (!saved) {
      saved = new Map();
      langDirSnapshots.set(el, saved);
    }
    if (!saved.has(name)) {
      saved.set(name, {original: getAttr(el, name), written: value});
      setAttr(el, name, value);
    }
  }

  function applyDocumentLangDir(): void {
    const root = documentElement(document);
    if (!root || !targetLang) {
      return;
    }
    const origDir = getAttr(root, 'dir');
    writeLanguage(root, 'lang', targetLang);
    if (targetDir === 'rtl' || (origDir && origDir.toLowerCase() === 'rtl')) {
      writeLanguage(root, 'dir', targetDir);
    }
  }

  function applyBlockLangDir(el: Element | null): void {
    if (!el || !targetLang) {
      return;
    }
    const existingDir = getAttr(el, 'dir');
    const existingLang = getAttr(el, 'lang');
    const needsDir =
      targetDir === 'rtl' ||
      (existingDir !== null && existingDir.toLowerCase() !== targetDir);
    const needsLang = existingLang !== null && existingLang !== targetLang;
    if (!needsDir && !needsLang) {
      return;
    }
    if (needsLang || targetDir === 'rtl') {
      writeLanguage(el, 'lang', targetLang);
    }
    if (needsDir) {
      writeLanguage(el, 'dir', targetDir);
    }
  }

  function restoreLanguage(el: Element): void {
    const saved = langDirSnapshots.get(el);
    if (!saved) {
      return;
    }
    langDirSnapshots.delete(el);
    for (const [name, {original, written}] of saved) {
      if (getAttr(el, name) === written) {
        if (original === null) {
          Element.prototype.removeAttribute.call(el, name);
        } else {
          setAttr(el, name, original);
        }
      }
    }
  }

  // Message ports live in the isolated world. Unlike window timers, their
  // pending work cannot be cancelled by the page clearing timer IDs.
  function task(run: () => void) {
    const channel = new MessageChannel();
    let pending = false;
    channel.port1.onmessage = () => {
      pending = false;
      if (activeSession !== 0) {
        run();
      }
    };
    return () => {
      if (!pending) {
        pending = true;
        channel.port2.postMessage(null);
      }
    };
  }

  const scheduleScanSlice = task(runScanSlice);
  const scheduleVisibleWork = task(runVisibleWorkSlice);
  const scheduleBatch = task(flushBatchNow);

  function enqueuePiece(record: PieceRecord, block: Block): void {
    if (totalEnqueuedPieces >= MAX_TOTAL_PIECES ||
        encoder.encode(record.serialized).length > MAX_PIECE_BYTES) {
      return;
    }
    // A session may outlive many documents' worth of chat messages. Only
    // reuse an ID after its earlier request has left the pending map.
    while (piecesById.has(nextPieceId)) {
      nextPieceId = (nextPieceId + 1) % (MAX_PIECE_ID + 1);
    }
    const id = nextPieceId;
    nextPieceId = (nextPieceId + 1) % (MAX_PIECE_ID + 1);
    block.count++;
    block.pending.add(id);
    piecesById.set(id, {block, piece: record, batchId: 0});
    totalEnqueuedPieces++;
    readyQueue.set(id, {id, text: record.serialized});
  }

  function flushBatchNow(): void {
    if (!pendingNextResolve || activeSession === 0) {
      return;
    }
    const batch: BatchPiece[] = [];
    let chars = 0;
    for (const item of readyQueue.values()) {
      if (batch.length === maxBatch ||
          (batch.length && chars + item.text.length > maxBatchChars)) {
        break;
      }
      const record = piecesById.get(item.id)!;
      if (!current(record.block)) {
        retry(record.block);
        continue;
      }
      readyQueue.delete(item.id);
      record.batchId = nextBatchId + 1;
      batch.push(item);
      chars += item.text.length;
    }
    if (!batch.length) {
      return;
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
    if (readyQueue.size >= maxBatch) {
      flushBatchNow();
      return;
    }
    let queuedChars = 0;
    for (const piece of readyQueue.values()) {
      queuedChars += piece.text.length;
      if (queuedChars >= maxBatchChars) {
        flushBatchNow();
        return;
      }
    }
    if (readyQueue.size > 0) {
      scheduleBatch();
    }
  }

  function resolvePendingNextDone(): void {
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
        // Never cut a surrogate pair between chunks.
        splitAt = /[\uD800-\uDBFF]/.test(text[end - 1]!) ? end - 1 : end;
      }
      chunks.push(text.slice(start, splitAt));
      start = splitAt;
    }
    return chunks;
  }

  function isOpaqueInlineChild(node: Node): boolean {
    if (nodeType(node) !== Node.ELEMENT_NODE) {
      return false;
    }
    const el = node as Element;
    if (isBlockOrBreakTag(localName(el))) {
      return true;
    }
    if (isSkippedSubtreeElement(el)) {
      return true;
    }
    // Only elements in INLINE_TAG_MAP are serialized as indexed inline tags.
    // All other inline elements (e.g. <img>, <mark>, <abbr>, custom elements)
    // stay untouched in place while their translatable text children (if any)
    // are translated independently inside them.
    if (!htmlMode || !INLINE_TAG_MAP.get(localName(el))) {
      return true;
    }
    // If an inline element contains any skipped, block, or non-indexed
    // descendant, treat it as opaque for the outer segment and translate its
    // translatable children independently without breaking across the barrier.
    return containsSkippedOrBlockDescendant(el);
  }

  function containsSkippedOrBlockDescendant(el: Element): boolean {
    for (let child = firstChild(el); child; child = nextSibling(child)) {
      if (nodeType(child) === Node.ELEMENT_NODE) {
        const cel = child as Element;
        if (
          isBlockOrBreakTag(localName(cel)) ||
          isSkippedSubtreeElement(cel) ||
          !INLINE_TAG_MAP.get(localName(cel))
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

  function serializeInlineNode(node: Node, elements: InlineSnapshot[]): string {
    if (node instanceof Text) {
      return htmlMode ? escapeHtmlText(data(node)) : data(node);
    }
    if (!(node instanceof Element)) {
      return '';
    }
    const tag = INLINE_TAG_MAP.get(localName(node))!;
    const index = elements.length;
    elements.push({el: node, tag});
    let inner = '';
    for (const child of childNodes(node)) {
      inner += serializeInlineNode(child, elements);
    }
    return `<${tag} i="${index}">${inner}</${tag}>`;
  }

  function extractSegmentPiece(
    parent: Element,
    nodes: Node[],
    block: Block,
  ): void {
    if (nodes.length === 0) {
      return;
    }

    // Fast path: single plain Text node that exceeds maxPieceChars.
    if (nodes.length === 1 && nodes[0] instanceof Text) {
      const textNode = nodes[0];
      const raw = readValue(textNode) ?? '';
      if (!hasTranslatableText(raw)) {
        return;
      }
      // Escaping can expand a single character to five bytes.
      const limit = Math.min(maxPieceChars, Math.floor(MAX_PIECE_BYTES / 5));
      if (raw.length > limit) {
        const chunks = splitLongText(raw, limit);
        const group: SplitTextGroup = {
          node: textNode,
          chunks,
          translated: new Array<string | null>(chunks.length).fill(null),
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
            group,
            chunkIndex: ci,
            leadingSpace: leadingMatch ? leadingMatch[0] : '',
            trailingSpace: trailingMatch ? trailingMatch[0] : '',
            serialized,
          };
          enqueuePiece(record, block);
        }
        return;
      }
    }

    // Split multi-node segments if serialized length exceeds maxPieceChars.
    const subGroups: Node[][] = [];
    let currentGroup: Node[] = [];
    let currentEstLen = 0;

    for (const node of nodes) {
      const nodeTextLen = (textContent(node) ?? '').length + 16;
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
      if (groupNodes.length === 1) {
        const only = groupNodes[0]!;
        if (only instanceof Element && (textContent(only) ?? '').length > maxPieceChars) {
          extractInlineSubSegments(only, block);
          continue;
        }
        if (only instanceof Text && data(only).length > maxPieceChars) {
          extractSegmentPiece(parent, groupNodes, block);
          continue;
        }
      }

      const elements: InlineSnapshot[] = [];
      let rawSerialized = '';
      for (const n of groupNodes) {
        rawSerialized += serializeInlineNode(n, elements);
      }
      const plain = groupNodes.map(n => textContent(n) ?? '').join('');
      if (!hasTranslatableText(plain)) {
        continue;
      }
      const leadingMatch = /^\s+/.exec(rawSerialized);
      const trailingMatch = /\s+$/.exec(rawSerialized);
      const trimmed = rawSerialized.trim();
      if (!trimmed) {
        continue;
      }
      // Indexed markup and escaped text can outweigh the visible text.
      // Split sibling runs first, then descend past oversized wrappers.
      if (encoder.encode(trimmed).length > MAX_PIECE_BYTES) {
        if (groupNodes.length > 1) {
          const half = Math.floor(groupNodes.length / 2);
          extractSegmentPiece(parent, groupNodes.slice(0, half), block);
          extractSegmentPiece(parent, groupNodes.slice(half), block);
        } else if (groupNodes[0] instanceof Element) {
          extractInlineSubSegments(groupNodes[0], block);
        }
        continue;
      }
      const record: SegmentPiece = {
        kind: 'segment',
        parent,
        originalNodes: groupNodes.slice(),
        elements,
        leadingSpace: leadingMatch ? leadingMatch[0] : '',
        trailingSpace: trailingMatch ? trailingMatch[0] : '',
        serialized: trimmed,
      };
      enqueuePiece(record, block);
    }
  }

  function extractTranslatableAttrs(
    el: Element,
    block: Block,
  ): void {
    if (!canTranslateAttrsOn(el)) {
      return;
    }
    for (const attr of TRANSLATABLE_ATTRS) {
      const val = getAttr(el, attr);
      if (!val || !hasTranslatableText(val)) {
        continue;
      }
      const trimmed = val.trim();
      if (!trimmed || trimmed.length > maxPieceChars) {
        continue;
      }
      const record: AttrPiece = {
        kind: 'attr',
        el,
        attr,
        serialized: htmlMode ? escapeHtmlText(trimmed) : trimmed,
      };
      const attrs = block.attrs.get(el) ?? new Map<string, Value>();
      attrs.set(attr, {original: val, expected: val});
      block.attrs.set(el, attrs);
      enqueuePiece(record, block);
    }
  }

  function snapshotChildren(block: Block, parent: Element): void {
    const children = Array.from<Node>(childNodes(parent));
    block.children.set(parent, children);
    for (const node of children) {
      if (node instanceof Text) {
        block.text.set(node, {original: data(node), expected: data(node)});
      } else if (node instanceof Element && !isBlockOrBreakTag(localName(node))) {
        extractTranslatableAttrs(node, block);
        if (!isSkippedSubtreeElement(node)) {
          snapshotChildren(block, node);
        }
      }
    }
  }

  function isTitle(el: Element): boolean {
    return el instanceof HTMLTitleElement && parentElement(el) === docHead(document);
  }

  function allowed(root: Element): boolean {
    if (designMode(document) === 'on') {
      return false;
    }
    if (isTitle(root)) {
      return !excluded(root) && !excluded(documentElement(document));
    }
    return !isAncestorSkipped(root) || canTranslateAttrsOn(root);
  }

  function extractBlockElement(el: Element): void {
    if (!isConnected(el) || ownerDocument(el) !== document ||
        blocks.has(el) || !allowed(el) ||
        suppressed(el)) {
      return;
    }
    const block: Block = {
      root: el,
      ref: new WeakRef(el),
      count: 0,
      parent: parentNode(el),
      pending: new Set(),
      children: new Map(),
      originalOrder: new Map(),
      text: new Map(),
      added: new Set(),
      attrs: new Map(),
    };
    blocks.set(el, block);
    roots.add(block.ref);
    if (!isTitle(el)) {
      extractTranslatableAttrs(el, block);
    }
    if (isTitle(el) || !isSkippedSubtreeElement(el)) {
      snapshotChildren(block, el);
      extractInlineSubSegments(el, block);
    }
    maybeFlushNext();
  }

  function extractInlineSubSegments(container: Element, block: Block): void {
    let run: Node[] = [];
    const flushRun = () => {
      if (run.length > 0) {
        extractSegmentPiece(container, run, block);
        run = [];
      }
    };
    for (let child = firstChild(container); child; child = nextSibling(child)) {
      if (nodeType(child) === Node.TEXT_NODE) {
        run.push(child);
      } else if (nodeType(child) === Node.ELEMENT_NODE) {
        const cel = child as Element;
        if (isOpaqueInlineChild(cel)) {
          flushRun();
          if (
            !isBlockOrBreakTag(localName(cel)) &&
            !isSkippedSubtreeElement(cel)
          ) {
            extractInlineSubSegments(cel, block);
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

  function reconcileParsedTree(
    nodes: ParsedNode[],
    elements: readonly InlineSnapshot[],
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
          if (snap.tag === 'a') {
            const fallbackText = (textContent(snap.el) ?? '').trim();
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
      if (snap.tag !== 'a' || presentIndices.has(idx)) {
        continue;
      }
      const fallbackText = (textContent(snap.el) ?? '').trim();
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
  // Validate the snapshot and write only to existing nodes or new text gaps.
  // ---------------------------------------------------------------------------

  function sameChildren(parent: Element, expected: Node[]): boolean {
    const children = childNodes(parent);
    return children.length === expected.length &&
      expected.every((node, i) => node === children[i]);
  }

  function current(block: Block): boolean {
    const {root} = block;
    if (!isConnected(root) || ownerDocument(root) !== document ||
        parentNode(root) !== block.parent || !allowed(root)) {
      return false;
    }
    for (const [parent, nodes] of block.children) {
      if ((parent !== root && isSkippedSubtreeElement(parent)) ||
          !sameChildren(parent, nodes)) {
        return false;
      }
    }
    for (const [node, value] of block.text) {
      if (data(node) !== value.expected) {
        return false;
      }
    }
    for (const [el, attrs] of block.attrs) {
      if (!canTranslateAttrsOn(el)) {
        return false;
      }
      for (const [name, value] of attrs) {
        if (getAttr(el, name) !== value.expected) {
          return false;
        }
      }
    }
    return true;
  }

  function writeText(block: Block, node: Text, text: string): void {
    const value = block.text.get(node)!;
    if (data(node) === value.expected && text !== value.expected) {
      value.expected = text;
      setData.call(node, text);
    }
  }

  // Permute only the element slots of this parent. moveBefore preserves
  // focus. Text, comment markers and opaque siblings are stationary anchors.
  function reorder(parent: Element, order: Node[], moving: Set<Element>): void {
    let before: Node | null = null;
    for (let i = order.length - 1; i >= 0; --i) {
      const node = order[i]!;
      if (parentNode(node) !== parent || (before && parentNode(before) !== parent)) {
        return;
      }
      if (node instanceof Element && moving.has(node) && nextSibling(node) !== before) {
        Element.prototype.moveBefore.call(parent, node, before);
      }
      before = node;
    }
  }

  function writeRun(
    block: Block,
    piece: SegmentPiece,
    parent: Element,
    nodes: Node[],
    parsed: ParsedNode[],
  ): void {
    // Each output string belongs to the gap before, between or after tags.
    // Translator alignment can change nesting. Never follow it across parents.
    const gaps = [''];
    const ordered: Element[] = [];
    for (const item of parsed) {
      if (item.kind === 'text') {
        gaps[gaps.length - 1] += item.text;
        continue;
      }
      const snap = piece.elements[item.index]!;
      if (parentNode(snap.el) !== parent) {
        gaps[gaps.length - 1] += collectPlainText(item.children);
        continue;
      }
      ordered.push(snap.el);
      gaps.push('');
      writeRun(block, piece, snap.el, block.children.get(snap.el)!, item.children);
    }

    const slots = nodes.filter((node): node is Element => node instanceof Element);
    // Omitted formatting still belongs to the page. Empty its spare text,
    // leaving any nested links clickable even if alignment lost their wrapper.
    for (const el of slots) {
      if (!ordered.includes(el)) {
        ordered.push(el);
        gaps.push('');
        if (localName(el) !== 'a' && !Element.prototype.querySelector.call(el, 'a')) {
          writeRun(block, piece, el, block.children.get(el)!, []);
        }
      }
    }
    const children = block.children.get(parent)!;
    if (slots.some((el, i) => el !== ordered[i])) {
      if (!block.originalOrder.has(parent)) {
        block.originalOrder.set(parent, children.slice());
      }
      const moving = new Set(slots);
      let index = 0;
      const order = children.map(node =>
        node instanceof Element && moving.has(node) ? ordered[index++]! : node);
      reorder(parent, order, moving);
      block.children.set(parent, order);
    }

    // Reuse the first contiguous text run of each gap. Keep comments and
    // spare nodes in place. Only add text for gaps with no existing run.
    const end = nodes[nodes.length - 1];
    const after = end ? children[children.indexOf(end) + 1] ?? null : null;
    let gap = 0;
    let filled = false;
    for (let i = 0; i <= nodes.length; i++) {
      const node = nodes[i];
      const text = gaps[gap]!;
      if (node instanceof Text) {
        // Keep adjacent page strings distinct so a later normalize() can
        // be distinguished from removal of a sibling. Split by code point.
        let runEnd = i + 1;
        while (nodes[runEnd] instanceof Text &&
               nextSibling(nodes[runEnd - 1]!) === nodes[runEnd]) {
          runEnd++;
        }
        if (runEnd === i + 1) {
          writeText(block, node, filled ? '' : text);
          filled = true;
          continue;
        }
        const chars = Array.from(filled ? '' : text);
        const start = i;
        for (; i < runEnd; ++i) {
          const lo = Math.floor(chars.length * (i - start) / (runEnd - start));
          const hi = Math.floor(chars.length * (i + 1 - start) / (runEnd - start));
          writeText(block, nodes[i] as Text, chars.slice(lo, hi).join(''));
        }
        --i;
        filled = true;
      } else if (!node || node instanceof Element) {
        if (!filled && text) {
          const before = ordered[gap] ?? after;
          if (before && parentNode(before) !== parent) {
            return;
          }
          const added = Document.prototype.createTextNode.call(document, text);
          Node.prototype.insertBefore.call(parent, added, before);
          block.added.add(added);
          block.text.set(added, {original: '', expected: text});
          block.children.set(parent, Array.from<Node>(childNodes(parent)));
        }
        gap++;
        filled = false;
      }
    }
  }

  function applyPiece(block: Block, piece: PieceRecord, answer: string): void {
    if (piece.kind === 'attr') {
      const value = block.attrs.get(piece.el)!.get(piece.attr)!;
      value.expected = htmlMode ? decodeHtmlEntities(answer) : answer;
      setAttr(piece.el, piece.attr, value.expected);
      return;
    }
    if (piece.kind === 'text-chunk') {
      const {group} = piece;
      const cleaned = htmlMode ? decodeHtmlEntities(answer) : answer;
      group.translated[piece.chunkIndex] =
        piece.leadingSpace + cleaned + piece.trailingSpace;
      writeText(block, group.node,
        group.chunks.map((chunk, i) => group.translated[i] ?? chunk).join(''));
      return;
    }

    const tags = piece.elements.map(e => e.tag);
    const parsed: ParsedNode[] = tags.length ?
      reconcileParsedTree(parseTranslatedHtml(answer, tags), piece.elements) :
      [{kind: 'text', text: htmlMode ? decodeHtmlEntities(answer) : answer}];
    parsed.unshift({kind: 'text', text: piece.leadingSpace});
    parsed.push({kind: 'text', text: piece.trailingSpace});
    writeRun(block, piece, piece.parent, piece.originalNodes, parsed);
  }

  function restoreNormalizedText(block: Block): void {
    const merged = new Set<Node>();
    for (const [parent, children] of block.children) {
      // Only restore merged text when the whole written run still matches.
      for (let i = 0; i < children.length;) {
        const first = children[i++]!;
        if (!(first instanceof Text) || parentNode(first) !== parent) {
          continue;
        }
        const value = block.text.get(first)!;
        const start = i;
        let original = value.original;
        let expected = value.expected;
        while (i < children.length) {
          const next = children[i]!;
          if (!(next instanceof Text) || parentNode(next) !== null) {
            break;
          }
          const part = block.text.get(next)!;
          original += part.original;
          expected += part.expected;
          i++;
        }
        if (expected !== value.expected && data(first) === expected) {
          setData.call(first, original);
          for (let j = start; j < i; ++j) {
            merged.add(children[j]!);
          }
        }
      }

      // normalize() also drops text we emptied. Put it back unless the
      // survivor already contains its words. Never reattach moved text.
      // normalize() drops nothing else, so any other missing child means that
      // the page changed this text itself.
      if (!children.every(
              child => parentNode(child) === parent || merged.has(child) ||
                  (child instanceof Text && data(child) === ''))) {
        continue;
      }
      if (!children.some(child => parentNode(child) === parent)) {
        continue;
      }
      let before: Node | null = null;
      for (let i = children.length - 1; i >= 0; --i) {
        const child = children[i]!;
        if (parentNode(child) === parent) {
          before = child;
        } else if (child instanceof Text && parentNode(child) === null &&
                   data(child) === '' && !merged.has(child)) {
          const value = block.text.get(child)!;
          if (value.original && value.expected === '') {
            Node.prototype.insertBefore.call(parent, child, before);
            before = child;
          }
        }
      }
    }
  }

  function restoreBlock(block: Block): void {
    blocks.delete(block.root);
    roots.delete(block.ref);
    totalEnqueuedPieces -= block.count;
    restoreNormalizedText(block);
    for (const id of block.pending) {
      readyQueue.delete(id);
      piecesById.delete(id);
    }
    for (const [node, value] of block.text) {
      if (data(node) !== value.expected) {
        continue;
      }
      if (block.added.has(node)) {
        CharacterData.prototype.remove.call(node);
      } else if (value.original !== value.expected) {
        setData.call(node, value.original);
      }
    }
    for (const [el, attrs] of block.attrs) {
      for (const [name, value] of attrs) {
        if (value.expected !== value.original && getAttr(el, name) === value.expected) {
          setAttr(el, name, value.original);
        }
      }
    }
    for (const [parent, original] of block.originalOrder) {
      // Compare only surviving page nodes. New siblings, including adopted
      // text, stay in their slots. A page reorder supersedes our permutation.
      const owned = new Set(original.filter(n => !block.added.has(n)));
      const live = Array.from<Node>(childNodes(parent));
      const surviving = live.filter(n => owned.has(n));
      const expected = block.children.get(parent)!.filter(n =>
        owned.has(n) && parentNode(n) === parent);
      if (surviving.some((node, i) => node !== expected[i])) {
        continue;
      }
      const elements = original.filter((n): n is Element =>
        n instanceof Element && parentNode(n) === parent);
      const moving = new Set<Element>();
      let index = 0;
      const order = live.map(node => {
        if (!(node instanceof Element) || !owned.has(node)) {
          return node;
        }
        const el = elements[index++]!;
        if (el !== node) {
          moving.add(el);
        }
        return el;
      });
      reorder(parent, order, moving);
    }
    restoreLanguage(block.root);
  }

  function revertAll(): void {
    for (const block of liveBlocks()) {
      restoreBlock(block);
    }
    roots.clear();
    restoreLanguage(documentElement(document));
    piecesById.clear();
    retries = new WeakMap();
    observedElements = new WeakSet();
    visibleElements = new WeakSet();
    totalEnqueuedPieces = 0;
    nextPieceId = 0;
    hasPreviousSession = false;
  }

  // ---------------------------------------------------------------------------
  // Time-sliced DOM scanning, IntersectionObserver & MutationObserver
  // ---------------------------------------------------------------------------

  function observeElement(target: Element): void {
    // Inline attributes and text share a single owner, including when the
    // scanner reaches a changed descendant directly on a later pass.
    const el = isBlockOrBreakTag(localName(target)) ?
      target : findDirectInlineHost(target) ?? target;
    if (observedElements.has(el) || !intersectionObserver) {
      return;
    }
    observedElements.add(el);
    intersectionObserver.observe(el);
  }

  function attachMutationObserver(root: Node): void {
    if (nodeType(root) === Node.DOCUMENT_FRAGMENT_NODE) {
      const sr = root as ShadowRoot;
      if (observedShadowRoots.has(sr)) {
        return;
      }
      observedShadowRoots.add(sr);
    }
    mutations.observe(root, {
      childList: true,
      characterData: true,
      subtree: true,
      attributes: true,
      attributeOldValue: true,
      attributeFilter: [...TRANSLATABLE_ATTRS, 'href', 'type', 'hidden',
                        'translate', 'class', 'contenteditable'],
    });
  }

  function* liveBlocks(): Generator<Block> {
    for (const ref of roots) {
      const root = ref.deref();
      const block = root && blocks.get(root);
      if (block) {
        yield block;
      } else {
        roots.delete(ref);
      }
    }
  }

  function suppressed(el: Element): boolean {
    const state = retries.get(el);
    if (!state) {
      return false;
    }
    if (performance.now() - state.last >= QUIET_MS) {
      retries.delete(el);
      return false;
    }
    return state.count > MAX_RETRIES;
  }

  function queueVisible(el: Element): void {
    if (isTitle(el) || visibleElements.has(el)) {
      visibleWorkQueue.push(el);
      scheduleVisibleWork();
    }
  }

  function retry(block: Block, charge = true): void {
    const el = block.root;
    restoreBlock(block);
    if (!isConnected(el) || !allowed(el)) {
      return;
    }
    if (charge) {
      const now = performance.now();
      const state = retries.get(el);
      const count = state && now - state.last < QUIET_MS ? state.count + 1 : 1;
      retries.set(el, {count, last: now});
      if (count > MAX_RETRIES) {
        cooling.add(block.ref);
        nextQuietCheck = Math.min(nextQuietCheck, now + QUIET_MS);
        return;
      }
    }
    queueVisible(el);
  }

  // designMode emits no mutation or change event. Check the document flag
  // before paint and walk blocks only on a transition.
  function beforePaint(): void {
    if (!activeSession) {
      return;
    }
    // Resume a finite burst (a chat or route transition) once it settles,
    // even without another mutation. A clock keeps extending the deadline.
    if (performance.now() >= nextQuietCheck) {
      nextQuietCheck = Infinity;
      for (const ref of cooling) {
        const el = ref.deref();
        if (!el || !isConnected(el)) {
          cooling.delete(ref);
        } else if (suppressed(el)) {
          nextQuietCheck = Math.min(nextQuietCheck, retries.get(el)!.last + QUIET_MS);
        } else {
          cooling.delete(ref);
          queueVisible(el);
        }
      }
    }
    const enabled = designMode(document) === 'on';
    if (enabled !== designing) {
      designing = enabled;
      if (enabled) {
        for (const block of liveBlocks()) {
          restoreBlock(block);
        }
        restoreLanguage(documentElement(document));
      } else {
        scanStack.push({node: documentElement(document), walkSiblings: false});
        scheduleScanSlice();
        const head = docHead(document);
        const title = head && Element.prototype.querySelector.call(head, 'title');
        if (title) {
          queueVisible(title);
        }
      }
    }
    frameRequest = requestAnimationFrame(beforePaint);
  }

  function releaseSubtree(node: Node): void {
    const stack = [node];
    while (stack.length) {
      const item = stack.pop()!;
      if (!(item instanceof Element || item instanceof ShadowRoot)) {
        continue;
      }
      if (item instanceof Element) {
        const block = blocks.get(item);
        if (block) {
          restoreBlock(block);
        }
        if (observedElements.delete(item)) {
          intersectionObserver?.unobserve(item);
          visibleElements.delete(item);
        }
        const shadow = openShadow(item);
        if (shadow) {
          stack.push(shadow);
        }
      }
      for (let child = firstChild(item); child; child = nextSibling(child)) {
        if (child instanceof Element) {
          stack.push(child);
        }
      }
    }
  }

  function enclosingRoot(el: Element): Element {
    let root = el;
    while (!isBlockOrBreakTag(localName(root)) && !isTitle(root)) {
      const parent = parentElement(root);
      if (!parent) {
        break;
      }
      root = parent;
    }
    return root;
  }

  // A chat can append many independent blocks to an already translated
  // container. Keep its sibling anchors up to date without walking the DOM
  // or retranslating its heading. Pending answers still require a fresh check.
  function updateBlockChildren(el: Element, record: MutationRecord): boolean {
    const block = blocks.get(el);
    const nodes = block?.children.get(el);
    if (!block || block.pending.size || !nodes) {
      return false;
    }
    const {previousSibling, nextSibling, removedNodes, addedNodes} = record;
    const index = nextSibling === null ? nodes.length - removedNodes.length :
      previousSibling ? nodes.indexOf(previousSibling) + 1 : 0;
    if (index < 0 || (nodes[index - 1] ?? null) !== previousSibling ||
        (nodes[index + removedNodes.length] ?? null) !== nextSibling) {
      return false;
    }
    for (let i = 0; i < removedNodes.length; i++) {
      if (removedNodes[i] !== nodes[index + i]) {
        return false;
      }
    }
    nodes.splice(index, removedNodes.length);
    // Avoid spreading a large DocumentFragment into a function call.
    if (index === nodes.length) {
      for (const added of addedNodes) {
        nodes.push(added);
      }
    } else if (addedNodes.length) {
      block.children.set(el, nodes.slice(0, index).concat(
        Array.from<Node>(addedNodes), nodes.slice(index)));
    }
    return true;
  }

  function flushMutations(records = mutations.takeRecords()): void {
    if (!records.length || !activeSession) {
      return;
    }
    // Keep synchronous custom-element callbacks. Our own records are
    // harmless because the completed writes match the expected snapshot.
    const changed = new Map<Element, boolean>();
    for (const record of records) {
      const node = record.target;
      const el = node instanceof Element ? node : parentElement(node);
      let charge = true;
      if (record.type === 'childList') {
        charge = false;
        for (const removed of record.removedNodes) {
          if (!isConnected(removed)) {
            releaseSubtree(removed);
          }
          if (!(removed instanceof Element && isBlockOrBreakTag(localName(removed)))) {
            charge = true;
          }
        }
        for (const added of record.addedNodes) {
          if (isConnected(added)) {
            // Moving a subtree need not change any of its translated blocks.
            if (added instanceof Element && isAncestorSkipped(parentNode(added))) {
              releaseSubtree(added);
            } else {
              scanStack.push({node: added, walkSiblings: false});
            }
          }
          if (!(added instanceof Element && isBlockOrBreakTag(localName(added)))) {
            charge = true;
          }
        }
      }
      if (!el || !isConnected(el)) {
        continue;
      }
      if (!charge && updateBlockChildren(el, record)) {
        continue;
      }
      const attr = record.attributeName;
      if (attr === 'class' && !isElementNoTranslate(el) &&
          !/(?:^|\s)notranslate(?:$|\s)/.test(record.oldValue ?? '')) {
        continue;
      }
      if (attr === 'class' || attr === 'hidden' ||
          attr === 'translate' || attr === 'contenteditable') {
        if (excluded(el)) {
          releaseSubtree(el);
        } else {
          scanStack.push({node: el, walkSiblings: false});
        }
      }
      const root = enclosingRoot(el);
      changed.set(root, charge || !!changed.get(root));
      if (!blocks.has(root) && record.type !== 'childList') {
        if (record.type === 'characterData') {
          scanStack.push({node, walkSiblings: false});
        } else if (hasAnyTranslatableAttr(el)) {
          observeElement(el);
        }
      }
    }
    for (const [root, charge] of changed) {
      const block = blocks.get(root);
      if (block) {
        if (!current(block)) {
          // New child blocks are independent only after this answer lands.
          retry(block, charge || block.pending.size > 0);
        }
      } else if (suppressed(root)) {
        retries.get(root)!.last = performance.now();
      } else if (!designing) {
        queueVisible(root);
      }
    }
    if (scanStack.length) {
      scheduleScanSlice();
    }
  }

  function findDirectInlineHost(node: Node): Element | null {
    let cur: Node | null = parentNode(node);
    while (cur && nodeType(cur) === Node.ELEMENT_NODE) {
      const el = cur as Element;
      if (isSkippedSubtreeElement(el)) {
        return null;
      }
      if (isBlockOrBreakTag(localName(el))) {
        return el;
      }
      const parent = parentNode(el);
      if (!parent || nodeType(parent) !== Node.ELEMENT_NODE) {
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
      const sibling = item.walkSiblings && nextSibling(node);
      if (sibling) {
        scanStack.push({node: sibling, walkSiblings: true});
      }

      if (nodeType(node) === Node.DOCUMENT_FRAGMENT_NODE) {
        const sr = node as ShadowRoot;
        attachMutationObserver(sr);
        const first = firstChild(sr);
        if (first) {
          scanStack.push({node: first, walkSiblings: true});
        }
        continue;
      }

      if (nodeType(node) === Node.TEXT_NODE) {
        const val = readValue(node) ?? '';
        if (val && hasTranslatableText(val)) {
          const host = findDirectInlineHost(node);
          if (host && isConnected(host) && !observedElements.has(host)) {
            observeElement(host);
            observedThisSlice++;
          }
        }
        continue;
      }

      if (nodeType(node) !== Node.ELEMENT_NODE) {
        continue;
      }
      const el = node as Element;
      if (!isConnected(el)) {
        continue;
      }

      // A previously ineligible block may still intersect the viewport.
      // No new intersection event is guaranteed when translate=no is lifted.
      if (visibleElements.has(el) && !blocks.has(el)) {
        visibleWorkQueue.push(el);
        scheduleVisibleWork();
      }

      // Open shadow roots: walk and observe their internals.
      const shadow = openShadow(el);
      if (shadow && !isElementNoTranslate(el)) {
        scanStack.push({node: shadow, walkSiblings: false});
      }

      if (isSkippedSubtreeElement(el)) {
        // Non-password, non-hidden <input> and <textarea> may still have
        // translatable placeholder / aria-label / title attributes.
        if (
          (localName(el) === 'input' || localName(el) === 'textarea') &&
          hasAnyTranslatableAttr(el) &&
          !observedElements.has(el)
        ) {
          observeElement(el);
          observedThisSlice++;
        }
        continue;
      }

      if (localName(el) === 'img') {
        if (hasAnyTranslatableAttr(el) && !observedElements.has(el)) {
          observeElement(el);
          observedThisSlice++;
        }
        continue;
      }

      // Fast path for leaf block roots (no nested block children): O(1) when
      // there are no element children, avoiding walking into simple <p> nodes.
      if (
        BLOCK_TAGS.has(localName(el)) &&
        (!firstElementChild(el) || !containsBlockDescendant(el))
      ) {
        if (
          !observedElements.has(el) &&
          (hasDirectTranslatableInlineContent(el) || hasAnyTranslatableAttr(el))
        ) {
          observeElement(el);
          observedThisSlice++;
        }
        // Only descend if an inline child could host an open shadow root.
        if (firstElementChild(el)) {
          for (let c = lastElementChild(el); c; c = previousElementSibling(c)) {
            if (openShadow(c)) {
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
      const first = firstChild(el);
      if (first) {
        scanStack.push({node: first, walkSiblings: true});
      }
    }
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
          readyQueue.size >= maxBatch * 2)
      ) {
        scheduleVisibleWork();
        maybeFlushNext();
        return;
      }
      count++;
      const el = visibleWorkQueue.shift()!;
      if (!isConnected(el) || blocks.has(el)) {
        continue;
      }
      extractBlockElement(el);
    }

    maybeFlushNext();
  }

  // ---------------------------------------------------------------------------
  // Lifecycle: stop(), revert(), start(), next(), apply(), pagehide
  // ---------------------------------------------------------------------------

  function disconnectObservers(): void {
    scanStack = [];
    visibleWorkQueue = [];
    mutations.disconnect();
    cancelAnimationFrame(frameRequest);
    cooling.clear();
    nextQuietCheck = Infinity;
    if (intersectionObserver) {
      intersectionObserver.disconnect();
      intersectionObserver = null;
    }
    observedShadowRoots = new WeakSet<ShadowRoot>();

    readyQueue.clear();
    piecesById.clear();
  }

  function stopInternal(session?: number): SimpleResult {
    const reported =
      typeof session === 'number' && session > 0 ? session : activeSession;
    activeSession = 0;
    disconnectObservers();
    resolvePendingNextDone();
    return {ok: true, session: reported};
  }

  function onPageHide(event: PageTransitionEvent): void {
    if (!event.isTrusted) {
      return;
    }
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

    const nextTargetLang = options.targetLang.trim();
    const nextHtmlMode = options.htmlMode !== false;
    const shouldResume =
      options.resume === true &&
      hasPreviousSession &&
      targetLang === nextTargetLang &&
      htmlMode === nextHtmlMode;

    if (shouldResume) {
      // Keep every fully translated block untouched. Reset blocks that were
      // queued/in flight when stopped or modified by the page while away.
      for (const block of liveBlocks()) {
        if (block.pending.size > 0 || !current(block)) {
          restoreBlock(block);
        }
      }
      if (designMode(document) === 'on') {
        restoreLanguage(documentElement(document));
      }
      retries = new WeakMap();
      observedElements = new WeakSet();
      visibleElements = new WeakSet();
    } else {
      // A failed engine may have stopped with queued or translated blocks.
      revertAll();
    }

    activeSession = options.session;
    hasPreviousSession = true;
    targetLang = nextTargetLang;
    targetDir = isRtlLang(targetLang) ? 'rtl' : 'ltr';
    htmlMode = nextHtmlMode;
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
            if (!blocks.has(target)) {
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

    attachMutationObserver(document);
    designing = designMode(document) === 'on';
    frameRequest = requestAnimationFrame(beforePaint);

    // Write the actual title Text nodes. Assigning document.title would
    // replace page-owned children, even on a simple title.
    const head = docHead(document);
    const title = head && Element.prototype.querySelector.call(head, 'title');
    if (title) {
      extractBlockElement(title);
    }

    // Kick off the first time-sliced DOM scan (O(1) per step, <= 6 ms).
    const body = docBody(document);
    if (body) {
      scanStack = [{node: body, walkSiblings: false}];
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
    flushMutations();
    for (const item of batch.pieces) {
      if (!item || typeof item.text !== 'string') {
        continue;
      }
      const record = piecesById.get(item.id);
      if (!record || record.batchId !== batch.batchId) {
        continue;
      }
      const {block, piece} = record;
      if (!current(block)) {
        retry(block);
        continue;
      }
      piecesById.delete(item.id);
      block.pending.delete(item.id);
      applyPiece(block, piece, item.text);
      applyDocumentLangDir();
      if (!isTitle(block.root)) {
        applyBlockLangDir(block.root);
      }
      appliedCount++;
    }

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
    disconnectObservers();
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
