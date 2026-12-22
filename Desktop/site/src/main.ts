// What the page does beyond its text: the flight, the rope, the cloths, sound.

import type {Sound} from '../../webui/lift/sound.js';
import type {Stage} from './stage.js';

declare const SAIL: Record<'tabs'|'split'|'peek'|'compact'|'land', string>;

const root = document.documentElement, $ = <T extends Element>(selector: string) => document.querySelector<T>(selector)!;
const canvas = $<HTMLCanvasElement>('#scene'), sections = [...document.querySelectorAll<HTMLElement>('main > section')];
const words = sections.map(section => section.querySelector<HTMLElement>('.words')), links = [...document.querySelectorAll<HTMLAnchorElement>('.rope a')];

const CLOTHS: Record<string, string[]> = {
  Morning: ['#1488c9', '#ffb52b', '#fff3dc', '#2a4aa0', '#e23b2e', '#1fa67a', '#fff3dc', '#ff6a1f'],
  Evening: ['#0f8f8c', '#fff3dc', '#5a48b8', '#fff3dc', '#0f8f8c', '#ffb52b', '#fff3dc', '#5a48b8'],
  Orchard: ['#c8d64a', '#fff3dc', '#2f7d4f', '#f26b5b', '#fff3dc', '#2f7d4f', '#ffd98a', '#f26b5b'],
  Harbor: ['#0d3b66', '#fff3dc', '#5fb3ce', '#fff3dc', '#e4572e', '#fff3dc', '#5fb3ce', '#0d3b66'],
};

const climb = $<HTMLElement>('.climb');

let stage: Stage|undefined, sound: Sound|undefined, shown = -1, outside: boolean|undefined, landed: boolean|undefined;

function mark(index: number) {
  if (index !== shown) {
    links[shown]?.removeAttribute('aria-current');
    links[index]?.setAttribute('aria-current', 'true');
    shown = index;
  }
}

// The words of a section are clear while they rest, and fade on their way.
function fade() {
  const tall = innerHeight;
  words.forEach((element, i) => {
    if (!element) {
      return;
    }
    const box = sections[i]!.getBoundingClientRect(), off = box.top > 0 ? box.top / tall : Math.max(0, tall - box.bottom) / tall;
    const clear = i || box.top <= 0 ? Math.max(0, Math.min(1, 1.25 - off * 2.6)) : 1, now = clear.toFixed(3);
    if (element.style.opacity !== now) {
      element.style.opacity = now;
    }
  });
}

function moved(place: number) {
  climb.style.translate = `0 ${(-place / 9 * 100).toFixed(2)}%`;
  mark(Math.round(place));
  if (outside !== place > 1.52) {
    outside = place > 1.52;
    root.classList.toggle('outside', outside);
  }
  if (landed !== place > 8.985) {
    landed = place > 8.985;
    root.classList.toggle('landed', landed);
  }
  fade();
  if (sound && stage) {
    sound.follow(stage.lift.weather, stage.lift.time, 0);
  }
}

function grounded() {
  root.classList.remove('flying', 'ready', 'outside', 'landed');
  words.forEach(element => element?.style.removeProperty('opacity'));
  canvas.remove();
  $<HTMLElement>('.tools').hidden = true;
  $<HTMLElement>('.cloths').hidden = true;
  const seen = new IntersectionObserver(entries => entries.forEach(entry => {
    if (entry.isIntersecting) {
      const index = sections.indexOf(entry.target as HTMLElement);
      mark(index);
      root.classList.toggle('outside', index > 1);
      climb.style.translate = `0 ${-index / 9 * 100}%`;
    }
  }), {rootMargin: '-50% 0px'});
  sections.forEach(section => seen.observe(section));
}

function controls(live: Stage) {
  const cloths = $<HTMLElement>('.cloths');
  for (const [name, colors] of Object.entries(CLOTHS)) {
    const label = document.createElement('label'), input = document.createElement('input');
    input.type = 'radio';
    input.name = 'cloth';
    input.checked = name === 'Morning';
    input.setAttribute('aria-label', name);
    input.addEventListener('change', () => {
      live.lift.dye(colors);
      live.wake();
    });
    label.append(input, ...colors.slice(0, 5).map(color => {
      const stripe = document.createElement('i');
      stripe.style.background = color;
      return stripe;
    }));
    cloths.append(label);
  }
  cloths.hidden = false;
  $<HTMLElement>('.tools').hidden = false;

  const motion = $<HTMLButtonElement>('#motion');
  motion.addEventListener('click', () => {
    const still = motion.getAttribute('aria-pressed') !== 'true';
    motion.setAttribute('aria-pressed', String(still));
    live.hold(still);
  });
  const speaker = $<HTMLButtonElement>('#sound');
  speaker.addEventListener('click', async () => {
    const on = speaker.getAttribute('aria-pressed') !== 'true';
    speaker.setAttribute('aria-pressed', String(on));
    sound ??= new (await import('../../webui/lift/sound.js')).Sound(new AudioContext());
    sound.play(on);
  });
}

// A real display chip, float pictures, and no slow stand-in for either.
function capable(): boolean {
  const gl = document.createElement('canvas').getContext('webgl2', {failIfMajorPerformanceCaveat: true});
  const able = !!gl?.getExtension('EXT_color_buffer_float');
  gl?.getExtension('WEBGL_lose_context')?.loseContext();
  return able;
}

async function fly() {
  // The text and the button come first.
  await document.fonts.ready;
  await new Promise(requestAnimationFrame);
  await new Promise(done => setTimeout(done));
  if (!capable()) {
    grounded();
    return;
  }
  const {Stage} = await import('./stage.js');
  const wide = matchMedia('(min-width: 900px)').matches;
  stage = new Stage({
    canvas, sections, window: $('.window'), moved, failed: grounded,
    pictures: [SAIL.tabs, SAIL.split, SAIL.peek, SAIL.compact, wide ? SAIL.land : SAIL.tabs],
  });
  await stage.begin();
  root.classList.add('ready');
  controls(stage);
}

if (root.classList.contains('flying')) {
  addEventListener('scroll', () => root.classList.contains('ready') || root.classList.contains('flying') && fade(), {passive: true});
  fly().catch(error => {
    console.error(error);
    grounded();
  });
} else {
  grounded();
}
