/** Each error and the warning of check_adrs.ts, on small folders of made-up ADRs. Run with `bun test tools`. */
import { afterAll, expect, test } from "bun:test";
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { type Options, check } from "./check_adrs";

const folders: string[] = [];
afterAll(() => folders.forEach((f) => rmSync(f, { recursive: true, force: true })));

/** A repository with these files in docs/decisions. */
function repo(files: Record<string, string>): string {
  const root = mkdtempSync(join(tmpdir(), "adrs-"));
  folders.push(root);
  mkdirSync(join(root, "docs/decisions"), { recursive: true });
  writeFileSync(join(root, "workspace.blood"), 'members: [\n    "packages/human"\n    "examples/lab"\n]\n');
  for (const [name, text] of Object.entries(files)) writeFileSync(join(root, "docs/decisions", name), text);
  return root;
}
const look = (files: Record<string, string>, options?: Options) => check(repo(files), options);

const GOOD = { Date: "2026-12-25", Status: "Accepted", Accepted: "2026-12-25, by the user", Built: "yes" };
/** An ADR with this header: a field that is undefined is left out. */
function adr(number: string, fields: Record<string, string | undefined> = GOOD, body = "", title = "Something"): string {
  const header = Object.entries(fields).filter(([, v]) => v !== undefined).map(([k, v]) => `- **${k}:** ${v}\n`).join("");
  return `# ADR ${number}: ${title}\n\n${header}\n## Context\n\n${body}\n`;
}
const rollout = (...states: string[]) => `## Rollout\n\n| Slice | State |\n| --- | --- |\n${states.map((s, i) => `| ${i + 1}. a \\| b | ${s} |\n`).join("")}`;
const SLICES = { ...GOOD, Built: undefined };

/** The one error of these files has all of these words in it. */
function finds(files: Record<string, string>, words: string[], options?: Options): void {
  const { errors } = look(files, options);
  expect(errors).toHaveLength(1);
  for (const w of words) expect(errors[0]).toContain(w);
}

test("ADRs that are right have no errors", () => {
  const { errors, warnings, index } = look({
    "0001-old.md": "# ADR 0001: Old\n\n- **Status:** Accepted in part. Built: phase 2\n\n## Context\n",
    "0089-new.md": adr("0089", { ...GOOD, Accepted: "2026-12-25, by the user, with every recommendation" }),
    "0090-slices.md": adr("0090", SLICES, rollout("built", "planned")),
    "0091-no.md": adr("0091", { Date: "2026-12-25", Status: "Rejected" }),
    "draft-idea.md": "Only a thought.\n",
    "TEMPLATE.md": "# ADR NNNN: <Title>\n\n- **Status:** Proposed\n",
    "README.md": "of long ago\n",
  });
  expect(errors).toEqual([]);
  expect(warnings).toEqual([]);
  expect(index.split("\n").filter((l) => l.startsWith("| ["))).toEqual([
    "| [0001](0001-old.md) | Old | Accepted | — |",
    "| [0089](0089-new.md) | Something | Accepted | yes |",
    "| [0090](0090-slices.md) | Something | Accepted | 1/2 |",
    "| [0091](0091-no.md) | Something | Rejected | — |",
  ]);
});

test("two ADRs with one number", () => {
  finds({ "0089-a.md": adr("0089"), "0089-b.md": adr("0089") }, ["0089-a.md and 0089-b.md", "same number", "reserve another"]);
});

test("names of files", () => {
  for (const name of ["89-a.md", "0089_a.md", "0089-A.md", "0089.md", "notes.md", "0089-a.txt"]) finds({ [name]: adr("0089") }, [name, "NNNN-some-words.md"]);
});

test("a title without the number of the file's name", () => {
  finds({ "0089-a.md": adr("0088") }, ["0089-a.md:1:", '"# ADR 0089: Title"']);
});

test("a draft is only an error on main", () => {
  const files = { "draft-idea.md": "Only a thought.\n" };
  expect(look(files).errors).toEqual([]);
  finds(files, ["draft-idea.md", "Reserve a number"], { noDrafts: true });
  expect(look(files, { main: true }).errors.some((e) => e.includes("draft-idea.md"))).toBe(true);
});

test("the index has to be up to date with --main, and only then", () => {
  const files = { "0089-a.md": adr("0089") };
  finds(files, ["README.md", "--write-index"], { main: true });
  finds({ ...files, "README.md": "| 0089 | by hand |\n" }, ["README.md", "--write-index"], { main: true });
  const { index } = look(files);
  expect(look({ ...files, "README.md": index }, { main: true }).errors).toEqual([]);
  // As git writes it on Windows.
  expect(look({ ...files, "README.md": index.replaceAll("\n", "\r\n") }, { main: true }).errors).toEqual([]);
});

test("a status is one word, from 0089 on and in older ADRs with an Accepted line", () => {
  finds({ "0089-a.md": adr("0089", { ...GOOD, Status: "Accepted, built" }) }, ["0089-a.md:4:", "one word", "Accepted, built"]);
  finds({ "0012-a.md": adr("0012", { ...GOOD, Status: "Accepted. Built: all" }) }, ["0012-a.md:4:", "one word"]);
  finds({ "0012-a.md": adr("0012", { Status: "Done" }) }, ["has to begin with", "Done"]);
  finds({ "0012-a.md": adr("0012", { Status: "Acceptedish" }) }, ["has to begin with"]);
  finds({ "0012-a.md": adr("0012", {}) }, ["there is no status"]);
  finds({ "0089-a.md": adr("0089", {}) }, ["there is no status"]);
});

