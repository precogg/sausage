// KeyboardEvent.code to USB HID usage, independent of the active layout.
const hid = new Map<string, number>();
function series(first: number, codes: string) {
  codes.split(" ").forEach((name, i) => hid.set(name, first + i));
}
series(4, Array.from("ABCDEFGHIJKLMNOPQRSTUVWXYZ", (x) => "Key" + x).join(" "));
series(30, Array.from("1234567890", (x) => "Digit" + x).join(" "));
series(
  40,
  "Enter Escape Backspace Tab Space Minus Equal BracketLeft BracketRight Backslash IntlHash Semicolon Quote Backquote Comma Period Slash CapsLock",
);
series(
  58,
  "F1 F2 F3 F4 F5 F6 F7 F8 F9 F10 F11 F12 PrintScreen ScrollLock Pause Insert Home PageUp Delete End PageDown ArrowRight ArrowLeft ArrowDown ArrowUp",
);
series(
  83,
  "NumLock NumpadDivide NumpadMultiply NumpadSubtract NumpadAdd NumpadEnter Numpad1 Numpad2 Numpad3 Numpad4 Numpad5 Numpad6 Numpad7 Numpad8 Numpad9 Numpad0 NumpadDecimal IntlBackslash ContextMenu Power NumpadEqual",
);
series(104, "F13 F14 F15 F16 F17 F18 F19 F20 F21 F22 F23 F24");
series(224, "ControlLeft ShiftLeft AltLeft MetaLeft ControlRight ShiftRight AltRight MetaRight");
const special = new Map([
  ["Enter", 13],
  ["Escape", 27],
  ["Backspace", 8],
  ["Tab", 9],
  ["Delete", 127],
]);
const encoder = new TextEncoder();
const shifted = '!@#$%^&*()_+{}|:"~<>?';
const plain = "1234567890-=[]\\;'\x60,./";

export function inputs(canvas: HTMLCanvasElement, signal: AbortSignal, words: (at: number, n: number) => Uint32Array) {
  const queue = new Uint32Array(256 * 6);
  const float = new Float32Array(1),
    bits = new Uint32Array(float.buffer);
  function number(x: number) {
    float[0] = Number.isFinite(x) ? x : 0;
    return bits[0];
  }
  let count = 0,
    lost = 0,
    wantLock = false;
  const locked = () => document.pointerLockElement === canvas;
  let buttons = 0;
  const layout = new Map<string, string>();
  function push(type: number, a = 0, b = 0, c = 0, d = 0, e = 0) {
    if (count === 256) {
      // A lost key-up must never leave a key held indefinitely.
      lost += count;
      buttons = 0;
      count = 0;
      push(1, 0);
      push(1, +document.hasFocus());
    }
    queue.set([type, a, b, c, d, e], count++ * 6);
  }
  const text = (value: string) => {
    for (const ch of value) {
      const bytes = encoder.encode(ch);
      push(3, bytes.length, ...bytes);
    }
  };
  function key(e: KeyboardEvent) {
    const scan = hid.get(e.code) ?? 0,
      down = e.type === "keydown";
    const printable = [...e.key].length === 1;
    const altGraph = e.getModifierState("AltGraph");
    if (printable && !e.shiftKey && !altGraph) layout.set(e.code, e.key.toLowerCase());
    const index = e.shiftKey ? shifted.indexOf(e.key) : -1;
    const base = layout.get(e.code) ?? (index >= 0 ? plain[index] : e.key.toLowerCase());
    const code = special.get(e.code) ?? (printable ? base.codePointAt(0)! : 0x40000000 | scan);
    push(2, scan, +down, code, +e.repeat);
    if (
      down &&
      printable &&
      !e.isComposing &&
      !e.metaKey &&
      (!(e.ctrlKey || e.altKey) || e.getModifierState("AltGraph"))
    )
      text(e.key);
    if (!e.metaKey && !e.ctrlKey && [43, 44, 79, 80, 81, 82].includes(scan)) e.preventDefault();
  }
  window.addEventListener("keydown", key, { signal });
  window.addEventListener("keyup", key, { signal });
  window.addEventListener("compositionend", (e) => text(e.data), { signal });
  window.addEventListener(
    "blur",
    () => {
      buttons = 0;
      push(1, 0);
    },
    { signal },
  );
  window.addEventListener("focus", () => push(1, 1), { signal });
  function pointer(e: PointerEvent) {
    if (!e.isPrimary) return;
    const r = canvas.getBoundingClientRect();
    const x = canvas.width / r.width,
      y = canvas.height / r.height;
    push(
      4,
      number((e.clientX - r.left) * x),
      number((e.clientY - r.top) * y),
      number(locked() ? e.movementX * x : 0),
      number(locked() ? e.movementY * y : 0),
    );
    // Chord changes arrive as pointermove. DOM swaps middle and right.
    const mask = e.type === "pointercancel" ? 0 : e.buttons;
    const current = (mask & 25) | ((mask & 2) << 1) | ((mask & 4) >> 1);
    if (buttons & ~current) push(5, buttons & ~current, 0);
    if (current & ~buttons) push(5, current & ~buttons, 1);
    buttons = current;
    if (e.type === "pointerdown") {
      if (!locked() && e.isTrusted) canvas.setPointerCapture(e.pointerId);
      if (wantLock && !locked() && e.pointerType === "mouse") canvas.requestPointerLock?.()?.catch(console.warn);
    }
  }
  canvas.addEventListener("contextmenu", (event) => event.preventDefault(), { signal });
  for (const type of ["pointermove", "pointerdown", "pointerup", "pointercancel"] as const)
    canvas.addEventListener(type, pointer, { signal });
  canvas.addEventListener(
    "wheel",
    (e) => {
      const divisor = [100, 3, 1][e.deltaMode];
      push(6, number(e.deltaX / divisor), number(-e.deltaY / divisor));
      e.preventDefault();
    },
    { signal, passive: false },
  );
  signal.addEventListener("abort", () => {
    if (locked()) document.exitPointerLock();
  });
  const pads = new Map<number, number>();
  let next = 0;
  window.addEventListener("gamepaddisconnected", (e) => pads.delete(e.gamepad.index), { signal });
  return {
    sausage_web_input(at: number, n: number) {
      const out = words(at, n);
      out[0] = lost;
      out.set(queue.subarray(0, count * 6), 1);
      const used = count;
      lost = count = 0;
      return used;
    },
    sausage_web_pointer_lock(mode: number) {
      if (mode !== 2) wantLock = !!mode;
      if (!wantLock && locked()) document.exitPointerLock();
      return +locked();
    },
    sausage_web_gamepads(at: number, n: number) {
      const out = words(at, n);
      out.fill(0);
      let snapshots;
      try {
        snapshots = navigator.getGamepads?.() ?? [];
      } catch (error) {
        if (error instanceof DOMException && error.name === "SecurityError") return;
        throw error;
      }
      for (const p of snapshots) {
        if (!p?.connected || p.mapping !== "standard" || p.index >= 8) continue;
        if (!pads.has(p.index)) pads.set(p.index, ++next);
        let hash = 2166136261,
          buttons = 0;
        for (const c of p.id) hash = Math.imul(hash ^ c.charCodeAt(0), 16777619);
        for (const [bit, i] of [0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 8, 9, 12, 13, 14, 15].entries())
          if (p.buttons[i]?.pressed) buttons |= 1 << bit;
        out.set([pads.get(p.index)!, hash, buttons, ...[0, 1, 2, 3].map((i) => number(p.axes[i]))], p.index * 7);
      }
    },
  };
}
