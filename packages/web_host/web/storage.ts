/** Saves and options in IndexedDB, for one tab at a time (ADR 0114, section 6). */
const STORE = "files";
const BACKUP = ".bak";
/** How long a page waits for the one before it to let go, as after a reload. */
const HANDOVER_MS = 1000;

/** `crc` says that the bytes are those that were written, and `whole` that the game could load them then. */
type Sealed = { bytes: Uint8Array; crc: number; whole: boolean };
type Loaded = { key: Uint8Array; data: Uint8Array; sound: boolean };
type Memory = { bytes(at: number, n: number): Uint8Array; text(at: number, n: number): string };

const table = Uint32Array.from({ length: 256 }, (_, i) => {
  for (let k = 0; k < 8; k++) i = i & 1 ? (i >>> 1) ^ 0xedb88320 : i >>> 1;
  return i;
});
function crc32(bytes: Uint8Array) {
  let c = ~0;
  for (const b of bytes) c = table[(c ^ b) & 255] ^ (c >>> 8);
  return ~c >>> 0;
}
const seal = (bytes: Uint8Array, whole: boolean): Sealed => ({ bytes, crc: crc32(bytes), whole });
const isWhole = (x: unknown) => !!sound(x) && (x as Sealed).whole;
/** What a record holds, if it is what was written. */
function sound(x: unknown): Uint8Array | undefined {
  const { bytes, crc } = (x ?? {}) as Partial<Sealed>;
  return bytes instanceof Uint8Array && crc32(bytes) === crc ? bytes : undefined;
}
/** A record that cannot be read counts as damaged. It does not end the transaction. */
const read = (request: IDBRequest) =>
  new Promise<unknown>((resolve) => {
    request.onsuccess = () => resolve(request.result);
    request.onerror = (e) => {
      e.preventDefault();
      e.stopPropagation();
      resolve(undefined);
    };
  });

function connect(name: string) {
  return new Promise<IDBDatabase>((resolve, reject) => {
    const request = indexedDB.open(name, 1);
    request.onupgradeneeded = () => request.result.createObjectStore(STORE);
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
  });
}
function preload(db: IDBDatabase) {
  return new Promise<Loaded[]>((resolve, reject) => {
    const files = db.transaction(STORE).objectStore(STORE);
    const keys = files.getAllKeys();
    keys.onerror = () => reject(keys.error);
    keys.onsuccess = () =>
      resolve(
        Promise.all(
          keys.result.map(async (k) => {
            const data = sound(await read(files.get(k)));
            return { key: new TextEncoder().encode(String(k)), data: data ?? new Uint8Array(), sound: !!data };
          }),
        ),
      );
  });
}
/** Replaces a record, or deletes it when there are no bytes. The one before becomes the backup in the same transaction, unless it is
 * damaged and the backup is not. Resolves once the browser has committed all of it. */
function commit(db: IDBDatabase, key: string, data?: Sealed) {
  return new Promise<void>((resolve, reject) => {
    const tx = db.transaction(STORE, "readwrite", { durability: "strict" });
    const files = tx.objectStore(STORE);
    let why: unknown;
    tx.oncomplete = () => resolve();
    tx.onabort = () => reject(why ?? tx.error ?? Error("The browser ended the transaction"));
    /** All of the changes, or none. */
    const change = (all: () => void) => {
      try {
        all();
      } catch (error) {
        why = error;
        tx.abort();
      }
    };
    if (!data) {
      change(() => {
        files.delete(key);
        files.delete(key + BACKUP);
      });
      return;
    }
    Promise.all([read(files.get(key)), read(files.get(key + BACKUP))]).then(([old, backup]) =>
      change(() => {
        if (sound(old) && (isWhole(old) || !isWhole(backup))) files.put(old, key + BACKUP);
        files.put(data, key);
      }),
    );
  });
}
const line = (error: unknown) => {
  const { name = "Error", message = String(error) } = (error ?? {}) as Partial<Error>;
  return name + "\n" + message;
};

