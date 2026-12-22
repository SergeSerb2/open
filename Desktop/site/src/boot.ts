// Runs before the first paint. With "flying" the live scene is the picture
// behind the page. Without it every section shows its own still picture.
if ('WebGL2RenderingContext' in window && !matchMedia('(prefers-reduced-motion: reduce)').matches) {
  document.documentElement.classList.add('flying');
}
