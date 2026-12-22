// The sound of the scene, made here from noise and a few tones: fan, cloth,
// rope, burner and wind. It follows the same weather as the picture.

import {noise, smooth} from './math.js';
import type {Weather} from './scene.js';

export class Sound {
  private levels: Record<'fan'|'hum'|'cloth'|'crisp'|'burner'|'roar'|'wind'|'high'|'hand', GainNode>;
  private tones: OscillatorNode[] = [];
  private noises: AudioBufferSourceNode[] = [];
  private master: GainNode;
  private room: BiquadFilterNode;
  private echo: GainNode;
  private windTone: BiquadFilterNode;
  private bus: AudioNode;
  private random = noise(11);
  private creak = 3;
  private flap = 0;
  private last = -1;

  constructor(readonly context: BaseAudioContext) {
    const c = context;
    this.master = new GainNode(c, {gain: 0});
    this.room = new BiquadFilterNode(c, {type: 'lowpass', frequency: 1800, Q: .3});
    this.echo = new GainNode(c, {gain: .5});
    const soft = new DynamicsCompressorNode(c, {threshold: -18, ratio: 3, attack: .01, release: .3});
    const hall = new ConvolverNode(c, {buffer: this.tail(1.5)});
    this.bus = this.room;
    this.room.connect(soft);
    this.room.connect(this.echo).connect(hall).connect(soft);
    soft.connect(this.master).connect(c.destination);

    const air = this.air(5);
    const layer = (type: BiquadFilterType, frequency: number, Q: number, rate = 1) => {
      const source = new AudioBufferSourceNode(c, {buffer: air, loop: true, playbackRate: rate});
      const filter = new BiquadFilterNode(c, {type, frequency, Q});
      const level = new GainNode(c, {gain: 0});
      source.connect(filter).connect(level).connect(this.bus);
      source.start(0, this.random() * 4);
      this.noises.push(source);
      return {level, filter};
    };
    const wind = layer('bandpass', 380, .9, .8);
    this.windTone = wind.filter;
    const hum = new GainNode(c, {gain: 0});
    const dull = new BiquadFilterNode(c, {type: 'lowpass', frequency: 260});
    for (const [frequency, gain] of [[46, .5], [92.6, .32], [139, .12]] as const) {
      const tone = new OscillatorNode(c, {type: 'sawtooth', frequency});
      tone.connect(new GainNode(c, {gain})).connect(dull);
      tone.start();
      this.tones.push(tone);
    }
    dull.connect(hum).connect(this.bus);
    this.levels = {
      hum, wind: wind.level,
      fan: layer('bandpass', 240, .5).level,
      cloth: layer('bandpass', 760, .7, .7).level,
      crisp: layer('highpass', 3200, .5).level,
      burner: layer('lowpass', 620, .4, .6).level,
      roar: layer('bandpass', 1500, .4).level,
      high: layer('bandpass', 1300, 1.6, .9).level,
      hand: layer('bandpass', 2400, .6, 1.1).level,
    };
  }

  // Quiet at first: the level grows over two seconds.
  play(on: boolean, at = this.context.currentTime) {
    this.master.gain.setTargetAtTime(on ? 1.5 : 0, at, on ? .7 : .08);
  }

  // Call it for each frame, or ahead of time for a film. hand is 0 to 1.
  follow(w: Weather, time: number, hand: number, at = this.context.currentTime) {
    // The ear needs less than the eye: 25 changes in a second.
    if (at - this.last < .04) {
      return;
    }
    this.last = at;
    const {levels: l} = this;
    const to = (level: GainNode, value: number, soon = .08) => level.gain.setTargetAtTime(value, at, soon);
    const inside = w.outside ? 0 : 1 - .7 * smooth(.5, 1, w.opened);
    const edge = w.fan * smooth(0, 1, 1 - Math.abs(w.front - 11) / 14);
    const gust = .5 + .5 * Math.sin(time * 5.1 + Math.sin(time * 1.3) * 1.7);
    to(l.fan, w.fan * .34);
    to(l.hum, w.fan * .10);
    this.tones.forEach((tone, i) => tone.frequency.setTargetAtTime([46, 92.6, 139][i]! * (.35 + .65 * Math.min(1, w.fan * 1.6)), at, .15));
    to(l.cloth, inside * (.02 + edge * gust * .62 + w.fan * gust * .07));
    to(l.crisp, inside * (edge * gust * gust * .16) + (w.outside ? w.wind * gust * gust * .035 * (1 - w.calm) : 0), .03);
    to(l.burner, w.flame * .20, w.flame > .5 ? .05 : .22);
    to(l.roar, w.flame * .06, w.flame > .5 ? .04 : .18);
    to(l.wind, (w.outside ? .32 * (.35 + .65 * w.wind) * (1 - .8 * w.calm) : .035) * (.7 + .5 * gust), .3);
    to(l.high, (w.outside ? .05 * w.wind : 0) * gust, .4);
    to(l.hand, hand * .20, .05);
    this.windTone.frequency.setTargetAtTime(300 + 260 * Math.sin(time * .37) ** 2, at, .5);
    this.room.frequency.setTargetAtTime(inside > .5 ? 2400 + 2200 * w.dawn : 11000, at, .25);
    to(this.echo, inside * .55 + .05, .3);
    if (time > this.creak && (w.outside ? w.calm < .9 : w.fill * w.dawn > .9)) {
      this.creak = time + 1.6 + this.random() * 3;
      this.rope(at, w.outside ? .05 : .035);
    }
    if (w.outside && w.calm < .7 && time > this.flap) {
      this.flap = time + .35 + this.random() * .8;
      this.clap(at, .5 * w.wind * (.4 + .6 * this.random()));
    }
  }

