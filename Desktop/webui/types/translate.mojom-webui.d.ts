// Generated-binding types matching Desktop/src/open/translate/translate.mojom
// for standalone tsrs typechecking. Real Chromium builds check against
// gen/open/translate/translate.mojom-webui.ts.

import type {SolidRect} from './overlays.mojom-webui.js';

export interface BigBufferSharedMemoryRegion {
  bufferHandle: {
    mapBuffer(offset: number, numBytes: number): {buffer: ArrayBuffer};
    close(): void;
  };
  size: number;
}

export interface BigBuffer {
  bytes?: number[];
  sharedMemory?: BigBufferSharedMemoryRegion;
  invalidBuffer?: boolean;
}

export enum TranslateState {
  kNone = 0,
  kOffered = 1,
  kNeedsDownload = 2,
  kDownloading = 3,
  kTranslating = 4,
  kTranslated = 5,
  kFailed = 6,
}

export enum TranslateErrorCode {
  kNone = 0,
  kFeatureDisabled = 1,
  kUnsupportedPair = 2,
  kOfflineOrNetwork = 3,
  kSignatureInvalid = 4,
  kHashMismatch = 5,
  kDiskQuotaExceeded = 6,
  kEngineCrashed = 7,
  kCancelled = 8,
  kUnknown = 9,
}

export interface TranslateLanguage {
  code: string;
  name: string;
}

export interface TranslatePiece {
  id: number;
  text: string;
}

export interface TranslatedPiece {
  id: number;
  text: string;
}

export interface TranslateModelBuffers {
  model: BigBuffer;
  lex: BigBuffer;
  vocab: BigBuffer;
  gemmPrecision: string;
}

export interface TranslateBatchResult {
  ok: boolean;
  cancelled: boolean;
  outputs: string[];
  error: string;
}

export interface TranslateBarModel {
  state: TranslateState;
  detectedLang: string;
  sourceLang: string;
  targetLang: string;
  pageHost: string;
  canTranslate: boolean;
  sourceLanguages: TranslateLanguage[];
  targetLanguages: TranslateLanguage[];
  downloadBytes: bigint;
  diskBytes: bigint;
  downloadedBytes: bigint;
  downloadProgress: number;
  translatedPieces: number;
  totalPieces: number;
  alwaysTranslateLang: boolean;
  neverTranslateLang: boolean;
  neverTranslateSite: boolean;
  isPrivateWindow: boolean;
  errorCode: TranslateErrorCode;
  errorMessage: string;
  usingPivot: boolean;
}

export interface TranslateEngineRemote {
  readonly _translateEngine?: unique symbol;
}

export class TranslateEngineCallbackRouter {
  configure: {
    addListener(listener: (allowDualModelsInWorker: boolean) => void): number;
  };
  translateBatch: {
    addListener(
        listener: (
            requestId: bigint, legs: string[], pieces: string[],
            htmlMode: boolean) => Promise<{result: TranslateBatchResult}>):
        number;
  };
  cancel: {
    addListener(listener: (requestId: bigint) => void): number;
  };
  cancelAll: {
    addListener(listener: () => void): number;
  };
  unload: {
    addListener(listener: () => void): number;
  };
  $: {
    bindNewPipeAndPassRemote(): TranslateEngineRemote;
  };
}

export interface TranslateEngineHostRemote {
  ready(engine: TranslateEngineRemote): void;
  fetchWasm(): Promise<{wasm: BigBuffer|null}>;
  fetchModelFiles(pair: string): Promise<{files: TranslateModelBuffers|null}>;
}

export class TranslateEngineHost {
  static getRemote(): TranslateEngineHostRemote;
}

export interface TranslateBarPageRemote {
  readonly _translateBarPage?: unique symbol;
}

export class TranslateBarPageCallbackRouter {
  update: {
    addListener(listener: (model: TranslateBarModel) => void): number;
  };
  close: {
    addListener(listener: () => void): number;
  };
  $: {
    bindNewPipeAndPassRemote(): TranslateBarPageRemote;
  };
}

export interface TranslateBarHandlerRemote {
  observe(page: TranslateBarPageRemote): void;
  setSolidRects(rects: SolidRect[]): void;
  selectLanguages(sourceLang: string, targetLang: string): void;
  translate(): void;
  confirmDownload(): void;
  cancelDownload(): void;
  showOriginal(): void;
  retry(): void;
  setAlwaysTranslateLanguage(enabled: boolean): void;
  setNeverTranslateLanguage(enabled: boolean): void;
  setNeverTranslateSite(enabled: boolean): void;
  dismiss(): void;
}

export class TranslateBarHandler {
  static getRemote(): TranslateBarHandlerRemote;
}
