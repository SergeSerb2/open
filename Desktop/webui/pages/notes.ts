// "What's new": a flight with one stop for each change, and then the same
// changes as a plain list. The words come from the release content file.

import {clamp} from '../lift/math.js';
import {button, element} from '../overlays/elements.js';
import type {SpaceTheme} from '../sidebar/model.js';
import '../welcome/face.js';

import {balloon, keys, shape, wear} from './draw.js';
import type {Change, Kind, Release} from './model.js';
import {banner, poster, ready, sewn} from './poster.js';
import {rope} from './rope.js';
import {Stage} from './stage.js';

const KINDS: Record<Kind, string> = {new: 'New', better: 'Better', fixed: 'Fixed'};
const MOST = 6;          // stops for single changes; the list has all of them
const RELEASES = 'https://github.com/SergeSerb2/open/releases';
const HOLD = .38;        // the part of a stop where the eye rests

const day = (date: string) => new Date(`${date}T12:00`).toLocaleDateString('en', {day: 'numeric', month: 'long', year: 'numeric'});

// The changes that get a stop. All repairs share the last one.
function stops({changes}: Release): Change[] {
  const repairs = changes.filter(({kind}) => kind === 'fixed'), seen = changes.filter(({kind}) => kind !== 'fixed').slice(0, MOST);
  if (repairs.length > 1) {
    return [...seen, {kind: 'fixed', title: `And ${repairs.length} repairs`, text: 'The best repairs are the ones you never notice. All of them are in the list below.'}];
  }
  return [...seen, ...repairs];
}

export class Notes {
  private sections: HTMLElement[] = [];
  private knots: HTMLButtonElement[] = [];
  private climber = element('div', '', 'climber');
  private next = button('', () => this.go(this.at() + 1), 'burner');
  private label = element('span');
  private list = element('section', '', 'list');
  private stage: Stage|undefined;
  private scene = element('div', '', 'scene');
  private pictures: HTMLCanvasElement[] = [];
  private version = '';
  private quiet = false;
  private tired = false;      // no graphics card, or a slow one
  private calm = matchMedia('(prefers-reduced-motion: reduce)');
  private dark = matchMedia('(prefers-color-scheme: dark)');

  constructor(private root: HTMLElement) {}

  // The cloth of the Space, and whether the computer saves energy.
  update(theme: SpaceTheme|null, quiet: boolean) {
    wear(theme);
    this.quiet = quiet;
    this.settle();
  }

  // The newest release first. The flight shows the last one with something new;
  // small repairs after it are in the list.
  async show(releases: readonly Release[]) {
    const release = releases.find(({kind}) => kind === 'feature') ?? releases[0];
    if (!release) {
      this.empty();
      return;
    }
    const changes = stops(release);
    this.version = release.version;
    document.title = `What’s new in Open ${release.version}`;
    const cover = element('section', '', 'stop cover');
    const words = this.card(release.title, release.summary, 'h1'), when = element('p', '', 'when');
    when.append(element('b', `Open ${release.version}`), ` ${day(release.date)}`);
    words.prepend(when);
    cover.append(words);
    this.sections = [cover, ...changes.map(change => {
      const stop = element('section', '', 'stop'), card = this.card(change.title, change.text ?? '', 'h2');
      card.prepend(element('p', KINDS[change.kind], `kind ${change.kind}`));
      card.classList.toggle('bare', !change.text);
      stop.append(card);
      return stop;
    })];
    this.fill(release, releases.filter(other => other !== release));
    const way = element('nav'), line = shape('svg', {'aria-hidden': 'true', class: 'line'}, shape('line', {x1: '50%', x2: '50%', y1: 0, y2: '100%'}), shape('line', {class: 'twist', x1: '50%', x2: '50%', y1: 0, y2: '100%'}));
    way.ariaLabel = 'Stops of the flight';
    this.knots = [`Open ${release.version}`, ...changes.map(({title}) => title), 'The plain list'].map((name, i) => {
      const knot = button('', () => this.go(i), 'knot');
      knot.append(element('span', name));
      return knot;
    });
    this.climber.append(balloon());
    way.append(line, ...this.knots, this.climber);
    const flame = shape('svg', {viewBox: '0 0 20 26', 'aria-hidden': 'true'},
      shape('path', {class: 'outer', d: 'M10 1C11 7 18 10 18 17.500A8 8 0 0 1 2 17.500C2 13 5 12 5.5 8 8 9 10 6 10 1Z'}),
      shape('path', {class: 'inner', d: 'M10 12C10.5 15 13.5 16 13.5 19.500A3.5 3.5 0 0 1 6.5 19.500C6.5 17 9.5 15.5 10 12Z'}));
    this.next.append(flame, this.label, keys(['Space']));
    this.root.replaceChildren(this.scene, ...this.sections, way, this.next, this.list);
    document.addEventListener('keydown', event => this.key(event));
    addEventListener('scroll', () => this.moved(), {passive: true});
    addEventListener('resize', () => this.moved());
    this.moved();

    await ready();
    this.pictures = [banner(release.version), ...changes.map(({title}, i) => poster(title, i))];
    this.pictures.forEach((picture, i) => {
      const sail = element('div', '', 'sail');
      picture.ariaHidden = 'true';
      sail.append(picture);
      this.sections[i]!.prepend(sail);
    });
    for (const section of this.sections) {
      rope(section, Array.from(section.querySelectorAll<HTMLElement>('.sail')));
    }
    this.settle();
    this.calm.addEventListener('change', () => this.settle());
    // Nothing is drawn or built before somebody looks at the tab.
    document.addEventListener('visibilitychange', () => this.settle());
  }

