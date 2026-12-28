/** Running programs from the repository's scripts. A script stops at the first one that fails, with its exit code. */
import { resolve } from "node:path";

/** The repository's root folder. */
export const ROOT = resolve(import.meta.dir, "../..");
export const WINDOWS = process.platform === "win32";

/** A program's file name on this system. */
export const program = (name: string): string => (WINDOWS ? `${name}.exe` : name);

export type RunOptions = { cwd?: string; env?: Record<string, string | undefined>; input?: Uint8Array; echo?: boolean };

export function fail(message: string, code = 1): never {
  console.error(message);
  process.exit(code);
}

/** Runs a program with this terminal's output. `env` is added to this process's own. */
export function run(cmd: string[], { cwd, env, input, echo = false }: RunOptions = {}): void {
  if (echo) console.log(`+ ${cmd.join(" ")}`);
  const done = spawn(cmd, { cwd, env: { ...process.env, ...env }, stdin: input ?? "inherit", stdout: "inherit", stderr: "inherit" });
  if (done.exitCode !== 0) fail(`failed (${done.signalCode ?? `exit code ${done.exitCode}`}): ${cmd.join(" ")}`, done.exitCode || 1);
}

/** What a program prints, trimmed; undefined when it fails. */
export function capture(cmd: string[], cwd?: string): string | undefined {
  const done = spawn(cmd, { cwd, stdin: "ignore", stdout: "pipe", stderr: "ignore" });
  return done.exitCode === 0 ? done.stdout!.toString().trim() : undefined;
}

function spawn(cmd: string[], options: Parameters<typeof Bun.spawnSync>[1]) {
  try {
    return Bun.spawnSync(cmd, options);
  } catch (e) {
    fail(`cannot run ${cmd[0]}: ${(e as Error).message}`);
  }
}
