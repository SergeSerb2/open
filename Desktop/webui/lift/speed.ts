// Watches how fast the pictures of a scene come. Late pictures in a row make the
// picture smaller. If that does not help, a page is better with stills.

const SHARP = [1, .72, .5];   // sizes for slower computers

export class Speed {
  private late: number[] = [];
  private spent = 0;
  private level = 0;

  get sharp() {
    return SHARP[this.level]!;
  }

  // The gap between two pictures in seconds. Says what the page must do now.
  watch(gap: number): 'go on'|'smaller'|'stop' {
    this.late.push(gap);
    this.spent += gap;
    if (this.late.length < 50 && (this.spent < 3 || this.late.length < 8)) {
      return 'go on';
    }
    const {late} = this, middle = late.sort((a, b) => a - b)[late.length >> 1]!;
    this.late = [];
    this.spent = 0;
    // A computer without a graphics chip: fewer pixels do not help enough.
    if (middle > .07 || (middle > .04 && this.level === SHARP.length - 1)) {
      return 'stop';
    }
    if (middle > .021 && this.level < SHARP.length - 1) {
      this.level++;
      return 'smaller';
    }
    return 'go on';
  }
}
