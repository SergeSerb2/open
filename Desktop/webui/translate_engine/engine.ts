// Sandboxed translation engine coordinator inside chrome-untrusted://open-translate-engine/.
// Defaults to 1 Web Worker, micro-batches of 8-16 pieces, fast cancel, and
// memory-aware pivot execution (>= 16 GiB loads both legs in one worker;
// < 16 GiB runs leg 1 then tears down and loads leg 2 sequentially).

export const MAX_MICRO_BATCH_PIECES = 16;
export const MAX_MICRO_BATCH_CHARS = 1500;

function sliceBatches(pieces: string[]): string[][] {
  const out: string[][] = [];
  let cur: string[] = [];
  let curChars = 0;
  for (const piece of pieces) {
    if (cur.length > 0 &&
        (cur.length >= MAX_MICRO_BATCH_PIECES ||
         curChars + piece.length > MAX_MICRO_BATCH_CHARS)) {
      out.push(cur);
      cur = [];
      curChars = 0;
    }
    cur.push(piece);
    curChars += piece.length;
  }
  if (cur.length > 0) {
    out.push(cur);
  }
  return out;
}

export interface ModelBuffers {
  model: ArrayBuffer;
  lex: ArrayBuffer;
  vocab: ArrayBuffer;
  gemmPrecision: string;
}

export interface BatchResult {
  ok: boolean;
  cancelled: boolean;
  outputs: string[];
  error: string;
}

export interface EngineTransport {
  fetchWasm(): Promise<ArrayBuffer|null>;
  fetchModelFiles(pair: string): Promise<ModelBuffers|null>;
  workerUrl?: string;
}

interface PendingWorkerCall {
  resolve: (value: unknown) => void;
  reject: (err: Error) => void;
}

interface QueuedRequest {
  requestId: bigint;
  legs: string[];
  pieces: string[];
  htmlMode: boolean;
  cancelled: boolean;
  resolve: (result: BatchResult) => void;
}

interface TrustedTypesWindow {
  trustedTypes?: {
    createPolicy(
        name: string,
        rules: {createScriptURL: (input: string) => string}): {
      createScriptURL(url: string): unknown;
    };
  };
}

let workerUrlPolicy: {createScriptURL(url: string): unknown}|null = null;

function toTrustedWorkerUrl(url: string): string|URL {
  if (url !== 'worker.js' && !url.endsWith('/worker.js')) {
    throw new Error('Disallowed worker URL');
  }
  const tt = (globalThis as unknown as TrustedTypesWindow).trustedTypes;
  if (tt) {
    if (!workerUrlPolicy) {
      workerUrlPolicy = tt.createPolicy('open-translate-worker', {
        createScriptURL: (input: string) => {
          if (input !== 'worker.js' && !input.endsWith('/worker.js')) {
            throw new Error('Disallowed worker URL');
          }
          return input;
        },
      });
    }
    return workerUrlPolicy.createScriptURL(url) as string;
  }
  return url;
}

class WorkerClient {
  private readonly worker: Worker;
  private nextId = 1;
  private readonly pending = new Map<number, PendingWorkerCall>();
  private terminated = false;
  readonly loadedPairs = new Set<string>();

  constructor(workerUrl: string) {
    this.worker = new Worker(toTrustedWorkerUrl(workerUrl));
    this.worker.onmessage = (ev: MessageEvent) => {
      const msg = ev.data as {
        id: number;
        ok: boolean;
        result?: unknown;
        error?: string;
      };
      const entry = this.pending.get(msg.id);
      if (!entry) return;
      this.pending.delete(msg.id);
      if (msg.ok) {
        entry.resolve(msg.result);
      } else {
        entry.reject(new Error(msg.error || 'Worker error'));
      }
    };
    this.worker.onerror = (ev: ErrorEvent) => {
      this.failAll(new Error(ev.message || 'Worker crashed'));
    };
  }

  call<T>(
      cmd: string, payload: Record<string, unknown>,
      transfer: Transferable[] = []): Promise<T> {
    if (this.terminated) {
      return Promise.reject(new Error('Worker terminated'));
    }
    return new Promise<T>((resolve, reject) => {
      const id = this.nextId++;
      this.pending.set(id, {
        resolve: (value: unknown) => resolve(value as T),
        reject,
      });
      this.worker.postMessage({id, cmd, ...payload}, transfer);
    });
  }

