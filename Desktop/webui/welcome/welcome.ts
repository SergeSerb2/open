// The setup of the first start, inside a balloon (docs/desktop/spec/welcome.md).
// The browser owns the steps, the choices and what they do (panels.cc). This
// page asks the questions, and scene.ts shows the balloon behind them.

import type {PanelHandlerRemote, PanelModel} from '../overlays.mojom-webui.js';
import {nextFrame} from '../lift/gl.js';
import {button, element} from '../overlays/elements.js';
import {clothPicker} from '../sidebar/cloths.js';

import './face.js';
import {importChoices, importFound, importProgress, importResult} from './import.js';
import type {ImportState} from './import.js';
import {live, still, stripes} from './scene.js';
import type {Answer, Scene} from './scene.js';

const STEPS = ['import', 'colors', 'search', 'block-ads', 'essentials', 'default-browser', 'finish'];
const NAMES = ['Your tabs', 'Colors', 'Search', 'Ads', 'Essentials', 'Links', 'Lift off'];
const HINTS: Record<string, string> = {
  splash: 'A few quick choices, and you lift off.',
  import: 'Start fresh or bring over data from another browser.',
  colors: 'Pick a color to make your browser feel like yours.',
  search: 'Use this search engine from the address bar.',
  'block-ads': 'Use built-in protection on sites that show intrusive or misleading ads.',
  essentials: 'Choose the sites you want at the top of every Space.',
  'default-browser': 'Make Open Desktop your default browser for links from other apps.',
  finish: 'Your Space is ready. You can change these choices in Settings.',
};
const STAGES = {
  found: 'This is what we found. Choose what to import.',
  progress: 'Keep this window open until the import ends.',
};
const FADE = 220;

const calm = matchMedia('(prefers-reduced-motion: reduce)');

// There is no browser to choose from: no list, only what to do now.
const nothing = (model: PanelModel, state?: ImportState) =>
    model.section === 'import' && !state?.stage && model.items.every(item => item.id === 'fresh');

export class Welcome {
  private model: PanelModel|undefined;
  private scene: Scene|undefined;
  private picked = new Set<number>();
  private away = false;       // the person skipped, or the last picture is over
  private over: Animation|undefined;
  private place = element('div', '', 'scene');
  private step = element('section');
  private tags = element('div', '', 'tags');
  private name = element('p', '', 'steps tag');
  private loud = true;

  constructor(private root: HTMLElement, private handler: PanelHandlerRemote) {
    this.place.ariaHidden = 'true';
    this.step.setAttribute('aria-labelledby', 'question');
    this.step.setAttribute('aria-describedby', 'hint');
    root.replaceChildren(this.place, this.step, this.tags);
    document.addEventListener('keydown', event => this.key(event));
    // The next question is there before a double click ends.
    this.step.addEventListener('click', event => {
      if (event.detail > 1 && (event.target as Element).closest('.ways')) {
        event.stopPropagation();
      }
    }, {capture: true});
    // A page makes no sound before the person touches it.
    addEventListener('pointerdown', () => this.scene?.sound(this.loud), {once: true});
    calm.addEventListener('change', () => this.scene && this.quiet());
  }

  update(model: PanelModel) {
    const before = this.model, focused = document.activeElement;
    this.model = model;
    const state: ImportState|undefined = model.section === 'import' && model.payload ? JSON.parse(model.payload) : undefined;
    if (!before) {
      this.begin(!!state?.only);
    }
    if (this.away) {
      this.leave();
      return;
    }
    const id = focused instanceof HTMLElement ? focused.dataset['id'] : undefined;
    const moved = before?.section !== model.section, stage = this.step.dataset['stage'];
    this.step.dataset['stage'] = state?.stage ?? '';
    this.step.inert = false;
    this.ask(model, state);
    this.scene?.say(this.words());
    if (moved || stage !== this.step.dataset['stage']) {
      this.step.querySelector('h1')!.focus({preventScroll: true});
      if (before && !calm.matches) {
        const forward = STEPS.indexOf(model.section) >= STEPS.indexOf(before.section) ? 1 : -1;
        this.step.querySelector('.card')?.animate(
            [{opacity: 0, translate: `${forward * 16}px 0`}, {}], {duration: 260, easing: 'cubic-bezier(.2,.84,.22,1.06)'});
      }
    } else if (id) {
      this.step.querySelector<HTMLElement>(`[data-id="${CSS.escape(id)}"]`)?.focus();
    }
    if (moved) {
      this.scene?.go(STEPS.indexOf(model.section));
    }
    if (before?.section === 'import' && moved && before.items.some(item => item.selected && item.id !== 'fresh')) {
      this.scene?.answer('air');
    }
  }