  async dispose() {
    [...this.tones, ...this.noises].forEach(n => n.stop());
    await (this.context as AudioContext).close();
  }

  // A rope under load: a short, dry, sliding rasp.
  private rope(at: number, level: number) {
    const c = this.context, length = .16 + this.random() * .28, pitch = 74 + this.random() * 60;
    const tone = new OscillatorNode(c, {type: 'sawtooth', frequency: pitch});
    const body = new BiquadFilterNode(c, {type: 'bandpass', frequency: 700 + this.random() * 500, Q: 7});
    const gain = new GainNode(c, {gain: 0});
    tone.frequency.linearRampToValueAtTime(pitch * (1.15 + this.random() * .3), at + length);
    gain.gain.setValueAtTime(0, at);
    gain.gain.linearRampToValueAtTime(level, at + length * .3);
    gain.gain.linearRampToValueAtTime(0, at + length);
    tone.connect(body).connect(gain).connect(this.bus);
    tone.start(at);
    tone.stop(at + length + .05);
  }

  // The sail fills with wind: a soft low beat.
  private clap(at: number, level: number) {
    const c = this.context;
    const source = new AudioBufferSourceNode(c, {buffer: this.noises[0]!.buffer, playbackRate: .5 + this.random() * .3});
    const body = new BiquadFilterNode(c, {type: 'lowpass', frequency: 190 + this.random() * 140, Q: .8});
    const gain = new GainNode(c, {gain: 0});
    gain.gain.setValueAtTime(0, at);
    gain.gain.linearRampToValueAtTime(level, at + .025);
    gain.gain.exponentialRampToValueAtTime(.001, at + .26);
    source.connect(body).connect(gain).connect(this.bus);
    source.start(at, this.random() * 4, .3);
  }

  private air(seconds: number): AudioBuffer {
    const {sampleRate} = this.context, buffer = new AudioBuffer({length: seconds * sampleRate, numberOfChannels: 2, sampleRate});
    for (let k = 0; k < 2; k++) {
      const out = buffer.getChannelData(k);
      let a = 0, b = 0, d = 0;
      for (let i = 0; i < out.length; i++) {
        const w = this.random() * 2 - 1;
        a = .997 * a + w * .0299;
        b = .963 * b + w * .0750;
        d = .570 * d + w * .1538;
        out[i] = (a + b + d + w * .05) * .9;
      }
      // Join the end to the start.
      const seam = Math.floor(sampleRate * .05);
      for (let i = 0; i < seam; i++) {
        out[out.length - seam + i] = out[out.length - seam + i]! * (1 - i / seam) + out[i]! * (i / seam);
      }
    }
    return buffer;
  }

  private tail(seconds: number): AudioBuffer {
    const {sampleRate} = this.context, buffer = new AudioBuffer({length: seconds * sampleRate, numberOfChannels: 2, sampleRate});
    for (let k = 0; k < 2; k++) {
      const out = buffer.getChannelData(k);
      let low = 0;
      for (let i = 0; i < out.length; i++) {
        const t = i / out.length;
        low += (this.random() * 2 - 1 - low) * (.5 - .42 * t);
        out[i] = low * Math.exp(-6 * t) * .5;
      }
    }
    return buffer;
  }
}
