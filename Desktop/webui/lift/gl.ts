// A thin layer over WebGL2: programs, float targets and buffers with one owner.

type Value = number|readonly number[]|Float32Array|WebGLTexture;
export type Uniforms = Record<string, Value>;

const HEADER = `#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
`;

export class Program {
  private slots = new Map<string, {at: WebGLUniformLocation, type: number, unit: number}>();
  private handle: WebGLProgram;
  private shaders: WebGLShader[];

  constructor(private gl: WebGL2RenderingContext, private name: string, vertex: string, fragment: string) {
    this.handle = gl.createProgram();
    this.shaders = ([[gl.VERTEX_SHADER, vertex], [gl.FRAGMENT_SHADER, fragment]] as const).map(([kind, text]) => {
      const shader = gl.createShader(kind)!;
      gl.shaderSource(shader, HEADER + text);
      gl.compileShader(shader);
      gl.attachShader(this.handle, shader);
      return shader;
    });
    gl.linkProgram(this.handle);
  }

  // True when the driver has finished. Asking earlier would block the page.
  ready(parallel: KHR_parallel_shader_compile|null): boolean {
    return !parallel || this.gl.getProgramParameter(this.handle, parallel.COMPLETION_STATUS_KHR);
  }

  use(values: Uniforms): this {
    const {gl} = this;
    if (this.shaders.length) {
      this.inspect();
    }
    gl.useProgram(this.handle);
    for (const key in values) {
      const slot = this.slots.get(key);
      if (!slot) {
        continue;
      }
      const value = values[key]!;
      switch (slot.type) {
        case gl.FLOAT: gl.uniform1f(slot.at, value as number); break;
        case gl.INT: gl.uniform1i(slot.at, value as number); break;
        case gl.FLOAT_VEC2: gl.uniform2fv(slot.at, value as number[]); break;
        case gl.FLOAT_VEC3: gl.uniform3fv(slot.at, value as number[]); break;
        case gl.FLOAT_VEC4: gl.uniform4fv(slot.at, value as number[]); break;
        case gl.FLOAT_MAT4: gl.uniformMatrix4fv(slot.at, false, value as number[]); break;
        case gl.SAMPLER_2D:
          gl.activeTexture(gl.TEXTURE0 + slot.unit);
          gl.bindTexture(gl.TEXTURE_2D, value as WebGLTexture);
          break;
      }
    }
    return this;
  }

  dispose() {
    this.gl.deleteProgram(this.handle);
  }

  private inspect() {
    const {gl, handle} = this;
    if (!gl.getProgramParameter(handle, gl.LINK_STATUS)) {
      const log = this.shaders.map(s => gl.getShaderInfoLog(s)).join('\n') || gl.getProgramInfoLog(handle);
      throw new Error(`${this.name}: ${log}`);
    }
    this.shaders.forEach(s => gl.deleteShader(s));
    this.shaders = [];
    gl.useProgram(handle);
    let unit = 0;
    for (let i = 0; i < gl.getProgramParameter(handle, gl.ACTIVE_UNIFORMS); i++) {
      const info = gl.getActiveUniform(handle, i)!;
      const at = gl.getUniformLocation(handle, info.name)!;
      const slot = {at, type: info.type, unit: info.type === gl.SAMPLER_2D ? unit++ : 0};
      if (info.type === gl.SAMPLER_2D) {
        gl.uniform1i(at, slot.unit);
      }
      this.slots.set(info.name.replace('[0]', ''), slot);
    }
  }
}

export interface Target {
  texture: WebGLTexture;
  frame: WebGLFramebuffer;
  width: number;
  height: number;
}

export interface Grid {
  array: WebGLVertexArrayObject;
  count: number;
}

export const nextFrame = () => new Promise(requestAnimationFrame);

export class Device {
  readonly parallel;
  private textures: WebGLTexture[] = [];
  private frames: WebGLFramebuffer[] = [];
  private depths: WebGLRenderbuffer[] = [];
  private buffers: WebGLBuffer[] = [];
  private arrays: WebGLVertexArrayObject[] = [];
  private programs: Program[] = [];
  private empty: WebGLVertexArrayObject;

  constructor(readonly gl: WebGL2RenderingContext) {
    this.parallel = gl.getExtension('KHR_parallel_shader_compile');
    this.empty = gl.createVertexArray();
    this.arrays.push(this.empty);
  }

  program(name: string, vertex: string, fragment: string): Program {
    const program = new Program(this.gl, name, vertex, fragment);
    this.programs.push(program);
    return program;
  }

