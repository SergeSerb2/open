import type {SolidRect} from '../overlays.mojom-webui.js';

export function watchSurface(selector: string, handler: {setSolidRects(rects: SolidRect[]): void}) {
  const scheme = matchMedia('(prefers-color-scheme: dark)');
  function theme() {
    document.documentElement.setAttribute('scheme', scheme.matches ? 'dark' : 'light');
  }
  theme();
  scheme.addEventListener('change', theme);

  let pending = false;
  function measure() {
    pending = false;
    const rects = Array.from(document.querySelectorAll<HTMLElement>(selector))
        .filter(node => node.checkVisibility({visibilityProperty: true}))
        .map(node => {
          const {x, y, width, height} = node.getBoundingClientRect();
          return {x, y, width, height};
        });
    handler.setSolidRects(rects);
    // Track transforms during the spring, then go idle.
    if (document.getAnimations().some(a => a.playState === 'running' &&
        a.effect!.getComputedTiming().iterations !== Infinity)) {
      schedule();
    }
  }
  function schedule() {
    if (!pending) {
      pending = true;
      requestAnimationFrame(measure);
    }
  }
  window.addEventListener('resize', schedule);
  // Popover visibility changes without a DOM mutation. Toggle doesn't bubble.
  document.addEventListener('toggle', schedule, true);
  document.addEventListener('transitionrun', schedule);
  document.addEventListener('animationstart', schedule);
  new MutationObserver(schedule).observe(document.body, {
    subtree: true, childList: true, attributes: true,
  });
  schedule();
}