  // The import that a person opens later, from Settings, stays quiet.
  private begin(only: boolean) {
    this.root.classList.toggle('only', only);
    if (only) {
      this.quiet();
    } else {
      void this.rise();
      const sound = button('Sound', () => {
        this.loud = !this.loud;
        sound.ariaPressed = String(this.loud);
        this.scene?.sound(this.loud);
      }, 'sound tag');
      sound.ariaPressed = 'true';
      const skip = button('Skip setup', () => this.leave(), 'skip tag');
      skip.append(element('kbd', 'esc'));
      this.tags.append(this.name, sound, skip);
    }
  }

  // The balloon keeps the graphics chip busy for a while when it is new to it.
  // So the first question is on the display before that work starts.
  private async rise() {
    if (!calm.matches) {
      await nextFrame();
      await nextFrame();
    }
    if (this.away) {
      return;
    }
    this.scene = calm.matches ? undefined : live(this.place, () => this.quiet()) ?? undefined;
    if (this.scene) {
      this.scene.say(this.words());
      this.scene.go(STEPS.indexOf(this.model!.section));
    } else {
      this.quiet();
    }
  }

  private words() {
    return this.step.querySelector<HTMLElement>('.words') ?? undefined;
  }

  private quiet() {
    this.scene?.close();
    this.scene = still(this.place);
    this.root.classList.add('still');
    this.scene.say(this.words());
  }

  private ask(model: PanelModel, state?: ImportState) {
    const {handler} = this, index = STEPS.indexOf(model.section);
    this.step.className = model.section;
    this.name.replaceChildren(...(index < 0 ? [] : [element('span', `${index + 1} of ${STEPS.length}`)]), NAMES[index] ?? 'Hello');
    this.name.role = 'img';
    this.name.ariaLabel = index < 0 ? 'Hello' : `Step ${index + 1} of ${STEPS.length}: ${NAMES[index]}`;

    const question = element('h1', model.title), hint = element('p', this.hint(model, state)), words = element('div', '', 'words');
    question.id = 'question';
    question.tabIndex = -1;
    hint.id = 'hint';
    words.append(question, hint);
    const card = element('div', '', 'card');
    const back = button('Back', () => this.once(() => handler.back()), 'back tag');
    back.disabled = !model.backEnabled;
    const ways = element('div', '', 'ways');
    this.choices(model, card, state);
    if (index >= 0) {
      ways.append(back);
    }
    if (model.section === 'essentials') {
      ways.append(button('Skip', () => this.once(() => handler.advance([])), 'pass tag'));
    }
    ways.append(this.next(model, state));
    if (model.section === 'default-browser') {
      const yes = button('Set as default', () => this.once(() => {
        this.scene?.answer('weight');
        handler.activate('default');
        handler.advance([]);
      }), 'choice main');
      yes.dataset['id'] = 'default';
      ways.append(yes);
    }
    this.step.replaceChildren(words, ...(card.childElementCount ? [card] : []), ways);
  }

  private hint(model: PanelModel, state?: ImportState): string {
    if (nothing(model, state)) {
      return model.busy ? 'We are looking for your other browsers…' :
          model.message || 'We found no other browser here. You can import later in Settings.';
    }
    if (state?.stage === 'result') {
      return state.failed?.length ? 'To try again, open Settings and choose Import.' :
          state.added?.tabs || state.added?.pins ? 'Imported tabs load when you open them.' : 'The import is complete.';
    }
    return state?.stage ? STAGES[state.stage] : state?.only ? 'Choose the browser to import from.' : HINTS[model.section]!;
  }

  private choices(model: PanelModel, card: HTMLElement, state?: ImportState) {
    const {handler} = this;
    const choice = (id: string, label: string, on: boolean, run: () => void) => {
      const option = button(label, run, 'choice');
      option.dataset['id'] = id;
      option.ariaPressed = String(on);
      card.append(option);
      return option;
    };
    card.dataset['page'] = model.section;
    switch (model.section) {
      case 'import':
        if (nothing(model, state)) {
          break;
        }
        if (state?.stage === 'found') {
          importFound(state, handler, card);
        } else if (state?.stage === 'progress') {
          importProgress(state, card);
        } else if (state?.stage === 'result') {
          importResult(state, card);
        } else {
          importChoices(model, handler, card);
        }
        break;
      case 'colors':
        card.append(clothPicker(model.accent, color => {
          handler.activate(color.slice(1));
          this.scene?.dye(stripes(color));
        }));
        break;
      case 'search':
      case 'block-ads': {
        const answer: Answer = model.section === 'search' ? 'fire' : 'weight';
        for (const item of model.items) {
          choice(item.id, item.label, item.selected, () => {
            handler.activate(item.id);
            this.scene?.answer(answer);
          });
        }
        break;
      }
      case 'essentials':
        this.picked = new Set(model.items.filter(item => item.selected).map(item => Number(item.id)));
        for (const item of model.items) {
          const index = Number(item.id);
          const option = choice(item.id, item.label, item.selected, () => {
            if (!this.picked.delete(index)) {
              this.picked.add(index);
            }
            option.ariaPressed = String(this.picked.has(index));
            handler.activate(item.id);
          });
        }
        break;
    }
  }