  texture(width: number, height: number, format: number, filter: number, wrap: number, data?: Float32Array, levels = 99): WebGLTexture {
    const {gl} = this;
    const texture = gl.createTexture();
    this.textures.push(texture);
    gl.bindTexture(gl.TEXTURE_2D, texture);
    const mips = filter === gl.LINEAR_MIPMAP_LINEAR ? Math.min(levels, Math.floor(Math.log2(Math.max(width, height))) + 1) : 1;
    gl.texStorage2D(gl.TEXTURE_2D, mips, format, width, height);
    if (data) {
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, width, height, gl.RGBA, gl.FLOAT, data);
    }
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, filter);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, filter === gl.NEAREST ? gl.NEAREST : gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, wrap);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, wrap);
    return texture;
  }

  target(width: number, height: number, format: number, filter: number, wrap: number, depth = false, levels?: number): Target {
    const {gl} = this;
    const texture = this.texture(width, height, format, filter, wrap, undefined, levels);
    const frame = gl.createFramebuffer();
    this.frames.push(frame);
    gl.bindFramebuffer(gl.FRAMEBUFFER, frame);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, texture, 0);
    if (depth) {
      const buffer = gl.createRenderbuffer();
      this.depths.push(buffer);
      gl.bindRenderbuffer(gl.RENDERBUFFER, buffer);
      gl.renderbufferStorage(gl.RENDERBUFFER, gl.DEPTH_COMPONENT24, width, height);
      gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.RENDERBUFFER, buffer);
    }
    return {texture, frame, width, height};
  }

  mips(texture: WebGLTexture) {
    this.gl.bindTexture(this.gl.TEXTURE_2D, texture);
    this.gl.generateMipmap(this.gl.TEXTURE_2D);
  }

  picture(source: TexImageSource, width: number, height: number): WebGLTexture {
    const {gl} = this;
    const texture = this.texture(width, height, gl.RGBA8, gl.LINEAR_MIPMAP_LINEAR, gl.CLAMP_TO_EDGE);
    gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, width, height, gl.RGBA, gl.UNSIGNED_BYTE, source);
    gl.generateMipmap(gl.TEXTURE_2D);
    return texture;
  }

  // A soft target that follows the size of the page.
  smaller(target: Target|undefined, width: number, height: number): Target {
    const {gl} = this;
    [width, height] = [Math.ceil(width), Math.ceil(height)];
    if (target?.width === width && target.height === height) {
      return target;
    }
    if (target) {
      this.release(target);
    }
    return this.target(width, height, gl.RGBA16F, gl.LINEAR, gl.CLAMP_TO_EDGE);
  }

  drop(texture: WebGLTexture) {
    this.gl.deleteTexture(texture);
    this.textures = this.textures.filter(t => t !== texture);
  }

  release(target: Target) {
    this.drop(target.texture);
    this.gl.deleteFramebuffer(target.frame);
    this.frames = this.frames.filter(f => f !== target.frame);
  }

  // A sheet of columns x rows quads. The shader finds its place from aCell.
  grid(columns: number, rows: number): Grid {
    const cells = new Uint16Array((columns + 1) * (rows + 1) * 2);
    for (let j = 0, at = 0; j <= rows; j++) {
      for (let i = 0; i <= columns; i++) {
        cells[at++] = i;
        cells[at++] = j;
      }
    }
    const index = new Uint32Array(columns * rows * 6);
    for (let j = 0, at = 0; j < rows; j++) {
      for (let i = 0; i < columns; i++) {
        const a = j * (columns + 1) + i, b = a + columns + 1;
        index.set([a, a + 1, b + 1, a, b + 1, b], at);
        at += 6;
      }
    }
    const {gl} = this;
    const array = gl.createVertexArray();
    this.arrays.push(array);
    gl.bindVertexArray(array);
    for (const [kind, data] of [[gl.ARRAY_BUFFER, cells], [gl.ELEMENT_ARRAY_BUFFER, index]] as const) {
      const buffer = gl.createBuffer();
      this.buffers.push(buffer);
      gl.bindBuffer(kind, buffer);
      gl.bufferData(kind, data, gl.STATIC_DRAW);
    }
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 2, gl.UNSIGNED_SHORT, false, 0, 0);
    gl.bindVertexArray(null);
    return {array, count: index.length};
  }

  into(target: Target|null, width = target!.width, height = target!.height) {
    this.gl.bindFramebuffer(this.gl.FRAMEBUFFER, target?.frame ?? null);
    this.gl.viewport(0, 0, width, height);
  }

  draw(grid: Grid, copies = 1) {
    this.gl.bindVertexArray(grid.array);
    this.gl.drawElementsInstanced(this.gl.TRIANGLES, grid.count, this.gl.UNSIGNED_INT, 0, copies);
  }

  // One triangle over the whole target, for passes that only compute pixels.
  fill() {
    this.gl.bindVertexArray(this.empty);
    this.gl.drawArrays(this.gl.TRIANGLES, 0, 3);
  }

  ready(): boolean {
    return this.programs.every(p => p.ready(this.parallel));
  }

  // The drawing is done, and the browser had two frames to bring it out.
  async drawn() {
    const {gl} = this;
    const mark = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0)!;
    do {
      await nextFrame();
    } while (gl.clientWaitSync(mark, 0, 0) === gl.TIMEOUT_EXPIRED);
    gl.deleteSync(mark);
    await nextFrame();
    await nextFrame();
  }

  dispose() {
    const {gl} = this;
    this.programs.forEach(p => p.dispose());
    this.textures.forEach(t => gl.deleteTexture(t));
    this.frames.forEach(f => gl.deleteFramebuffer(f));
    this.depths.forEach(d => gl.deleteRenderbuffer(d));
    this.buffers.forEach(b => gl.deleteBuffer(b));
    this.arrays.forEach(a => gl.deleteVertexArray(a));
    gl.getExtension('WEBGL_lose_context')!.loseContext();
  }
}

export const FULL = `
out vec2 vAt;
void main() {
  vAt = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  gl_Position = vec4(vAt * 2. - 1., 0., 1.);
}`;
