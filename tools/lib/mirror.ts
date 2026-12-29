/** A site on this machine that speaks HTTPS and has the files of releases, for whatever installs them. Not on Windows, whose curl asks the system for certificates. */
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";

export type Mirror = { url: string; ca: string; stop: () => void };

/** Serves `files` by their paths, such as `v0.0.1/SHA256SUMS.txt`. The certificate goes into the folder `keys`. */
export function mirror(keys: string, files: (path: string) => Uint8Array | string | undefined): Mirror {
  if (!existsSync(join(keys, "cert.pem"))) {
    const made = Bun.spawnSync(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", "key.pem", "-out", "cert.pem", "-days", "2", "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost"], { cwd: keys, stderr: "pipe" });
    if (made.exitCode !== 0) throw new Error(`openssl made no certificate: ${made.stderr}`);
  }
  const server = Bun.serve({
    port: 0,
    tls: { key: readFileSync(join(keys, "key.pem")), cert: readFileSync(join(keys, "cert.pem")) },
    fetch(req) {
      const body = files(decodeURIComponent(new URL(req.url).pathname).slice(1));
      return body === undefined ? new Response("no", { status: 404 }) : new Response(body);
    },
  });
  return { url: `https://localhost:${server.port}`, ca: join(keys, "cert.pem"), stop: () => server.stop(true) };
}
