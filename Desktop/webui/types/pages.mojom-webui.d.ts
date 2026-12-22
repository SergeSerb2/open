import type {SpaceTheme} from './sidebar.mojom-webui.js';

export enum Move {
  kBar = 0,
  kSpace = 1,
  kPeek = 2,
  kSplit = 3,
  kCompact = 4,
}

export interface MoveState {
  keys: string[];
  done: boolean;
}

export interface Basics {
  theme: SpaceTheme|null;
  moves: MoveState[];
  spaces: number;
  lowPower: boolean;
}

export interface BasicsPageRemote { readonly _basicsPage?: unique symbol; }

export class BasicsPageCallbackRouter {
  update: {addListener(listener: (basics: Basics) => void): number};
  $: {bindNewPipeAndPassRemote(): BasicsPageRemote};
}

export interface BasicsHandlerRemote {
  setPage(page: BasicsPageRemote): void;
  attempt(move: Move): void;
}

export class BasicsHandler {
  static getRemote(): BasicsHandlerRemote;
}

export interface NewsPageRemote { readonly _newsPage?: unique symbol; }

export class NewsPageCallbackRouter {
  update: {addListener(listener: (theme: SpaceTheme|null, lowPower: boolean) => void): number};
  $: {bindNewPipeAndPassRemote(): NewsPageRemote};
}

export interface NewsHandlerRemote {
  setPage(page: NewsPageRemote): Promise<{releases: string}>;
}

export class NewsHandler {
  static getRemote(): NewsHandlerRemote;
}
