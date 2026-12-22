// "Open basics": the first page after the setup, and a page to come back to.
// Five things to try. The browser knows when one of them happened, wherever the
// person did it.

import {button, element} from '../overlays/elements.js';
import '../welcome/face.js';

import {balloon, keys, wear} from './draw.js';
import type {Basics, Move} from './model.js';
import {rope} from './rope.js';
import {seam, view} from './views.js';

const MOVES: Array<[Move, string, string]> = [
  ['bar', 'Go anywhere', 'Type a site, a search or the name of an open tab.'],
  ['space', 'Change your Space', 'Every Space has its own tabs and its own color.'],
  ['peek', 'Peek at a link', 'Look at a page without leaving this one. Esc closes it.'],
  ['split', 'Two pages at once', 'Put a second tab next to the one you are reading.'],
  ['compact', 'Hide the sidebar', 'The page gets the whole window.'],
];
const ALONE = ['Make a second Space', 'It has its own tabs and its own color.', ' This takes you there:'] as const;
const BACK = [' The same keys bring it back.', ' Click here again to bring it back.'] as const;
const FILM = 3400;   // milliseconds of the longest small film

export class Moves {
  private sails = new Map<Move, HTMLElement>();
  private calm = matchMedia('(prefers-reduced-motion: reduce)');
  private touring = false;
  private quiet = false;

  constructor(private root: HTMLElement, private attempt: (move: Move) => void) {
    wear(null);
    this.build();
  }

  update(model: Basics) {
    wear(model.theme);
    this.quiet = model.quiet;
    for (const [move, sail] of this.sails) {
      const alone = move === 'space' && model.spaces < 2, [, title, text] = MOVES.find(([id]) => id === move)!, caps = model.keys[move];
      sail.querySelector('h2 button')!.textContent = alone ? ALONE[0] : title;
      // The words must be true without a shortcut, too.
      const more = move === 'compact' ? BACK[caps.length ? 0 : 1] : '';
      sail.querySelector('p')!.textContent = alone ? ALONE[1] + (caps.length ? ALONE[2] : '') : text + more;
      sail.querySelector('.keys')!.replaceWith(keys(caps));
      this.mark(sail, model.done.includes(move));
    }
  }

  private build() {
    const hello = element('header'), list = element('ol');
    const title = element('h1', 'Hello from up here.');
    hello.append(title, element('p', 'Five small moves that are worth knowing. This page stays in your sidebar, so there is no hurry.'));
    for (const [move, name, about] of MOVES) {
      const item = element('li'), sail = element('div', '', 'sail'), text = element('div', '', 'text'), heading = element('h2');
      heading.append(button(name, () => this.attempt(move)));
      sail.append(view(move), seam());
      text.append(heading, keys([]), element('p', about));
      item.append(sail, balloon(), text);
      const play = () => this.play(item);
      item.addEventListener('pointerenter', play);
      heading.addEventListener('focusin', play);
      // The whole sail is the button.
      sail.addEventListener('click', () => heading.querySelector('button')!.click());
      list.append(item);
      this.sails.set(move, item);
    }
    this.root.replaceChildren(hello, list);
    rope(this.root, Array.from(list.querySelectorAll<HTMLElement>('.sail')));
    // The first look goes once along the rope. It starts with the first hand on
    // the page, so it is not over before the person is here.
    addEventListener('pointermove', () => void this.tour(), {once: true});
  }

  private async tour() {
    this.touring = true;
    for (const sail of this.sails.values()) {
      if (!this.touring || this.quiet || document.hidden) {
        return;
      }
      this.show(sail);
      await new Promise(resolve => setTimeout(resolve, FILM * .62));
    }
  }

  private play(sail: HTMLElement) {
    this.touring = false;
    this.show(sail);
  }

  private show(sail: HTMLElement) {
    if (this.calm.matches || sail.classList.contains('play')) {
      return;
    }
    sail.classList.add('play');
    setTimeout(() => sail.classList.remove('play'), FILM);
  }

  private mark(sail: HTMLElement, done: boolean) {
    const before = sail.dataset['done'];
    sail.dataset['done'] = String(done);
    sail.querySelector('h2 button')!.ariaDescription = done ? 'Done' : '';
    if (done && before === 'false' && !this.calm.matches) {
      const cheer = () => {
        sail.classList.add('fresh');
        setTimeout(() => sail.classList.remove('fresh'), 2600);
      };
      // Most moves lead away from this page. The balloon waits for the person.
      if (document.hidden) {
        document.addEventListener('visibilitychange', cheer, {once: true});
      } else {
        cheer();
      }
    }
  }
}
