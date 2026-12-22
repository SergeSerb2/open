// A miss from favicon2 returns no bytes. Keep the page glyph until a real
// image loads, even if the tab navigates while the request is in flight.
const requests = new WeakMap<HTMLElement, HTMLImageElement>();

export function setIcon(icon: HTMLElement, url: string|null): void {
  if (url && requests.get(icon)?.dataset['source'] === url) {
    return;
  }
  requests.delete(icon);
  const paint = (src: string|null) => {
    icon.toggleAttribute('blank', !src);
    icon.style.backgroundImage = src ? `url(${JSON.stringify(src)})` : '';
    if (icon.dataset['open'] === 'tab-icon') {
      icon.closest<HTMLElement>('[data-open=tab]')?.style.setProperty(
          '--open-essential-icon', icon.style.backgroundImage);
    }
  };
  if (!url?.startsWith('chrome://favicon2/')) {
    paint(url);
    return;
  }
  paint(null);
  const image = new Image();
  requests.set(icon, image);
  image.dataset['source'] = url;
  image.onload = () => {
    if (requests.get(icon) === image) {
      paint(image.currentSrc);
    }
  };
  // Blink reselects the candidate when a window changes displays.
  image.srcset = [1, 1.25, 1.5, 2, 3].map(scale =>
    `${url}&scaleFactor=${scale}x ${scale}x`).join(', ');
}
