// Classic Web Worker hosting the Bergamot WASM+SIMD translation engine.
// Receives WASM and verified model buffers via Transferable postMessage so
// zero fetch() or network calls occur (compatible with connect-src 'none').

interface BergamotAlignedMemory {
  getByteArrayView(): Int8Array;
  delete(): void;
}

interface BergamotAlignedMemoryList {
  push_back(mem: BergamotAlignedMemory): void;
  delete(): void;
}

interface BergamotTranslationModel {
  delete(): void;
}

interface BergamotVectorString {
  push_back(value: string): void;
  delete(): void;
}

interface BergamotVectorResponseOptions {
  push_back(opt: {qualityScores: boolean; alignment: boolean; html: boolean}): void;
  delete(): void;
}

interface BergamotResponse {
  getTranslatedText(): string;
  delete(): void;
}

interface BergamotResponseVector {
  size(): number;
  get(index: number): BergamotResponse;
  delete(): void;
}

interface BergamotBlockingService {
  translate(
      model: BergamotTranslationModel,
      input: BergamotVectorString,
      options: BergamotVectorResponseOptions): BergamotResponseVector;
  delete(): void;
}

interface BergamotModule {
  wasmBinary?: Uint8Array;
  locateFile?: (path: string) => string;
  print?: (text: string) => void;
  printErr?: (text: string) => void;
  onRuntimeInitialized?: () => void;
  AlignedMemory: new (size: number, alignment: number) => BergamotAlignedMemory;
  AlignedMemoryList: new () => BergamotAlignedMemoryList;
  TranslationModel: new (
      config: string,
      model: BergamotAlignedMemory,
      lex: BergamotAlignedMemory,
      vocabs: BergamotAlignedMemoryList,
      qualityModel: null) => BergamotTranslationModel;
  BlockingService: new (opts: {cacheSize: number}) => BergamotBlockingService;
  VectorString: new () => BergamotVectorString;
  VectorResponseOptions: new () => BergamotVectorResponseOptions;
}

interface TrustedScriptURLPolicy {
  createScriptURL(url: string): unknown;
}

interface WorkerGlobal {
  Module?: BergamotModule;
  importScripts(...urls: unknown[]): void;
  postMessage(message: unknown, transfer?: Transferable[]): void;
  onmessage: ((ev: MessageEvent) => void)|null;
  trustedTypes?: {
    createPolicy(
        name: string,
        rules: {createScriptURL: (input: string) => string}):
        TrustedScriptURLPolicy;
  };
}

const WORKER_SCRIPT_PATH = 'vendor/bergamot-translator-worker.js';
const scope = globalThis as unknown as WorkerGlobal;

let translationService: BergamotBlockingService|null = null;
const loadedModels = new Map<string, BergamotTranslationModel>();
let runtimeReady = false;
const stderrLog: string[] = [];

function createAllowedScriptUrl(url: string): unknown {
  if (url !== WORKER_SCRIPT_PATH) {
    throw new Error('Disallowed worker script URL');
  }
  if (scope.trustedTypes) {
    const policy = scope.trustedTypes.createPolicy('open-translate-worker', {
      createScriptURL: (input: string) => {
        if (input !== WORKER_SCRIPT_PATH) {
          throw new Error('Disallowed worker script URL');
        }
        return input;
      },
    });
    return policy.createScriptURL(url);
  }
  return url;
}

function initWasm(wasmBuffer: ArrayBuffer): Promise<void> {
  if (runtimeReady) {
    return Promise.resolve();
  }
  return new Promise<void>((resolve, reject) => {
    const moduleConfig: Partial<BergamotModule> = {
      wasmBinary: new Uint8Array(wasmBuffer),
      locateFile: (path: string) => `vendor/${path}`,
      print: (txt: string) => {
        stderrLog.push(txt);
        if (stderrLog.length > 40) stderrLog.shift();
      },
      printErr: (txt: string) => {
        stderrLog.push(txt);
        if (stderrLog.length > 40) stderrLog.shift();
      },
      onRuntimeInitialized: () => {
        runtimeReady = true;
        resolve();
      },
    };
    scope.Module = moduleConfig as BergamotModule;
    try {
      scope.importScripts(createAllowedScriptUrl(WORKER_SCRIPT_PATH));
    } catch (err) {
      reject(err);
    }
  });
}

function toAlignedMemory(
    mod: BergamotModule, buffer: ArrayBuffer,
    alignment: number): BergamotAlignedMemory {
  const bytes = new Int8Array(buffer);
  const mem = new mod.AlignedMemory(bytes.byteLength, alignment);
  mem.getByteArrayView().set(bytes);
  return mem;
}

