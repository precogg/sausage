/**
 * Fingers in a browser (ADR 0122, slice 6): examples/sandbox_touch as `sausage build --web` makes it, in a headless Chrome of its own that is
 * sent made-up touches, pens, a mouse and a gamepad. It needs Chrome for Testing (or CHROME) and wasm-ld.
 *
 *     bun test ./tools/touch_web.test.ts            SAUSAGE_TOUCH_BUILT=1 takes the page that is there
 *
 * Pictures of each page go to build/touch_web/.
 */
import { afterAll, expect } from "bun:test";
import { existsSync, mkdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { type Chrome, findChrome, type Page, startChrome } from "./lib/chrome";
import { beforeAll, test } from "./lib/linux_test";
import { program, ROOT } from "./lib/run";

const GAME = join(ROOT, "examples/sandbox_touch");
const SAUSAGE = join(ROOT, "build", program("sausage"));
const WEB = join(GAME, "build/web");
const PICTURES = join(ROOT, "build/touch_web");
const path = findChrome();

type Place = { x: number; y: number };
type Seen = {
  tick: number; page: string; w: number; h: number; points: number; safe: Record<string, number>; fingers: unknown[]; came: number; cancelled: number; sent: number;
  walker: Place & { z: number }; jumps: number; yaw: number; pitch: number; chart: { middle: Place; zoom: number; town: number }; scroll: number; lamps: number; levels: number[];
  family: string; pad_shown: boolean; held: number; mouse: Place & { down: number };
};
/** In CSS pixels, which are points. */
type Phone = { w: number; h: number; top: number; right: number; bottom: number; left: number };
const UPRIGHT: Phone = { w: 400, h: 860, top: 47, right: 0, bottom: 34, left: 0 };
const ASIDE: Phone = { w: 860, h: 400, top: 0, right: 47, bottom: 21, left: 47 };
const DENSITY = 2;

let chrome: Chrome;
/** It is slow, but what it draws can be looked at. */
let painter: Chrome;
/** Without a GPU, `chrome` draws on the processor too. Then its pages tick and draw nothing, as most of their time would go there. */
let soft = false;
let server: ReturnType<typeof Bun.serve>;
beforeAll(async () => {
  if (!path) throw Error("no Chrome here: `bunx playwright install chromium`, or name its program in CHROME");
  mkdirSync(PICTURES, { recursive: true });
  if (!process.env.SAUSAGE_TOUCH_BUILT || !existsSync(join(WEB, "game.wasm"))) {
    for (const [cwd, ...args] of [[ROOT, "blood", "build", "packages/cli", "-o", SAUSAGE], [GAME, SAUSAGE, "sync"], [GAME, SAUSAGE, "build", "--web"]]) {
      const made = Bun.spawnSync(args, { cwd, stdout: "pipe", stderr: "pipe" });
      if (made.exitCode !== 0) throw Error(made.stdout.toString() + made.stderr.toString());
    }
  }
  server = Bun.serve({
    hostname: "127.0.0.1",
    port: 0,
    async fetch(request) {
      const name = new URL(request.url).pathname;
      const file = Bun.file(join(WEB, name === "/" ? "index.html" : name));
      return !name.includes("..") && (await file.exists()) ? new Response(file) : new Response(null, { status: 404 });
    },
  });
  [chrome, painter] = await Promise.all([ready(false), ready(true)]);
}, 300_000);
afterAll(async () => {
  await Promise.all([chrome?.close(), painter?.close()]);
  server?.stop(true);
});
async function ready(pixels: boolean): Promise<Chrome> {
  const chrome = await startChrome(path!, pixels);
  // The first page that asks for a GPU may get none, while Chrome still starts the process that has it.
  const page = await chrome.open();
  await page.send("Page.navigate", { url: server.url.href });
  for (let i = 0; !(await page.run("navigator.gpu?.requestAdapter().then((x) => !!x)")); i++) {
    if (i > 50) throw Error("Chrome has no WebGPU here");
    await Bun.sleep(200);
  }
  if (!pixels) soft = await page.run("navigator.gpu.requestAdapter().then((x) => x.info.architecture === 'swiftshader')");
  await page.close();
  return chrome;
}

/** Before the page's own code: keeps the game's exports, and has a gamepad that is not there. */
const HOOK = (start: string) => `
const real = WebAssembly.instantiate;
WebAssembly.instantiate = async (...args) => {
  const all = { ...(await real(...args)).exports };
  const start = all.${start};
  const draw = all.sausage_frame;
  if (window.slow) all.sausage_frame = (...to) => (window.paint ? draw : all.sausage_tick)(...to);
  all.sausage_start = () => { const handle = start(); window.seen = () => { all.sandbox_seen(handle); return JSON.parse(sausage.stats().lastLog); }; return handle; };
  return { exports: all };
};
window.pads = [];
navigator.getGamepads = () => window.pads;
addEventListener("pointerdown", (e) => (window.last = e.pointerId), true);`;

class Player {
  #down = new Map<number, Place>();
  constructor(
    readonly page: Page,
    public phone: Phone,
  ) {}

  static async open(phone = UPRIGHT, start = "sausage_start", slow = false): Promise<Player> {
    const p = new Player(await (slow ? painter : chrome).open(), phone);
    await p.page.send("Emulation.setTouchEmulationEnabled", { enabled: true, maxTouchPoints: 8 });
    await p.turn(phone);
    await p.page.send("Page.addScriptToEvaluateOnNewDocument", { source: `window.slow = ${slow || soft};` + HOOK(start) });
    await p.page.send("Page.navigate", { url: server.url.href });
    await p.until("the game plays", async () => (await p.page.run("window.seen ? seen().tick : 0")) > 5);
    return p;
  }

  async turn(phone: Phone) {
    this.phone = phone;
    const { w: width, h: height, top, right, bottom, left } = phone;
    await this.page.send("Emulation.setDeviceMetricsOverride", { width, height, deviceScaleFactor: DENSITY, mobile: true });
    await this.page.send("Emulation.setSafeAreaInsetsOverride", { insets: { top, right, bottom, left } });
  }
  seen(): Promise<Seen> {
    return this.page.run("seen()");
  }
  async until(what: string, ask: (() => Promise<boolean>) | ((s: Seen) => boolean)): Promise<Seen> {
    const from = Date.now();
    for (;;) {
      if (ask.length === 0 ? await (ask as () => Promise<boolean>)() : ask(await this.seen())) return this.seen();
      if (Date.now() - from > 8000) throw Error(`it never came to this: ${what}\n${this.page.said.slice(-3).join("\n")}\n${await this.page.run("window.seen ? JSON.stringify(seen()) : document.body.textContent")}`);
      await Bun.sleep(8);
    }
  }
  /** So many ticks later. */
  async ticks(n: number): Promise<Seen> {
    const { tick } = await this.seen();
    return this.until(`${n} ticks`, (s) => s.tick >= tick + n);
  }

  async #touch(type: string, which = [...this.#down.keys()]) {
    const touchPoints = which.map((id) => ({ id, ...this.#down.get(id)! }));
    await this.page.send("Input.dispatchTouchEvent", { type, touchPoints });
  }
  async down(id: number, at: Place) {
    this.#down.set(id, at);
    await this.#touch("touchStart");
  }
  /** All at once, in steps of a tick or more. */
  async move(to: Record<number, Place>, steps = 8) {
    const from = new Map(this.#down);
    for (let i = 1; i <= steps; i++) {
      for (const [key, b] of Object.entries(to)) {
        const a = from.get(Number(key))!;
        this.#down.set(Number(key), { x: a.x + ((b.x - a.x) * i) / steps, y: a.y + ((b.y - a.y) * i) / steps });
      }
      await this.#touch("touchMove");
      await this.ticks(1);
    }
  }
  async up(id: number) {
    // Those that end. An empty list would be all of them.
    await this.#touch("touchEnd", [id]);
    this.#down.delete(id);
  }
  /** The system takes all of them. */
  async cancel() {
    this.#down.clear();
    await this.#touch("touchCancel");
  }
  /** Down and up with nothing between, so most of the time within one tick. */
  async tap(at: Place, id = 9) {
    await this.down(id, at);
    await this.up(id);
    await this.ticks(3);
  }
  async mouse(type: string, at: Place, more: object = {}) {
    await this.page.send("Input.dispatchMouseEvent", { type, ...at, ...more });
  }

  // Where things are, in the same points as the game's own layout.
  tab(i: number): Place {
    const { w, left, right, top } = this.phone;
    return { x: (w + left - right) / 2 + (i - 1) * 108, y: top + 8 + 24 };
  }
  /** Of the map's keys, by column and row. */
  key(column: number, row: number): Place {
    const { w, h, right, bottom } = this.phone;
    return { x: w - right - 12 - 24 - (2 - column) * 56, y: h - bottom - 12 - 24 - (1 - row) * 56 };
  }
  jump(): Place {
    return { x: this.phone.w - this.phone.right - 72, y: this.phone.h - this.phone.bottom - 72 };
  }
  /** Rows of the list, from 0, while it is at the top. */
  row(i: number): Place {
    return { x: this.phone.w / 2, y: this.phone.top + 64 + 8 + 24 + i * 56 };
  }
  /** Of the canvas, right after a frame. An empty one is a failure. */
  async picture(name: string) {
    const { url, colors } = await this.page.run(`new Promise((done) => {
    window.paint = true;
    requestAnimationFrame(() => {
      window.paint = false;
      const from = document.querySelector("canvas"), to = new OffscreenCanvas(from.width, from.height), c = to.getContext("2d");
      c.drawImage(from, 0, 0);
      const colors = new Set(new Uint32Array(c.getImageData(0, 0, to.width, to.height).data.buffer)).size;
      to.convertToBlob({ type: "image/png" }).then((blob) => { const r = new FileReader(); r.onload = () => done({ url: r.result, colors }); r.readAsDataURL(blob); });
    }); })`);
    writeFileSync(join(PICTURES, name + ".png"), Buffer.from(url.split(",")[1], "base64"));
    expect(colors).toBeGreaterThan(20);
  }
}
/** What of the map is at a place of the screen. */
const under = (s: Seen, p: Place): Place => ({
  x: s.chart.middle.x + (p.x * DENSITY - s.w / 2) / (s.chart.zoom * s.points),
  y: s.chart.middle.y + (p.y * DENSITY - s.h / 2) / (s.chart.zoom * s.points),
});
/** How many pixels two places of the map are apart on the screen. */
const apart = (s: Seen, a: Place, b: Place) => Math.hypot(a.x - b.x, a.y - b.y) * s.chart.zoom * s.points;

const play = (name: string, body: (p: Player) => Promise<void>, phone = UPRIGHT, start?: string, slow = false) =>
  test(name, async () => {
    const p = await Player.open(phone, start, slow);
    try {
      await body(p);
      // Whatever the game or the browser complained about. The rest are the answers of \`seen\`.
      expect(p.page.said.filter((line) => !line.startsWith('{"tick":'))).toEqual([]);
    } finally {
      await p.page.close();
    }
  }, 30_000);

play("a stick, the camera and a button go with three fingers at once, in points and clear of the insets", async (p) => {
  const first = await p.seen();
  expect([first.w, first.h, first.points, first.page, first.family, first.pad_shown]).toEqual([800, 1720, 2, "Sticks", "Touch", true]);
  expect(first.safe).toEqual({ left: 0, top: 94, right: 0, bottom: 68 });
  await p.down(1, { x: 100, y: 600 });
  await p.move({ 1: { x: 100, y: 540 } });
  const walks = await p.until("the walker walks", (s) => s.walker.z < -0.3);
  expect(Math.abs(walks.walker.x)).toBeLessThan(0.01);
  await p.down(2, { x: 300, y: 300 });
  await p.move({ 2: { x: 340, y: 320 } });
  const looks = await p.ticks(2);
  // One for each point, also the way before the camera had the finger.
  expect(looks.yaw).toBeCloseTo(40 * 0.3, 2);
  expect(looks.pitch).toBeCloseTo(24 + 20 * 0.3, 2);
  await p.down(3, p.jump());
  await p.until("a jump with three fingers", (s) => s.jumps === 1 && s.walker.y > 0 && s.fingers.length === 3);
  await p.up(3);
  await p.up(2);
  await p.up(1);
  const rest = await p.until("nobody touches it", (s) => s.fingers.length === 0 && s.walker.y === 0);
  const later = await p.ticks(5);
  expect([later.walker, later.came, later.cancelled, later.held, later.mouse.x]).toEqual([rest.walker, 3, 0, 0, -1000]);
});

play("a finger that is taken away presses nothing: by the system, by another element, and by a turn of the screen", async (p) => {
  await p.down(1, { x: 100, y: 600 });
  await p.move({ 1: { x: 100, y: 540 } });
  await p.cancel();
  const stopped = await p.until("the first is cancelled", (s) => s.cancelled === 1 && s.fingers.length === 0);
  expect((await p.ticks(3)).walker).toEqual(stopped.walker);

  await p.tap(p.tab(2));
  expect((await p.seen()).page).toBe("List");
  const { sent } = await p.seen();
  await p.down(2, p.row(0));
  await p.ticks(3);
  await p.cancel();
  await p.until("the second is cancelled", (s) => s.cancelled === 2);
  await p.down(3, p.row(1));
  // A capture begins with the event after the one that asked for it.
  await p.move({ 3: { x: 205, y: p.row(1).y } }, 1);
  await p.ticks(3);
  await p.page.run(`document.querySelector("canvas").releasePointerCapture(last)`);
  // The browser tells of it before the next event of that finger.
  await p.move({ 3: { x: 210, y: p.row(1).y } }, 1);
  await p.until("whose capture is lost is cancelled", (s) => s.cancelled === 3 && s.fingers.length === 0);
  await p.up(3);
  let s = await p.ticks(3);
  expect([s.lamps, s.sent, s.came]).toEqual([0, sent, 4]);

  await p.down(4, p.row(0));
  await p.ticks(3);
  await p.turn(ASIDE);
  s = await p.until("the turn cancels it", (s) => s.cancelled === 4 && s.w === 1720 && s.h === 800);
  expect(s.safe).toEqual({ left: 94, top: 0, right: 94, bottom: 42 });
  await p.up(4);
  s = await p.ticks(3);
  expect([s.lamps, s.sent, s.cancelled]).toEqual([0, sent, 4]);
  // And all is where the new screen has it.
  await p.tap(p.row(1));
  expect((await p.seen()).lamps).toBe(2);
  await p.tap(p.tab(0));
});

play("the map stays under two fingers, goes on with one, and has keys for both", async (p) => {
  await p.tap(p.tab(1));
  let was = await p.seen();
  expect([was.page, was.chart.zoom]).toEqual(["Map", 32]);
  let [a, b] = [{ x: 150, y: 400 }, { x: 250, y: 440 }];
  await p.down(1, a);
  await p.down(2, b);
  was = await p.ticks(3);
  const [held_a, held_b] = [under(was, a), under(was, b)];
  // Apart and aside at once. They stay on one line, so each has to keep its own place, and not only their middle.
  for (const [x, y, k] of [[10, -30, 1.4], [-20, 15, 2], [15, 40, 0.8]]) {
    const [cx, cy] = [200 + x, 420 + y];
    [a, b] = [{ x: cx - 50 * k, y: cy - 20 * k }, { x: cx + 50 * k, y: cy + 20 * k }];
    await p.move({ 1: a, 2: b });
    const s = await p.ticks(2);
    expect(s.chart.zoom).toBeCloseTo(32 * k, 1);
    expect(Math.max(apart(s, under(s, a), held_a), apart(s, under(s, b), held_b))).toBeLessThan(1);
  }
  // One lifts. The other goes on from there, and the map does not jump.
  await p.up(2);
  const one = await p.ticks(2);
  const held = under(one, a);
  await p.move({ 1: { x: a.x + 60, y: a.y - 50 } });
  const s = await p.ticks(2);
  expect(s.chart.zoom).toBe(one.chart.zoom);
  expect(apart(s, under(s, { x: a.x + 60, y: a.y - 50 }), held)).toBeLessThan(1);
  await p.up(1);
  await p.ticks(2);

  await p.tap(p.key(2, 0));
  expect((await p.seen()).chart.zoom).toBeCloseTo(one.chart.zoom * 1.25, 3);
  await p.tap(p.key(0, 0));
  const back = await p.seen();
  expect(back.chart.zoom).toBeCloseTo(one.chart.zoom, 3);
  await p.tap(p.key(2, 1));
  const aside = await p.seen();
  expect(aside.chart.middle.x).toBeCloseTo(back.chart.middle.x + 64 / back.chart.zoom, 3);
  expect(aside.chart.middle.y).toBeCloseTo(back.chart.middle.y, 3);
  // A town, which is the world's, by a tap. The third one is at 16, 12.
  const { middle, zoom } = aside.chart;
  await p.tap({ x: 200 + (16 - middle.x) * zoom, y: 430 + (12 - middle.y) * zoom });
  expect((await p.seen()).chart.town).toBe(3);
});

play("the list goes with a finger and presses nothing of it, and its buttons and sliders work", async (p) => {
  await p.tap(p.tab(2));
  const { sent } = await p.seen();
  // It begins on a button and goes over a slider.
  await p.down(1, p.row(6));
  await p.move({ 1: { x: 200, y: p.row(6).y - 200 } });
  let s = await p.ticks(2);
  expect(s.scroll).toBeCloseTo(200 * DENSITY, 0);
  await p.move({ 1: { x: 200, y: p.row(6).y } });
  await p.up(1);
  s = await p.ticks(3);
  expect([s.scroll, s.sent, s.lamps]).toEqual([0, sent, 0]);
  await p.tap(p.row(2));
  // Two at once, each on its own.
  await p.down(1, p.row(0));
  await p.down(2, p.row(3));
  await p.ticks(2);
  await p.up(1);
  await p.up(2);
  s = await p.ticks(4);
  expect([s.lamps, s.sent]).toEqual([0b1101, sent + 3]);
  await p.down(1, { x: 100, y: p.row(4).y });
  await p.move({ 1: { x: 300, y: p.row(4).y } });
  await p.up(1);
  s = await p.ticks(4);
  // The track is 384 points wide.
  expect(s.levels[0]).toBeCloseTo((300 - 8) / 384, 1);
  expect([s.levels[1], s.scroll]).toEqual([0.5, 0]);
});

play("a pen that hovers is nobody, and one that touches is a finger", async (p) => {
  await p.mouse("mouseMoved", p.tab(1), { pointerType: "pen" });
  await p.mouse("mouseMoved", { x: 200, y: 500 }, { pointerType: "pen" });
  let s = await p.ticks(4);
  expect([s.came, s.mouse.x, s.family, s.page]).toEqual([0, -1000, "Touch", "Sticks"]);
  const press = { pointerType: "pen", button: "left", buttons: 1, clickCount: 1 };
  await p.mouse("mousePressed", p.tab(1), press);
  await p.until("the pen is down", (s) => s.came === 1 && s.fingers.length === 1);
  await p.mouse("mouseReleased", p.tab(1), { ...press, buttons: 0 });
  s = await p.ticks(4);
  expect([s.page, s.came, s.cancelled, s.mouse.x, s.mouse.down]).toEqual(["Map", 1, 0, -1000, 0]);
});

play("a mouse beside a finger is a mouse", async (p) => {
  await p.down(1, { x: 100, y: 600 });
  await p.move({ 1: { x: 100, y: 540 } });
  await p.mouse("mouseMoved", { x: 200, y: 300 });
  const s = await p.ticks(3);
  expect([s.mouse.x, s.mouse.y, s.mouse.down, s.fingers.length, s.came]).toEqual([400, 600, 0, 1, 1]);
  expect((await p.ticks(5)).walker.z).toBeLessThan(s.walker.z);
  await p.up(1);
  await p.tap(p.tab(2));
  // A finger rests on one button while the mouse clicks another, which sends on the way down.
  await p.down(1, p.row(0));
  await p.ticks(2);
  await p.mouse("mousePressed", p.row(2), { button: "left", buttons: 1, clickCount: 1 });
  await p.until("the mouse has pressed", (s) => s.lamps === 0b100 && s.mouse.down === 1 && s.fingers.length === 1);
  await p.mouse("mouseReleased", p.row(2), { button: "left", buttons: 0, clickCount: 1 });
  await p.up(1);
  await p.until("and the finger", (s) => s.lamps === 0b101 && s.cancelled === 0);
});

play("a gamepad beside fingers: what was used last plays, and a finger brings the pad on the glass back", async (p) => {
  const pad = (buttons: number[], axes = [0, 0, 0, 0]) =>
    p.page.run(`void (pads = [{ connected: true, mapping: "standard", index: 0, id: "made up", axes: ${JSON.stringify(axes)}, buttons: Array.from({ length: 17 }, (_, i) => ({ pressed: ${JSON.stringify(buttons)}.includes(i) })) }])`);
  await pad([]);
  let s = await p.ticks(5);
  expect([s.family, s.pad_shown]).toEqual(["Touch", true]);
  await pad([0]);
  s = await p.until("its button jumps", (s) => s.jumps === 1 && !s.pad_shown);
  expect(s.family).toBe("GenericPad");
  await pad([], [0, -1, 0, 0]);
  await p.until("its stick walks", (s) => s.walker.z < -0.5);
  await pad([]);
  await p.until("it stands", (s) => s.walker.y === 0);
  // The first finger only brings the glass back.
  await p.down(1, { x: 100, y: 600 });
  s = await p.until("the glass is back", (s) => s.pad_shown && s.family === "Touch");
  await p.move({ 1: { x: 100, y: 540 } });
  expect((await p.ticks(3)).walker).toEqual(s.walker);
  await p.up(1);
  await p.down(2, { x: 100, y: 600 });
  await p.move({ 2: { x: 100, y: 660 } });
  await p.until("and the next one walks", (now) => now.walker.z > s.walker.z + 0.2);
  // It goes away while the glass is used, and nobody minds.
  await p.page.run("void (pads = [])");
  const gone = await p.ticks(20);
  expect([gone.family, gone.cancelled]).toEqual(["Touch", 0]);
  await p.up(2);
});

play("a game that takes no touches has the first finger as the left mouse button, as before", async (p) => {
  let s = await p.seen();
  expect([s.points, s.family, s.pad_shown, s.mouse.x]).toEqual([0, "KeyboardMouse", false, -1000]);
  // Without a touch screen the layout is as with a pixel to a point, and clear of nothing.
  const at = (x: number, y: number) => ({ x: x / DENSITY, y: y / DENSITY });
  const tab = (i: number) => at(s.w / 2 + (i - 1) * 108, 32);
  // Down and up at once: a tick still sees both.
  await p.down(1, tab(2));
  await p.up(1);
  await p.until("the tab is pressed", (s) => s.page === "List" && s.sent === 1);
  await p.until("the mouse has left", (s) => s.mouse.x === -1000 && s.mouse.down === 0);
  // It presses on the way down, as a mouse does, and a second finger is nobody.
  const row = (i: number) => at(s.w / 2, 64 + 8 + 24 + i * 56);
  await p.down(1, row(1));
  s = await p.until("the button is pressed", (s) => s.lamps === 2 && s.mouse.down === 1);
  expect([s.mouse.x, s.mouse.y]).toEqual([row(1).x * DENSITY, row(1).y * DENSITY]);
  await p.down(2, row(3));
  expect((await p.ticks(3)).lamps).toBe(2);
  await p.up(2);
  await p.up(1);
  await p.until("it is up", (s) => s.mouse.down === 0 && s.mouse.x === -1000);
  // A slider goes with it. The list is 480 wide, in the middle.
  const left = s.w / 2 - 240 + 8;
  await p.down(1, at(left + 50, row(4).y * DENSITY));
  await p.move({ 1: at(left + 400, row(4).y * DENSITY) });
  s = await p.ticks(2);
  expect(s.levels[0]).toBeCloseTo(400 / 464, 1);
  await p.cancel();
  s = await p.until("a cancelled one is up", (s) => s.mouse.down === 0);
  expect([s.came, s.cancelled, s.scroll]).toEqual([0, 0, 0]);
  // A pen that hovers is a mouse there.
  await p.mouse("mouseMoved", { x: 10, y: 500 }, { pointerType: "pen" });
  await p.until("the pen hovers", (s) => s.mouse.x === 20 && s.mouse.y === 1000 && s.mouse.down === 0);
}, UPRIGHT, "sandbox_start_plain");

play("what is drawn, for people to look at", async (p) => {
  await p.down(1, { x: 100, y: 600 });
  await p.move({ 1: { x: 120, y: 560 } });
  await p.down(2, p.jump());
  await p.ticks(6);
  await p.picture("sticks");
  await p.cancel();
  await p.turn(ASIDE);
  await p.until("it turns", (s) => s.w === 1720);
  await p.down(1, { x: 160, y: 300 });
  await p.move({ 1: { x: 190, y: 270 } });
  await p.picture("sticks_aside");
  await p.up(1);
  await p.turn(UPRIGHT);
  await p.until("and back", (s) => s.w === 800);
  await p.tap(p.tab(1));
  await p.tap(p.key(2, 0));
  await p.picture("map");
  await p.tap(p.tab(2));
  await p.tap(p.row(2));
  await p.down(1, p.row(6));
  await p.move({ 1: { x: 200, y: p.row(6).y - 100 } });
  await p.picture("list");
}, UPRIGHT, undefined, true);
