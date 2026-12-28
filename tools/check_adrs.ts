#!/usr/bin/env bun
/**
 * Check the ADRs in docs/decisions, and write their index from their headers and Rollout tables.
 *
 *     bun tools/check_adrs.ts                  on a branch
 *     bun tools/check_adrs.ts --write-index    whoever merges: write docs/decisions/README.md, if there are no errors
 *     bun tools/check_adrs.ts --main           before a push to main: the index must be up to date, and no draft may be left
 *
 * See docs/decisions/0092-how-we-write-adrs.md.
 */
import { existsSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { parseArgs } from "node:util";
import { ROOT, capture, fail } from "./lib/run";

const FOLDER = "docs/decisions";
const INDEX = `${FOLDER}/README.md`;
/** ADRs before this one keep the header they have, unless they got an `Accepted` line. */
const FIRST_IN_FULL = 89;

const STATUSES = ["Proposed", "Accepted", "Rejected", "Deprecated", "Superseded"];
const STATES = ["planned", "built", "deferred", "dropped", "undecided"];

type Adr = { file: string; number: string; title: string; status: string; built: string };
export type Options = { main?: boolean; noDrafts?: boolean };
export type Report = { errors: string[]; warnings: string[]; index: string };

/** Everything there is to say about the ADRs of the repository in `root`. `index` is only right without errors. */
export function check(root: string, { main = false, noDrafts = main }: Options = {}): Report {
  const errors: string[] = [];
  const warnings: string[] = [];
  const adrs: Adr[] = [];
  const read = (path: string) => readFileSync(join(root, path), "utf8").replaceAll("\r\n", "\n");

  for (const name of readdirSync(join(root, FOLDER)).filter((n) => !n.startsWith(".")).sort()) {
    const path = `${FOLDER}/${name}`;
    const error = (line: number, text: string) => errors.push(`${path}:${line}: ${text}`);
    if (name === "README.md") continue;
    const number = name.match(/^(\d{4})-[a-z0-9]+(-[a-z0-9]+)*\.md$/)?.[1];
    const draft = /^draft-[a-z0-9]+(-[a-z0-9]+)*\.md$/.test(name);
    if (!number && !draft && name !== "TEMPLATE.md") {
      error(1, "this is no name for an ADR. Call it NNNN-some-words.md, or draft-some-words.md while it has no number: small letters, digits and hyphens");
      continue;
    }
    if (draft && noDrafts) error(1, "a draft may not be on main. Reserve a number (ADR 0092, section 2) and rename it, or take it out");
    const lines = withoutFences(read(path)).split("\n");
    checkLinks(root, lines, number !== undefined, error);
    if (number) adrs.push(readAdr(name, number, lines, error));
  }

  for (const [number, same] of Map.groupBy(adrs, (a) => a.number)) {
    if (same.length > 1) errors.push(`${FOLDER}: ${same.map((a) => a.file).join(" and ")} have the same number. Whoever reserved ${number} keeps it (git log -1 refs/adr/${number}); reserve another for the other (ADR 0092, section 2), and rename it and what cites it`);
  }

  const packages = new Set([...read("workspace.blood").matchAll(/^\s*"(packages\/[^"]+)"/gm)].map((m) => m[1]));
  for (const { file, title, status } of adrs) {
    const there = [...new Set(title.match(/packages\/[a-z0-9_]+/g))].filter((p) => packages.has(p));
    if (status === "Proposed" && there.length) warnings.push(`${FOLDER}/${file}: it is Proposed, but ${there.join(" and ")} is in workspace.blood already. Ask the user whether to accept it`);
  }

  const index = indexOf(adrs);
  if (main && (!existsSync(join(root, INDEX)) || read(INDEX) !== index)) errors.push(`${INDEX}: it is not what the ADRs say. Run bun tools/check_adrs.ts --write-index and commit it; never edit it by hand`);
  return { errors, warnings, index };
}

type Tell = (line: number, text: string) => void;

/** The header and the progress of one ADR. */
function readAdr(file: string, number: string, lines: string[], error: Tell): Adr {
  const title = lines[0].match(/^# ADR (\d{4}): (.*\S)/);
  if (title?.[1] !== number) error(1, `the first line has to be "# ADR ${number}: Title", with the number of the file's name`);

  const end = lines.findIndex((l) => l.startsWith("## "));
  const fields = new Map<string, { value: string; line: number }>();
  for (const [i, text] of lines.slice(0, end < 0 ? undefined : end).entries()) {
    const [, key, value] = text.match(/^- \*\*([^*]+):\*\*(.*)$/) ?? [];
    if (!key) continue;
    if (fields.has(key)) error(i + 1, `there are two "${key}" lines. Keep one`);
    else fields.set(key, { value: value.trim(), line: i + 1 });
  }

  const adr: Adr = { file, number, title: title?.[2] ?? "", status: "", built: "—" };
  const status = fields.get("Status");
  const words = STATUSES.join(", ");
  if (!status) {
    error(1, `there is no status. Add "- **Status:** " to the header, with one of ${words}`);
    return adr;
  }
  adr.status = STATUSES.find((s) => new RegExp(`^${s}\\b`).test(status.value)) ?? "";
  if (adr.status === "Superseded" && !/\d{4}/.test(fields.get("Superseded by")?.value ?? "")) error(status.line, `it is Superseded, but does not say by what. Add "- **Superseded by:** " with a link to that ADR`);

  const accepted = fields.get("Accepted");
  if (Number(number) < FIRST_IN_FULL && !accepted) {
    if (!adr.status) error(status.line, `the status has to begin with one of ${words}, not "${status.value}"`);
    return adr;
  }

  if (!STATUSES.includes(status.value)) error(status.line, `the status has to be one word, ${words}, not "${status.value}". What is built belongs into the State column of "## Rollout", or into "- **Built:** yes"`);
  if (!isDate(fields.get("Date")?.value)) error(fields.get("Date")?.line ?? 1, 'there is no date. The header needs "- **Date:** YYYY-MM-DD"');
  if (accepted && adr.status === "Proposed") error(accepted.line, "it is Proposed and has an Accepted line. Take the line out, or set the status to Accepted if the user said yes");
  else if (accepted && !(isDate(accepted.value.slice(0, 10)) && /^.{10}, by the user\b/.test(accepted.value))) error(accepted.line, `this line has to begin with "YYYY-MM-DD, by the user", not "${accepted.value}"`);
  if (!accepted && adr.status === "Accepted") error(status.line, 'nothing says who accepted it. Only the user does: after an explicit yes add "- **Accepted:** YYYY-MM-DD, by the user", until then set the status to Proposed');

  if (adr.status !== "Rejected") adr.built = progressOf(lines, fields.get("Built"), status.line, error);
  return adr;
}

/** What the index says is built: from the `State` of the slices, or from `Built` when there is only one. */
function progressOf(lines: string[], built: { value: string; line: number } | undefined, statusLine: number, error: Tell): string {
  const from = lines.findIndex((l) => /^## Rollout\b/.test(l));
  if (from < 0) {
    if (!built) error(statusLine, 'nothing says what is built. Add "- **Built:** no" or "yes" to the header, or a "## Rollout" with a State for each slice');
    else if (!/^(yes|no)$/.test(built.value)) error(built.line, `Built has to be yes or no, not "${built.value}"`);
    return built?.value ?? "—";
  }
  if (built) error(built.line, 'there is a "## Rollout", whose State column says what is built. Take this line out');

  const next = lines.findIndex((l, i) => i > from && l.startsWith("## "));
  const to = next < 0 ? lines.length : next;
  const head = lines.findIndex((l, i) => i > from && i < to && cellsOf(l).includes("State"));
  if (head < 0) {
    error(from + 1, `the table of "## Rollout" needs a last column "State", with one of ${STATES.join(", ")} for each slice`);
    return "—";
  }
  const column = cellsOf(lines[head]).indexOf("State");
  const count = Object.fromEntries(STATES.map((s) => [s, 0]));
  // Two lines on, as the one below the head is the ruler.
  for (let i = head + 2; i < to && lines[i].trimStart().startsWith("|"); i++) {
    const cells = cellsOf(lines[i]);
    const state = cells[column] ?? "";
    if (STATES.includes(state)) count[state]++;
    else error(i + 1, `the State of slice ${cells[0]} has to be one of ${STATES.join(", ")}, not "${state}". Split a slice that is built in part, such as 1 into 1a and 1b`);
  }
  const total = count.planned + count.built + count.deferred + count.undecided;
  if (!total) return count.dropped ? "dropped" : "—";
  if (count.built === total) return "all";
  return [`${count.built}/${total}`, ...["deferred", "undecided"].filter((s) => count[s]).map((s) => `${count[s]} ${s}`)].join(", ");
}

/** The cells of a line of a table; none for any other line. */
function cellsOf(line: string): string[] {
  const row = line.trim();
  return row.startsWith("|") ? row.split(/(?<!\\)\|/).slice(1, row.endsWith("|") ? -1 : undefined).map((c) => c.trim()) : [];
}

function isDate(text = ""): boolean {
  return /^\d{4}-\d{2}-\d{2}$/.test(text) && new Date(`${text}T00:00:00Z`).toJSON()?.slice(0, 10) === text;
}

/** Relative links lead to files that are there. What is in code is no link. */
function checkLinks(root: string, lines: string[], numbered: boolean, error: Tell): void {
  const blank = (code: string) => code.replace(/[^\n]/g, " ");
  // A span of code ends with as many backticks as it began with, and goes on over a line's end but not over an empty line.
  const prose = lines.join("\n").replace(/(?<!`)(`+)(?!`)(?:(?!\n\s*\n)[\s\S])*?(?<!`)\1(?!`)/g, blank);
  for (const [i, text] of prose.split("\n").entries()) {
    const targets = [...text.matchAll(/\]\(\s*(?:<([^>]*)>|((?:[^\s()]|\([^\s()]*\))+))/g), ...text.matchAll(/^ {0,3}\[[^\]]+\]:\s*(?:<([^>]*)>|(\S+))/g)].map((m) => m[1] ?? m[2]);
    for (const target of targets) {
      if (/^([a-z][a-z0-9+.-]*:|\/\/|#)/i.test(target)) continue;
      const path = target.replace(/[?#].*$/, "");
      // As on GitHub, a path that begins with a slash is from the repository's root.
      const file = path.startsWith("/") ? join(root, path) : resolve(root, FOLDER, path);
      if (numbered && /(^|\/)draft-[^/]*\.md$/.test(path)) error(i + 1, `an ADR with a number may not link to the draft ${target}. Reserve a number for that one first (ADR 0092, section 2), or take the link out`);
      else if (!existsSync(file) && !existsSync(unescaped(file))) error(i + 1, `the link to ${target} leads nowhere. Correct its path, which is from ${FOLDER}`);
    }
  }
}

function unescaped(path: string): string {
  try {
    return decodeURIComponent(path);
  } catch {
    return path;
  }
}

/** The same lines, with nothing in those of blocks of code. */
function withoutFences(text: string): string {
  let fence = "";
  return text.split("\n").map((line) => {
    const mark = line.match(/^\s*(`{3,}|~{3,})(.*)$/);
    if (fence) {
      if (mark?.[1].startsWith(fence) && !mark[2].trim()) fence = "";
      return "";
    }
    if (!mark || (mark[1][0] === "`" && mark[2].includes("`"))) return line;
    fence = mark[1];
    return "";
  }).join("\n");
}

function indexOf(adrs: Adr[]): string {
  return `# Architecture Decision Records

<!-- Written by \`bun tools/check_adrs.ts --write-index\` from the header and the Rollout table of each ADR. Do not edit it: whoever merges writes it again. -->

How to write one is in [ADR 0092](0092-how-we-write-adrs.md); begin with [TEMPLATE.md](TEMPLATE.md).

**Built** counts slices: \`2/5\` is two of five. \`—\` is for older ADRs, which nobody has gone through: look into the ADR itself.

| ADR | Title | Status | Built |
|---|---|---|---|
${adrs.map((a) => `| [${a.number}](${a.file}) | ${a.title.replace(/(?<!\\)\|/g, "\\|")} | ${a.status} | ${a.built} |\n`).join("")}`;
}

if (import.meta.main) {
  const { values } = parseArgs({ options: { "write-index": { type: "boolean" }, main: { type: "boolean" } } });
  const onMain = capture(["git", "branch", "--show-current"], ROOT) === "main";
  const options = { main: values.main, noDrafts: values.main || onMain };
  let report = check(ROOT, values["write-index"] ? { ...options, main: false } : options);
  if (values["write-index"] && !report.errors.length) {
    writeFileSync(join(ROOT, INDEX), report.index);
    console.log(`wrote ${INDEX}`);
    report = check(ROOT, options);
  }
  for (const w of report.warnings) console.log(`warning: ${w}`);
  for (const e of report.errors) console.error(`error: ${e}`);
  if (report.errors.length) fail(`${report.errors.length} error${report.errors.length > 1 ? "s" : ""} in the ADRs${values["write-index"] ? "; the index was not written" : ""}`);
  console.log("the ADRs are in order");
}