/** Never rejects: a game without storage still runs, and hears why with its first write. */
export async function openStorage(gameId?: string) {
  const name = "sausage/" + gameId;
  /** Why it takes no writes: a name, a line end and a message. Empty in the tab that owns the saves. */
  let refusal = "";
  let db: IDBDatabase | undefined;
  let records: Loaded[] = [];
  let release = () => {};
  /** Another tab has started the game since. */
  let contested = false;
  const closed = new AbortController();
  const channel = new BroadcastChannel(name);
  channel.onmessage = () => (contested = true);
  /** Holds the lock until `release`. False when another tab has it. */
  function own() {
    return new Promise<boolean>((resolve, reject) => {
      const held = new Promise<void>((done) => (release = done));
      navigator.locks
        .request(name, { signal: AbortSignal.timeout(HANDOVER_MS) }, () => {
          resolve(true);
          return held;
        })
        .catch((error) => {
          if (error?.name === "TimeoutError") return resolve(false);
          // After the lock was given this means that somebody stole it.
          refusal ||= "SecondTab\nThe lock was taken away";
          reject(error);
        });
    });
  }
  try {
    if (!gameId) throw Error("game.json has no game_id");
    // Without locks two tabs could write over each other, so then nothing is written.
    if (!navigator.locks) throw Error("The browser has no Web Locks");
    if (!(await own())) {
      refusal = "SecondTab\nAnother tab has the saves";
      channel.postMessage("opened");
      // What this page has read is old once the other tab is gone.
      navigator.locks
        .request(name, { signal: closed.signal }, () => {
          refusal = "TabClosed\nThe other tab is closed";
        })
        .catch(() => {});
    }
    db = await connect(name);
    db.onversionchange = () => db!.close();
    db.onclose = () => (refusal = "Closed\nThe browser closed the database");
    records = await preload(db);
  } catch (error) {
    refusal = line(error);
    release();
  }

  let last: Promise<unknown> = Promise.resolve();
  let tickets = 0,
    pending = 0;
  const ended = new Map<number, string>();
  function write(key: string, data?: Sealed) {
    if (refusal || closed.signal.aborted) return 0;
    const ticket = ++tickets;
    pending++;
    last = last
      .then(() => commit(db!, key, data))
      .then(
        () => "",
        (error) => line(error) || "Error\n",
      )
      .then((said) => {
        pending--;
        ended.set(ticket, said);
      });
    return ticket;
  }
  return {
    state: () => ({ owner: !refusal, refusal, contested, pending }),
    /** Lets go of the saves once all that the game wrote is there. */
    close() {
      if (closed.signal.aborted) return;
      closed.abort();
      last = last.then(() => {
        channel.close();
        db?.close();
        release();
      });
    },
    imports(memory: Memory) {
      const tell = (said: string, at: number, n: number) =>
        new TextEncoder().encodeInto(said, memory.bytes(at, n)).written;
      return {
        sausage_web_storage_open(at: number, n: number) {
          const id = memory.text(at, n);
          if (gameId && id !== gameId) {
            // The page has the saves of another game.
            refusal = `Error\ngame.json has the game_id ${gameId}, and the game is ${id}`;
            records = [];
          }
          return records.length;
        },
        sausage_web_storage_info(i: number, at: number, n: number, info: number, words: number) {
          const { key, data, sound } = records[i];
          const some = key.subarray(0, n);
          memory.bytes(at, n).set(some);
          memory.bytes(info, words * 4).set(new Uint8Array(Uint32Array.of(some.length, data.length, +sound).buffer));
        },
        sausage_web_storage_copy(i: number, at: number, n: number) {
          memory.bytes(at, n).set(records[i].data);
          records[i].data = new Uint8Array();
        },
        sausage_web_storage_write: (key: number, k: number, at: number, n: number, keep: number) =>
          write(memory.text(key, k), keep ? seal(memory.bytes(at, n).slice(), keep === 1) : undefined),
        sausage_web_storage_poll(ticket: number, at: number, n: number) {
          const said = ended.get(ticket);
          if (said === undefined) return 0;
          ended.delete(ticket);
          return tell(said, at, n) + 1;
        },
        sausage_web_storage_refusal: (at: number, n: number) => tell(refusal, at, n),
        sausage_web_download(name: number, k: number, at: number, n: number) {
          const link = document.createElement("a");
          link.href = URL.createObjectURL(new Blob([memory.bytes(at, n).slice()]));
          link.download = memory.text(name, k);
          link.click();
          setTimeout(() => URL.revokeObjectURL(link.href), 60_000);
        },
      };
    },
  };
}