test("a header is above the first section, and says things once", () => {
  finds({ "0012-a.md": adr("0012", {}, "- **Status:** Accepted") }, ["there is no status"]);
  finds({ "0012-a.md": adr("0012", { Status: "Accepted\n- **Status:** Proposed" }) }, ["0012-a.md:4:", 'two "Status" lines']);
});

test("dates, and who accepted it", () => {
  for (const Date of [undefined, "today", "2026-02-30"]) finds({ "0089-a.md": adr("0089", { ...GOOD, Date }) }, ["YYYY-MM-DD"]);
  finds({ "0089-a.md": adr("0089", { ...GOOD, Accepted: undefined }) }, ["who accepted it", "set the status to Proposed"]);
  for (const Accepted of ["by the user", "2026-12-25", "2026-12-25, by an agent", "2026-13-25, by the user"]) finds({ "0089-a.md": adr("0089", { ...GOOD, Accepted }) }, ["0089-a.md:5:", "by the user"]);
  finds({ "0089-a.md": adr("0089", { ...GOOD, Status: "Proposed" }) }, ["0089-a.md:5:", "Proposed and has an Accepted line"]);
});

test("Superseded says by what", () => {
  finds({ "0089-a.md": adr("0089", { ...GOOD, Status: "Superseded" }) }, ["Superseded by"]);
  finds({ "0012-a.md": adr("0012", { Status: "Superseded" }) }, ["Superseded by"]);
  expect(look({ "0012-a.md": adr("0012", { Status: "Superseded", "Superseded by": "[ADR 0089](0089-a.md)" }), "0089-a.md": adr("0089") }).errors).toEqual([]);
});

test("what is built is said in one place", () => {
  finds({ "0089-a.md": adr("0089", { ...GOOD, Built: undefined }) }, ["nothing says what is built"]);
  finds({ "0089-a.md": adr("0089", { ...GOOD, Built: "mostly" }) }, ["0089-a.md:6:", "yes or no"]);
  finds({ "0089-a.md": adr("0089", GOOD, rollout("built")) }, ["Take this line out"]);
  finds({ "0089-a.md": adr("0089", SLICES, "## Rollout\n\n| Slice | Proof |\n| --- | --- |\n| 1 | a test |\n") }, ['last column "State"']);
  finds({ "0089-a.md": adr("0089", SLICES, rollout("built", "**built**")) }, ["State of slice 2", "Split a slice"]);
  finds({ "0089-a.md": adr("0089", SLICES, `${rollout("built")}| 2 |\n`) }, ["State of slice 2"]);
});

test("progress comes from the states", () => {
  const built = (...states: string[]) => look({ "0089-a.md": adr("0089", SLICES, rollout(...states)) }).index.match(/\| ([^|]*) \|\n$/)?.[1];
  expect(built("built", "built")).toBe("all");
  expect(built("built", "dropped")).toBe("all");
  expect(built("planned", "planned")).toBe("0/2");
  expect(built("built", "dropped", "planned", "deferred", "undecided")).toBe("1/4, 1 deferred, 1 undecided");
  expect(built("dropped")).toBe("dropped");
});

test("links that lead nowhere", () => {
  const link = (body: string) => ({ "0012-a.md": adr("0012", { Status: "Accepted" }, body) });
  finds(link("See [it](0013-gone.md#part)."), ["0012-a.md:7:", "0013-gone.md#part", "leads nowhere"]);
  finds(link("See [`code`](../gone.md)."), ["../gone.md"]);
  finds(link("See [it][1].\n\n[1]: gone.md"), ["0012-a.md:9:", "gone.md"]);
  finds(link("See [it](<gone too.md>)."), ["gone too.md"]);
  finds({ "TEMPLATE.md": "[ADR 0001](0001-gone.md)\n" }, ["TEMPLATE.md:1:"]);
  expect(look(link("[self](0012-a.md#context), [up](../../workspace.blood#L2), [root](/workspace.blood), [part](#context), [web](https://example.com/a.md), [mail](mailto:a@example.com)")).errors).toEqual([]);
});

test("what is in code is no link", () => {
  const body = "`[a](gone.md)` and ``a ` [b](gone.md)``, over\n`two [c](gone.md)\nlines`\n\n```md\n[d](gone.md)\n## Rollout\n```\n\n  ~~~\n  [e](gone.md)\n  ```\n  ~~~\n";
  expect(look({ "0089-a.md": adr("0089", GOOD, body) }).errors).toEqual([]);
  // A backtick alone begins no code, and code ends.
  finds({ "0012-a.md": adr("0012", { Status: "Accepted" }, `a \` alone\n\n[x](gone.md) \`\n\n${body}`) }, ["0012-a.md:9:"]);
  finds({ "0012-a.md": adr("0012", { Status: "Accepted" }, `${body}\n[x](gone.md)`) }, ["gone.md"]);
});

test("an ADR with a number does not link to a draft", () => {
  const files = { "draft-idea.md": "Only a thought, unlike [this](0012-a.md).\n", "0012-a.md": adr("0012", { Status: "Accepted" }, "See [it](draft-idea.md).") };
  finds(files, ["0012-a.md:7:", "draft-idea.md", "Reserve a number"]);
});

test("a warning for a Proposed ADR whose title names a package that is there", () => {
  const proposed = (title: string) => look({ "0089-a.md": adr("0089", { Date: "2026-12-25", Status: "Proposed", Built: "yes" }, "", title) });
  const { errors, warnings } = proposed("Figures (`packages/human`)");
  expect(errors).toEqual([]);
  expect(warnings).toHaveLength(1);
  expect(warnings[0]).toContain("packages/human is in workspace.blood already. Ask the user");
  expect(proposed("Figures (`packages/human_nav`)").warnings).toEqual([]);
  expect(look({ "0089-a.md": adr("0089", GOOD, "", "Figures (`packages/human`)") }).warnings).toEqual([]);
});