  // The main button says when a profile will really be read.
  private next(model: PanelModel, state?: ImportState): HTMLButtonElement {
    const importing = model.section === 'import' && model.items.some(item => item.selected && item.id !== 'fresh');
    const label = model.section === 'splash' ? 'Get started' :
        state?.stage === 'found' || state?.stage === 'progress' ? 'Import' :
        importing && state?.review ? 'Continue' :
        importing && state?.only ? 'Import' :
        state?.only ? 'Done' :
        importing ? 'Import and continue' :
        nothing(model, state) && !model.busy && model.items.length ? 'Start fresh' :
        model.section === 'finish' ? 'Start browsing' :
        model.section === 'default-browser' ? 'Not now' : 'Continue';
    const next = button(label, () => this.once(() => {
      if (model.section === 'finish') {
        void this.land();
      } else {
        this.handler.advance(model.section === 'essentials' ? Array.from(this.picked) : []);
      }
    }), 'primary');
    next.disabled = model.busy || (state?.stage === 'found' && ![state.sidebar, state.bookmarks, state.history].some(part => part?.on));
    return next;
  }

  // One answer for each question: the browser sends the next one.
  private once(run: () => void) {
    if (!this.step.inert) {
      this.step.inert = true;
      this.scene?.sound(this.loud);
      run();
    }
  }

  // The browser puts everything in its place below this page and sends a
  // picture of itself. The balloon carries it, and it becomes the window.
  private async land() {
    this.root.classList.add('flight');
    const picture = this.handler.land().then(async ({image}) => {
      if (!image) {
        return undefined;
      }
      const view = new Image();
      view.src = image;
      await view.decode();
      return view;
    });
    await this.scene?.land(picture);
    if (!this.away) {
      this.leave();
    }
  }

  // Ends the setup from any step. What is not answered keeps its default. An
  // import that runs comes to its end first.
  private leave() {
    const model = this.model!, {handler} = this;
    const state: ImportState|undefined = model.section === 'import' && model.payload ? JSON.parse(model.payload) : undefined;
    this.away = true;
    this.step.inert = true;
    if (state?.stage === 'progress' || (model.busy && model.items.some(item => item.selected && item.id !== 'fresh'))) {
      this.name.textContent = 'The import has to end first…';
      return;
    }
    if (this.over) {
      return;
    }
    if (state?.stage === 'found') {
      handler.back();
    }
    if (state && (!state.stage || state.stage === 'found')) {
      handler.activate('fresh');
    }
    for (let i = STEPS.indexOf(model.section); i < STEPS.length - 1; i++) {
      handler.advance([]);
    }
    // The window gets ready below, so it is there when this page fades.
    const landed = this.root.classList.contains('flight');
    if (!landed) {
      void handler.land();
    }
    this.over = this.root.animate(
        [{opacity: 1}, {opacity: 0}], {delay: landed ? 0 : 160, duration: calm.matches ? 0 : FADE, fill: 'forwards'});
    this.over.onfinish = () => {
      handler.advance([]);
      this.scene?.close();
    };
  }

  private key(event: KeyboardEvent) {
    const {model, step} = this, target = event.target as HTMLElement;
    if (!model || event.defaultPrevented) {
      return;
    }
    if (event.key === 'Escape') {
      event.preventDefault();
      if (this.root.classList.contains('only')) {
        this.handler.dismiss();
      } else if (!this.away) {
        this.leave();
      }
    } else if (event.key === 'Enter' && !target.closest('button')) {
      event.preventDefault();
      step.querySelector<HTMLElement>('.primary:enabled')?.click();
    } else if (event.key.startsWith('Arrow') && target.matches('.choice')) {
      event.preventDefault();
      const all = Array.from(step.querySelectorAll<HTMLElement>('.choice:enabled'));
      const by = event.key === 'ArrowUp' || event.key === 'ArrowLeft' ? -1 : 1;
      all[(all.indexOf(target) + by + all.length) % all.length]!.focus();
    }
  }
}
