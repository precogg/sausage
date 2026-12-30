// Keep at most one tick in flight, including across a browser freeze.
function timer() {
  let pending = false;
  self.onmessage = ({ data }) => {
    if (!data) {
      pending = false;
      return;
    }
    const period = 1000 / data;
    let due = performance.now() + period;
    function wake() {
      const now = performance.now();
      if (now >= due) {
        if (!pending) {
          pending = true;
          self.postMessage(1);
        }
        due += period * Math.max(1, Math.floor((now - due) / period) + 1);
      }
      setTimeout(wake, Math.max(1, due - performance.now()));
    }
    wake();
  };
}

export function createHiddenTickDriver(
  onTick: (now_ms: number) => void,
  hz = 60,
) {
  if (!Number.isFinite(hz) || hz <= 0 || hz > 1000)
    throw RangeError("invalid tick frequency");
  let worker: Worker | undefined;
  function visibility() {
    worker?.terminate();
    worker = undefined;
    if (!document.hidden) return;
    const url = URL.createObjectURL(
      new Blob(["(" + timer.toString() + ")()"], { type: "text/javascript" }),
    );
    try {
      const w = (worker = new Worker(url));
      w.onerror = (event) => {
        if (worker !== w) return;
        w.terminate();
        worker = undefined;
        console.error("Hidden tick worker failed", event.message || event);
      };
      w.onmessage = () => {
        if (worker !== w || !document.hidden) return;
        w.postMessage(0);
        onTick(performance.now());
      };
      w.postMessage(hz);
    } finally {
      URL.revokeObjectURL(url);
    }
  }
  function stop() {
    document.removeEventListener("visibilitychange", visibility);
    window.removeEventListener("pagehide", stop);
    worker?.terminate();
    worker = undefined;
  }
  visibility();
  document.addEventListener("visibilitychange", visibility);
  window.addEventListener("pagehide", stop);
  return stop;
}
