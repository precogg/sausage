# Security Policy

Sausage is early pre-alpha software (`0.0.x`) and is not yet recommended for security-sensitive production deployments.

## Reporting a vulnerability

Please **do not** open a public GitHub issue for security vulnerabilities.

Instead, report security issues privately using [GitHub Security Advisories](https://github.com/precogg/sausage/security/advisories/new) on `precogg/sausage`.

Please include:
- The affected Sausage version (`sausage --version`) or commit SHA, and platform (`linux-x86_64` / `windows-x86_64`).
- A clear description of the issue and minimal reproduction steps or proof-of-concept input.
- Any relevant diagnostics or logs.

## Security boundaries & known pre-alpha caveats

- **Installers & toolchain updates** (`tools/install/install.sh`, `install.ps1`, `sausage toolchain install`, `sausage update`): download over HTTPS via OS tools, verify dual SHA-256 digests, enforce monotonic release metadata (`sequence`) and revocation lists, and validate archive entries before extraction. Path traversal, archive escape, or digest bypass bugs are in scope.
- **Content packs & mods** (`.patty` reader in `packages/assets`, `packages/content`): untrusted pack/mod parsing bugs (OOB reads, zip/pack bombs, path escapes) are in scope.
- **Networking**: direct ENet play without Steam Datagram Relay is unencrypted unless sealed play ([ADR 0095](../docs/decisions/0095-sealed-play-over-enet.md)) is complete; matches with untrusted peers should use Steam Relay (`packages/steam`).
- **Blood upstream**: Sausage builds on [Blood](https://github.com/anomalyco/blood), whose pre-alpha ownership checker has known gaps and whose built-in cryptography/TLS packages are unaudited (see [Blood's security policy](https://github.com/anomalyco/blood/blob/HEAD/.github/SECURITY.md)).
