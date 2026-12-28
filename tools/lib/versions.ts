/** Versions such as 0.0.12: three numbers. */
export const PLAIN = /^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)$/;

export function isBefore(a: string, b: string): boolean {
  const [x, y] = [a, b].map((v) => {
    if (!PLAIN.test(v)) throw new Error(`this is no version: "${v}"`);
    return v.split(".").map(Number);
  });
  const at = x.findIndex((n, i) => n !== y[i]);
  return at >= 0 && x[at] < y[at];
}