  terminate(): void {
    if (this.terminated) return;
    this.terminated = true;
    this.worker.terminate();
    this.loadedPairs.clear();
    this.failAll(new Error('Cancelled'));
  }

  private failAll(err: Error): void {
    for (const entry of this.pending.values()) {
      entry.reject(err);
    }
    this.pending.clear();
  }
}

export class TranslateEngineRunner {
  private readonly transport: EngineTransport;
  private readonly workerUrl: string;
  private allowDualModelsInWorker = false;
  private cachedWasm: ArrayBuffer|null = null;
  private worker: WorkerClient|null = null;
  private readonly queue: QueuedRequest[] = [];
  private active: QueuedRequest|null = null;
  private draining = false;

  constructor(transport: EngineTransport) {
    this.transport = transport;
    this.workerUrl = transport.workerUrl ?? 'worker.js';
  }

  configure(allowDualModelsInWorker: boolean): void {
    this.allowDualModelsInWorker = allowDualModelsInWorker;
    if (!allowDualModelsInWorker && this.worker &&
        this.worker.loadedPairs.size > 1) {
      this.resetWorker();
    }
  }

  translateBatch(
      requestId: bigint, legs: string[], pieces: string[],
      htmlMode: boolean): Promise<BatchResult> {
    return new Promise<BatchResult>((resolve) => {
      this.queue.push({
        requestId,
        legs: [...legs],
        pieces: [...pieces],
        htmlMode,
        cancelled: false,
        resolve,
      });
      void this.drain();
    });
  }

  cancel(requestId: bigint): void {
    for (let i = 0; i < this.queue.length; i++) {
      const req = this.queue[i];
      if (req && req.requestId === requestId) {
        this.queue.splice(i, 1);
        req.cancelled = true;
        req.resolve({ok: false, cancelled: true, outputs: [], error: ''});
        return;
      }
    }
    if (this.active && this.active.requestId === requestId) {
      this.active.cancelled = true;
      this.resetWorker();
    }
  }

  cancelAll(): void {
    while (this.queue.length > 0) {
      const req = this.queue.shift();
      if (req) {
        req.cancelled = true;
        req.resolve({ok: false, cancelled: true, outputs: [], error: ''});
      }
    }
    if (this.active) {
      this.active.cancelled = true;
      this.resetWorker();
    }
  }

  unload(): void {
    this.cancelAll();
    this.resetWorker();
    this.cachedWasm = null;
  }

  hasActiveWorker(): boolean {
    return this.worker !== null;
  }

  loadedModelCount(): number {
    return this.worker ? this.worker.loadedPairs.size : 0;
  }

  private resetWorker(): void {
    if (this.worker) {
      this.worker.terminate();
      this.worker = null;
    }
  }

  private async ensureWorker(): Promise<WorkerClient> {
    if (this.worker) {
      return this.worker;
    }
    if (!this.cachedWasm) {
      const wasm = await this.transport.fetchWasm();
      if (!wasm || wasm.byteLength === 0) {
        throw new Error('Failed to load translation runtime');
      }
      this.cachedWasm = wasm;
    }
    const client = new WorkerClient(this.workerUrl);
    this.worker = client;
    // Pass a copy so cachedWasm stays reusable if the worker respawns after cancel.
    const wasmCopy = this.cachedWasm.slice(0);
    try {
      await client.call('init', {wasmBinary: wasmCopy}, [wasmCopy]);
    } catch (err) {
      if (this.worker === client) {
        this.resetWorker();
      }
      throw err;
    }
    return client;
  }

  private async ensureModelLoaded(
      client: WorkerClient, pair: string,
      maxModelsInWorker: number): Promise<WorkerClient> {
    if (client.loadedPairs.has(pair)) {
      return client;
    }
    let target = client;
    if (target.loadedPairs.size >= maxModelsInWorker) {
      // Terminating the worker immediately frees Emscripten WASM linear memory.
      this.resetWorker();
      target = await this.ensureWorker();
    }
    const buffers = await this.transport.fetchModelFiles(pair);
    if (!buffers) {
      throw new Error(`Missing model files for ${pair}`);
    }
    await target.call(
        'load', {
          pair,
          model: buffers.model,
          lex: buffers.lex,
          vocab: buffers.vocab,
          gemmPrecision: buffers.gemmPrecision,
        },
        [buffers.model, buffers.lex, buffers.vocab]);
    target.loadedPairs.add(pair);
    return target;
  }

