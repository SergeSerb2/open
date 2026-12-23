// The film draws with the shaders of the app and changes a few lines in them.
// If the app changes such a line, the build of the film stops here.
export function patch(shader: string, ...changes: Array<[from: string, to: string]>): string {
  for (const [from, to] of changes) {
    if (!shader.includes(from)) {
      throw new Error(`The shader of the app has no "${from}" any more.`);
    }
    shader = shader.replace(from, () => to);
  }
  return shader;
}
