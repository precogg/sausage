/** To the nearest whole number, and a half to the even one. */
export function roundEven(x: number): number {
  const low = Math.floor(x);
  const part = x - low;
  return part > 0.5 || (part === 0.5 && low % 2 !== 0) ? low + 1 : low;
}

/** What is left of x after whole turns of n: never negative, unlike x % n. */
export function wrap(x: number, n: number): number {
  const left = x % n;
  return left < 0 ? left + n : left;
}
