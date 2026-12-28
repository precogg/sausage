/**
 * Random numbers from a seed: the Mersenne Twister, seeded and read as Python's `random.Random` does. The committed
 * assets were first made in Python, and this makes the same ones.
 */
export class Random {
  private readonly state = new Uint32Array(624);
  private at = 624;

  /** Like Python, a seed with a fraction counts by its hash, and a whole number as it is. */
  constructor(seed: number) {
    let n = hash(Math.abs(seed));
    const key: number[] = [];
    do {
      key.push(Number(n & 0xffffffffn));
      n >>= 32n;
    } while (n > 0n);

    const s = this.state;
    s[0] = 19650218;
    for (let i = 1; i < 624; i++) s[i] = Math.imul(1812433253, s[i - 1] ^ (s[i - 1] >>> 30)) + i;
    let i = 1;
    for (let k = 0; k < 624; k++) {
      const j = k % key.length;
      s[i] = (s[i] ^ Math.imul(s[i - 1] ^ (s[i - 1] >>> 30), 1664525)) + key[j] + j;
      if (++i === 624) { s[0] = s[623]; i = 1; }
    }
    for (let k = 0; k < 623; k++) {
      s[i] = (s[i] ^ Math.imul(s[i - 1] ^ (s[i - 1] >>> 30), 1566083941)) - i;
      if (++i === 624) { s[0] = s[623]; i = 1; }
    }
    s[0] = 0x80000000;
  }

  private next32(): number {
    const s = this.state;
    if (this.at === 624) {
      for (let i = 0; i < 624; i++) {
        const y = (s[i] & 0x80000000) | (s[(i + 1) % 624] & 0x7fffffff);
        s[i] = s[(i + 397) % 624] ^ (y >>> 1) ^ (y & 1 ? 0x9908b0df : 0);
      }
      this.at = 0;
    }
    let y = s[this.at++];
    y ^= y >>> 11;
    y ^= (y << 7) & 0x9d2c5680;
    y ^= (y << 15) & 0xefc60000;
    return (y ^ (y >>> 18)) >>> 0;
  }

  /** From 0 up to, but not including, 1. */
  random(): number {
    const a = this.next32() >>> 5;
    const b = this.next32() >>> 6;
    return (a * 67108864 + b) / 9007199254740992;
  }

  uniform(from: number, to: number): number {
    return from + (to - from) * this.random();
  }

  /** A whole number from `from` to `to`, both included. */
  int(from: number, to: number): number {
    const n = to - from + 1;
    const bits = 32 - Math.clz32(n);
    let r: number;
    do r = this.next32() >>> (32 - bits);
    while (r >= n);
    return from + r;
  }
}

/** Python's hash of a number that is not negative: the fraction it is, modulo the prime 2^61 - 1. */
function hash(x: number): bigint {
  const prime = (1n << 61n) - 1n;
  let halvings = 0;
  while (!Number.isInteger(x)) { x *= 2; halvings++; }
  // 2^61 is 1 here, so to halve is to multiply by 2^60.
  return (BigInt(x) << BigInt((halvings * 60) % 61)) % prime;
}