  private async runLegInChunks(
      req: QueuedRequest, leg: string, inputs: string[],
      maxModelsInWorker: number): Promise<string[]> {
    let client = await this.ensureWorker();
    if (req.cancelled) {
      throw new Error('Cancelled');
    }
    client = await this.ensureModelLoaded(client, leg, maxModelsInWorker);
    if (req.cancelled) {
      throw new Error('Cancelled');
    }
    const outputs: string[] = [];
    for (const chunk of sliceBatches(inputs)) {
      if (req.cancelled) {
        throw new Error('Cancelled');
      }
      const res = await client.call<{outputs: string[]}>(
          'translate', {legs: [leg], pieces: chunk, htmlMode: req.htmlMode});
      for (const out of res.outputs) {
        outputs.push(out);
      }
    }
    return outputs;
  }

  private async processRequest(req: QueuedRequest): Promise<BatchResult> {
    if (req.cancelled) {
      return {ok: false, cancelled: true, outputs: [], error: ''};
    }
    if (req.legs.length === 0 || req.legs.length > 2) {
      return {
        ok: false,
        cancelled: false,
        outputs: [],
        error: 'Invalid translation legs',
      };
    }
    if (req.pieces.length === 0) {
      return {ok: true, cancelled: false, outputs: [], error: ''};
    }

    const dualInWorker =
        req.legs.length === 2 && this.allowDualModelsInWorker;

    if (dualInWorker) {
      // >= 16 GiB RAM: keep both pivot models in one worker (~530 MiB).
      const leg0 = req.legs[0]!;
      const leg1 = req.legs[1]!;
      let client = await this.ensureWorker();
      if (req.cancelled) {
        return {ok: false, cancelled: true, outputs: [], error: ''};
      }
      if (client.loadedPairs.size > 0 &&
          (!client.loadedPairs.has(leg0) || !client.loadedPairs.has(leg1)) &&
          client.loadedPairs.size >= 2) {
        this.resetWorker();
        client = await this.ensureWorker();
      }
      client = await this.ensureModelLoaded(client, leg0, 2);
      if (req.cancelled) {
        return {ok: false, cancelled: true, outputs: [], error: ''};
      }
      client = await this.ensureModelLoaded(client, leg1, 2);
      if (req.cancelled) {
        return {ok: false, cancelled: true, outputs: [], error: ''};
      }
      const outputs: string[] = [];
      for (const chunk of sliceBatches(req.pieces)) {
        if (req.cancelled) {
          return {ok: false, cancelled: true, outputs: [], error: ''};
        }
        const res = await client.call<{outputs: string[]}>(
            'translate',
            {legs: [leg0, leg1], pieces: chunk, htmlMode: req.htmlMode});
        for (const out of res.outputs) {
          outputs.push(out);
        }
      }
      return {ok: true, cancelled: false, outputs, error: ''};
    }

    // Single-hop OR < 16 GiB sequential pivot (one model in worker at a time).
    let current = req.pieces;
    for (const leg of req.legs) {
      current = await this.runLegInChunks(req, leg, current, 1);
    }
    return {ok: true, cancelled: false, outputs: current, error: ''};
  }

  private async drain(): Promise<void> {
    if (this.draining) return;
    this.draining = true;
    try {
      while (this.queue.length > 0) {
        const req = this.queue.shift();
        if (!req) continue;
        if (req.cancelled) {
          req.resolve({ok: false, cancelled: true, outputs: [], error: ''});
          continue;
        }
        this.active = req;
        try {
          const result = await this.processRequest(req);
          if (req.cancelled) {
            req.resolve({ok: false, cancelled: true, outputs: [], error: ''});
          } else {
            req.resolve(result);
          }
        } catch (err) {
          if (req.cancelled) {
            req.resolve({ok: false, cancelled: true, outputs: [], error: ''});
          } else {
            this.resetWorker();
            const message = err instanceof Error ? err.message : String(err);
            req.resolve({
              ok: false,
              cancelled: false,
              outputs: [],
              error: message,
            });
          }
        } finally {
          this.active = null;
        }
      }
    } finally {
      this.draining = false;
    }
  }
}
