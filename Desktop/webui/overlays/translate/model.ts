// Open Desktop translate bar overlay: data model, copy, and state helpers.

import type {TranslateBarModel, TranslateLanguage} from '../../translate.mojom-webui.js';
import {TranslateErrorCode, TranslateState} from '../../translate.mojom-webui.js';

export type TranslateBarSide = 'left' | 'right';

export type TranslateBarKind =
  | 'offered'
  | 'choose'
  | 'unsupported'
  | 'needs-download'
  | 'downloading'
  | 'translating'
  | 'translated'
  | 'original'
  | 'failed';

export interface TranslateBarActions {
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

export interface TranslateBarOptions {
  side?: TranslateBarSide;
  focusOnOpen?: boolean;
  autoLeaveMs?: number;
}

export interface FailureCopy {
  readonly title: string;
  readonly detail: string;
}

const collator = new Intl.Collator(undefined, {sensitivity: 'base'});

export function sortLanguages(
    languages: readonly TranslateLanguage[]): TranslateLanguage[] {
  return [...languages].sort((a, b) => collator.compare(a.name, b.name));
}

export function languageName(
    code: string,
    ...lists: ReadonlyArray<readonly TranslateLanguage[]>): string {
  if (!code) {
    return '';
  }
  for (const list of lists) {
    const found = list.find(item => item.code === code);
    if (found && found.name) {
      return found.name;
    }
  }
  try {
    const locale = document.documentElement.lang || navigator.language || 'en';
    const names = new Intl.DisplayNames([locale], {type: 'language'});
    const label = names.of(code);
    if (label && label !== code) {
      return label;
    }
  } catch {
    // Fall through to the raw code if the locale is invalid.
  }
  return code;
}

export function formatMegabytes(bytes: bigint | number): number {
  const n = Number(bytes);
  if (!Number.isFinite(n) || n <= 0) {
    return 0;
  }
  return Math.max(1, Math.round(n / (1024 * 1024)));
}

export function downloadLanguageLabel(
    model: TranslateBarModel, sourceName: string, targetName: string): string {
  if (model.usingPivot && sourceName && targetName) {
    return `${sourceName} and ${targetName}`;
  }
  if (model.sourceLang === 'en' && targetName) {
    return targetName;
  }
  return sourceName || targetName || 'this language';
}

export function failureCopy(
    model: TranslateBarModel, downloadLabel: string): FailureCopy {
  switch (model.errorCode) {
    case TranslateErrorCode.kOfflineOrNetwork:
      return {
        title: `${downloadLabel} did not arrive`,
        detail: 'Check your connection.',
      };
    case TranslateErrorCode.kSignatureInvalid:
    case TranslateErrorCode.kHashMismatch:
      return {
        title: `${downloadLabel} did not arrive`,
        detail: 'The file was damaged.',
      };
    case TranslateErrorCode.kDiskQuotaExceeded:
      return {
        title: `${downloadLabel} did not arrive`,
        detail: 'Not enough storage space.',
      };
    default:
      return {
        title: 'The translation stopped.',
        detail: '',
      };
  }
}

export function resolveBarKind(
    model: TranslateBarModel, showingOriginal: boolean,
    userChoseSource: boolean): TranslateBarKind {
  switch (model.state) {
    case TranslateState.kNeedsDownload:
      return 'needs-download';
    case TranslateState.kDownloading:
      return 'downloading';
    case TranslateState.kTranslating:
      return 'translating';
    case TranslateState.kTranslated:
      return 'translated';
    case TranslateState.kFailed:
      if (model.errorCode === TranslateErrorCode.kUnsupportedPair) {
        return 'unsupported';
      }
      return 'failed';
    case TranslateState.kOffered:
    case TranslateState.kNone:
    default: {
      if (showingOriginal && model.sourceLang && model.targetLang) {
        return 'original';
      }
      const hasSource = Boolean(model.sourceLang) &&
          (Boolean(model.detectedLang) || userChoseSource ||
           model.sourceLang !== model.targetLang);
      if (!hasSource) {
        return 'choose';
      }
      const listLoaded = model.sourceLanguages.length > 0 ||
          model.targetLanguages.length > 0 ||
          model.errorCode === TranslateErrorCode.kUnsupportedPair;
      if (!model.canTranslate && listLoaded) {
        return 'unsupported';
      }
      return 'offered';
    }
  }
}
