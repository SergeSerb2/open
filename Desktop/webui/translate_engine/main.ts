import {TranslateEngineCallbackRouter, TranslateEngineHost} from './translate.mojom-webui.js';
import {TranslateEngineRunner} from './engine.js';
import type {ModelBuffers} from './engine.js';

const host = TranslateEngineHost.getRemote();
type MojoBigBuffer =
    NonNullable<Awaited<ReturnType<typeof host.fetchWasm>>['wasm']>;

function copyBigBufferToArrayBuffer(bigBuffer: MojoBigBuffer|null): ArrayBuffer|
    null {
  if (!bigBuffer || bigBuffer.invalidBuffer) {
    return null;
  }
  if (bigBuffer.bytes !== undefined) {
    return new Uint8Array(bigBuffer.bytes).buffer;
  }
  const region = bigBuffer.sharedMemory;
  if (!region || region.size === 0) {
    return null;
  }
  const mapped = region.bufferHandle.mapBuffer(0, region.size);
  try {
    return new Uint8Array(mapped.buffer).slice().buffer;
  } finally {
    region.bufferHandle.close();
  }
}

const runner = new TranslateEngineRunner({
  async fetchWasm(): Promise<ArrayBuffer|null> {
    const {wasm} = await host.fetchWasm();
    return copyBigBufferToArrayBuffer(wasm);
  },
  async fetchModelFiles(pair: string): Promise<ModelBuffers|null> {
    const {files} = await host.fetchModelFiles(pair);
    if (!files) {
      return null;
    }
    const model = copyBigBufferToArrayBuffer(files.model);
    const lex = copyBigBufferToArrayBuffer(files.lex);
    const vocab = copyBigBufferToArrayBuffer(files.vocab);
    if (!model || !lex || !vocab) {
      return null;
    }
    return {
      model,
      lex,
      vocab,
      gemmPrecision: files.gemmPrecision,
    };
  },
});

const router = new TranslateEngineCallbackRouter();
router.configure.addListener((allowDualModelsInWorker: boolean) => {
  runner.configure(allowDualModelsInWorker);
});
router.translateBatch.addListener(
    async (
        requestId: bigint, legs: string[], pieces: string[],
        htmlMode: boolean) => {
      const result =
          await runner.translateBatch(requestId, legs, pieces, htmlMode);
      return {result};
    });
router.cancel.addListener((requestId: bigint) => {
  runner.cancel(requestId);
});
router.cancelAll.addListener(() => {
  runner.cancelAll();
});
router.unload.addListener(() => {
  runner.unload();
});

host.ready(router.$.bindNewPipeAndPassRemote());