function loadModel(
    pair: string, modelBuf: ArrayBuffer, lexBuf: ArrayBuffer,
    vocabBuf: ArrayBuffer, gemmPrecision: string): void {
  const mod = scope.Module;
  if (!mod || !runtimeReady) {
    throw new Error('Translation runtime is not initialized');
  }
  if (!translationService) {
    translationService = new mod.BlockingService({cacheSize: 0});
  }
  if (loadedModels.has(pair)) {
    return;
  }

  const alignedModel = toAlignedMemory(mod, modelBuf, 256);
  const alignedLex = toAlignedMemory(mod, lexBuf, 64);
  const alignedVocab = toAlignedMemory(mod, vocabBuf, 64);
  const vocabList = new mod.AlignedMemoryList();
  vocabList.push_back(alignedVocab);

  const precision = gemmPrecision || 'int8shiftAlphaAll';
  const modelConfig = `beam-size: 1
normalize: 1.0
word-penalty: 0
max-length-break: 128
mini-batch-words: 1024
workspace: 128
max-length-factor: 2.0
skip-cost: true
cpu-threads: 0
quiet: true
quiet-translation: true
alignment: soft
gemm-precision: ${precision}
`;

  try {
    const model = new mod.TranslationModel(
        modelConfig, alignedModel, alignedLex, vocabList, null);
    loadedModels.set(pair, model);
  } finally {
    vocabList.delete();
    alignedModel.delete();
    alignedLex.delete();
    alignedVocab.delete();
  }
}

function translateSingleLeg(
    pair: string, pieces: string[], htmlMode: boolean): string[] {
  const mod = scope.Module;
  const model = loadedModels.get(pair);
  if (!mod || !translationService || !model) {
    throw new Error(`Model not loaded for pair ${pair}`);
  }
  const input = new mod.VectorString();
  const options = new mod.VectorResponseOptions();
  try {
    for (let i = 0; i < pieces.length; i++) {
      const piece = pieces[i] ?? '';
      const trimmed = piece.trim();
      input.push_back(trimmed.length > 0 ? trimmed : ' ');
      options.push_back(
          {qualityScores: false, alignment: htmlMode, html: htmlMode});
    }
    const responses = translationService.translate(model, input, options);
    try {
      const count = responses.size();
      const outputs: string[] = new Array(count);
      for (let i = 0; i < count; i++) {
        const resp = responses.get(i);
        outputs[i] = resp.getTranslatedText();
        resp.delete();
      }
      return outputs;
    } finally {
      responses.delete();
    }
  } finally {
    options.delete();
    input.delete();
  }
}

function unloadAll(): void {
  stderrLog.length = 0;
  for (const model of loadedModels.values()) {
    model.delete();
  }
  loadedModels.clear();
  if (translationService) {
    translationService.delete();
    translationService = null;
  }
}

scope.onmessage = async (ev: MessageEvent) => {
  const data = ev.data as {
    id: number;
    cmd: string;
    wasmBinary?: ArrayBuffer;
    pair?: string;
    model?: ArrayBuffer;
    lex?: ArrayBuffer;
    vocab?: ArrayBuffer;
    gemmPrecision?: string;
    legs?: string[];
    pieces?: string[];
    htmlMode?: boolean;
  };
  const id = data.id;
  // Clear buffered WASM output before every command so an error from one batch
  // never exposes text or diagnostics from a prior site.
  stderrLog.length = 0;
  try {
    if (data.cmd === 'init') {
      if (!data.wasmBinary) {
        throw new Error('Missing WASM binary');
      }
      await initWasm(data.wasmBinary);
      scope.postMessage({id, ok: true, result: {ready: true}});
    } else if (data.cmd === 'load') {
      if (!data.pair || !data.model || !data.lex || !data.vocab) {
        throw new Error('Missing model buffers');
      }
      loadModel(
          data.pair, data.model, data.lex, data.vocab,
          data.gemmPrecision ?? 'int8shiftAlphaAll');
      scope.postMessage({id, ok: true, result: {pair: data.pair}});
    } else if (data.cmd === 'translate') {
      const legs = data.legs ?? [];
      let current = data.pieces ?? [];
      const htmlMode = !!data.htmlMode;
      for (const leg of legs) {
        current = translateSingleLeg(leg, current, htmlMode);
      }
      scope.postMessage({id, ok: true, result: {outputs: current}});
    } else if (data.cmd === 'unload') {
      unloadAll();
      scope.postMessage({id, ok: true, result: {}});
    } else {
      throw new Error(`Unknown worker command: ${data.cmd}`);
    }
  } catch (err) {
    const msg = err instanceof Error ? err.message : String(err);
    const tail = stderrLog.slice(-10).join('\n');
    stderrLog.length = 0;
    scope.postMessage(
        {id, ok: false, error: tail ? `${msg}\n${tail}` : msg});
  }
};