  // Only the address of the page leads here: a menu opens the web instead.
  private empty() {
    const cover = element('section', '', 'stop cover'), words = this.card('No notes in this version', 'All releases are on the web.', 'h1');
    const link = element('a', 'See all releases');
    link.href = RELEASES;
    words.append(link);
    cover.append(words);
    this.root.classList.add('still');
    this.root.replaceChildren(this.scene, cover);
  }

  // Either the flight, or still pictures: then each poster hangs on a rope in
  // front of the sky. The person keeps the place on the way.
  private settle() {
    if (!this.pictures.length) {
      return;
    }
    const still = this.calm.matches || this.quiet || this.tired;
    if (still !== this.root.classList.contains('still')) {
      const stop = this.at();
      this.root.classList.toggle('still', still);
      scrollTo({top: this.top(stop), behavior: 'instant'});
    }
    if (still) {
      this.stage?.close();
      this.stage = undefined;
    } else if (!this.stage && !document.hidden) {
      this.fly();
    }
  }

  private fly() {
    const canvas = element('canvas'), stop = () => {
      this.tired = true;
      this.settle();
    };
    canvas.ariaHidden = 'true';
    this.scene.replaceChildren(canvas);
    try {
      this.stage = new Stage(canvas, {
        pictures: this.pictures, greeting: sewn(this.version), night: this.dark.matches, goal: () => this.place(),
        covered: () => this.list.getBoundingClientRect().top <= 0, failed: stop,
      });
      void this.stage.begin();
    } catch {
      stop();
    }
  }

  private card(title: string, text: string, level: 'h1'|'h2') {
    const card = element('div', '', 'card');
    card.append(element(level, title), ...(text ? [element('p', text)] : []));
    return card;
  }

  private fill(release: Release, before: readonly Release[]) {
    const inside = (changes: readonly Change[]) => (['new', 'better', 'fixed'] as const).flatMap(kind => {
      const found = changes.filter(change => change.kind === kind);
      if (!found.length) {
        return [];
      }
      const part = element('div', '', 'part'), list = element('ul'), head = element('h3', KINDS[kind], `kind ${kind}`);
      list.append(...found.map(({title, text}) => {
        const item = element('li');
        item.append(element('b', title), ...(text ? [element('p', text)] : []));
        return item;
      }));
      part.append(head, list);
      return [part];
    });
    const parts = element('div', '', 'parts');
    parts.append(...inside(release.changes));
    this.list.append(element('h2', 'The plain list'), element('p', `Open ${release.version}, ${day(release.date)}`, 'when'), parts);
    rope(this.list, Array.from(parts.children) as HTMLElement[]);
    for (const {version, date, title, changes} of before) {
      const older = element('details'), summary = element('summary'), all = element('div', '', 'parts');
      summary.append(element('b', `Open ${version}`), ` ${title}, ${day(date)}`);
      all.append(...inside(changes));
      older.append(summary, all);
      this.list.append(older);
    }
  }

  // Where the person is: 0 is the cover, 1 the first change. The eye rests for a
  // part of each stop, and it travels while the words change.
  private place(): number {
    const tall = this.sections[0]!.offsetHeight, x = clamp(scrollY / tall, 0, this.sections.length - 1), i = Math.floor(x);
    return i + clamp((x - i - HOLD) / (1 - HOLD));
  }

  private at() {
    return Math.min(this.knots.length - 1, Math.round(scrollY / this.sections[0]!.offsetHeight));
  }

  private top(stop: number) {
    return (this.sections[stop] ?? this.list).offsetTop;
  }

  private go(stop: number) {
    this.stage?.fire();
    scrollTo({top: this.top(clamp(stop, 0, this.knots.length - 1)), behavior: this.calm.matches ? 'instant' : 'smooth'});
  }

  private moved() {
    const now = this.at(), end = this.knots.length - 1, part = Math.min(1, scrollY / this.list.offsetTop);
    this.knots.forEach((knot, i) => knot.ariaCurrent = i === now ? 'step' : null);
    this.climber.style.setProperty('--up', String(part));
    this.label.textContent = now === 0 ? 'Lift off' : now >= end - 1 ? 'The plain list' : 'Next stop';
    const listed = this.list.getBoundingClientRect().top < innerHeight * .6;
    this.next.inert = listed;
    this.root.classList.toggle('listed', listed);
  }

  private key(event: KeyboardEvent) {
    if (event.defaultPrevented || event.metaKey || event.ctrlKey || event.altKey || this.root.classList.contains('listed')) {
      return;
    }
    const pressed = event.target instanceof Element && event.target.closest('button, summary');
    const back = event.key === 'ArrowUp' || event.key === 'PageUp' || (event.key === ' ' && event.shiftKey);
    const on = event.key === 'ArrowDown' || event.key === 'PageDown' || (event.key === ' ' && !event.shiftKey);
    if ((back || on) && !(event.key === ' ' && pressed)) {
      event.preventDefault();
      this.go(this.at() + (back ? -1 : 1));
    }
  }
}
