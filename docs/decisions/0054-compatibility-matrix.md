# ADR 0054: A Compatibility Matrix Whose Results Expire

- **Date:** 2026-12-24
- **Status:** Accepted

## Context
Work on one platform breaks another, and nobody notices until someone runs it there. The mixer used `M_PI`, which the Windows headers hide, and `sausage dev` did not build on Windows until a person tried it. A list of ticked boxes would not have helped: the box was ticked before the change.

## Decision
1. **`compat/checks.toml` lists what has to work:** a command, or for a person what to look at, and the files it covers. Every package in the workspace has its tests as a check without being listed.
2. **A result belongs to the content it was made with,** not to a date or a commit. It keeps a hash of the check's command and of the committed files it covers, with all the packages they depend on. When one changes, the result is stale. A rebase does not make it so.
3. **Results are only recorded for a clean checkout.** Failures are recorded too.
4. **One file per platform,** `compat/results/<os>-<arch>.json`, so that machines do not get in each other's way.
5. **The matrix is printed, not committed.** `bun tools/compat.ts` makes it from the two, so it cannot be out of date.

## On each machine
```sh
git pull && bun tools/build_deps.ts
bun tools/compat.ts next      # what is stale, failed or was never seen here
bun tools/compat.ts run       # run it; the output of each is in .local/compat/
git add compat/results && git commit
```

After fixing a failure, commit the fix and run it again.

## Not solved here
- **One run at a time in a checkout.** Blood refuses a test run when another one starts beside it.
- **It finds breakage, it does not prevent it.** For that, a build on Windows and Linux would have to pass before a merge.
- **A new compiler does not make results stale.** The versions are in each result; `run --all` looks at everything again.
- **One result per platform.** Two GPUs or drivers on the same one are not told apart.
