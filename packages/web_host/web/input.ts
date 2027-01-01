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

// What happened to a finger, as the last word of a record of type 7.
const MOVED = 0,
  DOWN = 1,
  UP = 2,
  CANCELLED = 3;

/** `size` is that of the view in pixels, as `InputFrame.view_w` and `view_h` have it. */
export function inputs(
  canvas: HTMLCanvasElement,
  signal: AbortSignal,
  words: (at: number, n: number) => Uint32Array,
  size: () => number[],
) {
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
  // Fingers, and pens that touch (ADR 0122). The game numbers them anew and says whether it wants them or a mouse.
  const fingers = new Set<number>();
  let touchable = navigator.maxTouchPoints > 0,
    view = [0, 0];
  function finger(id: number, what: number, x = 0, y = 0) {
    // Only the last place of each counts, so a game that stands still for a moment loses none.
    for (let i = count - 1; i >= 0 && queue[i * 6] === 7; i--) {
      if (queue[i * 6 + 1] !== id >>> 0) continue;
      if (what !== MOVED || queue[i * 6 + 4] !== MOVED) break;
      queue.set([number(x), number(y)], i * 6 + 2);
      return;
    }
    push(7, id, number(x), number(y), what);
  }
  function lose(id: number) {
    if (fingers.delete(id)) finger(id, CANCELLED);
  }
  const loseAll = () => [...fingers].forEach(lose);
  function touch(e: PointerEvent) {
    const id = e.pointerId;
    const r = canvas.getBoundingClientRect(),
      [w, h] = size();
    const x = ((e.clientX - r.left) * w) / r.width,
      y = ((e.clientY - r.top) * h) / r.height;
    if (e.type === "pointerdown") {
      touchable = true;
      // The screen may have turned since the last poll, which cancels those that were down before this one.
      if (w !== view[0] || h !== view[1]) push(8, w, h);
      view = [w, h];
      fingers.add(id);
      finger(id, DOWN, x, y);
      if (e.isTrusted) canvas.setPointerCapture(id);
    } else if (!fingers.has(id)) {
      // A pen over the glass is the mouse for a game that takes no touches, and nothing for any other.
      if (e.pointerType === "pen" && e.type === "pointermove") push(9, number(x), number(y));
    } else if (e.type === "pointermove") finger(id, MOVED, x, y);
    else if (e.type === "pointerup") {
      fingers.delete(id);
      finger(id, UP, x, y);
    } else lose(id);
  }
  // After `pointerup` and `pointercancel` it is no finger of ours any more, so only a capture that is lost early counts.
  canvas.addEventListener("lostpointercapture", (e) => lose(e.pointerId), { signal });
  window.addEventListener("blur", loseAll, { signal });
  document.addEventListener("visibilitychange", () => document.hidden && loseAll(), { signal });
  // Only CSS knows what to keep clear of, in a page whose viewport has `viewport-fit=cover`.
  const edges = document.createElement("div");
  edges.style.cssText =
    "position:fixed;visibility:hidden;pointer-events:none;padding:" +
    ["top", "right", "bottom", "left"].map((edge) => "env(safe-area-inset-" + edge + ",0px)").join(" ");
  document.body.append(edges);
  signal.addEventListener("abort", () => edges.remove());
  const edge = getComputedStyle(edges);

  function pointer(e: PointerEvent) {
    if (e.pointerType === "touch" || e.pointerType === "pen") return touch(e);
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
      lost = 0;
      return count;
    },
    /** The first `n` records were read. The others stay for the next poll. */
    sausage_web_input_done(n: number) {
      queue.copyWithin(0, n * 6, count * 6);
      count -= n;
    },
    /** Whether there is a touch screen, and how far to stay from the left, top, right and bottom of the canvas, in CSS pixels. */
    sausage_web_touch_screen(at: number, n: number) {
      const r = canvas.getBoundingClientRect();
      const safe = [
        parseFloat(edge.paddingLeft) - r.left,
        parseFloat(edge.paddingTop) - r.top,
        parseFloat(edge.paddingRight) - (innerWidth - r.right),
        parseFloat(edge.paddingBottom) - (innerHeight - r.bottom),
      ];
      words(at, n).set([+touchable, ...safe.map((x) => number(Math.max(0, x)))]);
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
