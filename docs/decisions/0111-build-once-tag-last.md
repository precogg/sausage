# ADR 0111: Build a Release Once, and Tag It Last

- **Date:** 2026-12-27
- **Status:** Proposed
- **Builds on:** [ADR 0054](0054-compatibility-matrix.md), [ADR 0104](0104-releases-versioning-and-installation.md)
- **Amends:** [ADR 0104](0104-releases-versioning-and-installation.md), section 7: what starts `release.yml`, and what has to hold before it publishes

## Open questions

1. **Publish with a command of its own, or at the end of the run that builds?** A command of its own can wait until somebody has looked at the run. An input `publish: true` is one step less, but has to be chosen before anybody knows whether the build is good. *(Recommended: a command of its own.)*
2. **Does somebody have to approve in GitHub as well?** ADR 0104 has an environment `release` for that. The command already names one run and one version, so an approval asks the same question again. *(Recommended: no.)*

## Context

**The tag comes first today.** Pushing `vX.Y.Z` starts [release.yml](../../.github/workflows/release.yml), which builds, tests and publishes. Started by hand, the same workflow does all of that but publishes nothing. So whoever wants to know that a commit is good before tagging it pays for everything twice.

What that cost for 0.0.1, all on commit `1ff70eef`:

- The [trial run](https://github.com/precogg/sausage/actions/runs/52218215843) took 44 minutes. Linux and Windows were done after 10. GitHub had no Mac free, dropped the job, and it had to be started again. The Mac job itself took 12 minutes.
- The trial passed and left three archives, which GitHub keeps for 90 days. Nothing could publish them.
- The tag then started [the same jobs on the same commit](https://github.com/precogg/sausage/actions/runs/52223685120), and needed a Mac again.

**A tag that comes first can also be left without a release.** If the build then fails for a reason in the code, `v0.0.1` names a commit that was never released. The tag has to be moved, or the version skipped.

**The two guards are not what ADR 0104 describes.** The variable `SAUSAGE_PUBLIC` stood for one review before the first public release. It is `yes` now and stays so. The environment `release` had not been set up when 0.0.1 was tagged, so no approval was asked for.

**What others do:**

- [Blood](https://github.com/anomalyco/blood/blob/dev/docs/releasing.md) is released by a command, not by a tag. Its [publishing script](https://github.com/anomalyco/blood/blob/dev/.github/release/compiler-publish.sh) uploads a draft, checks what was uploaded, creates the tag, and only then makes the draft public. It never replaces a version that is out.
- [Bloodshot](https://github.com/anomalyco/bloodshot/blob/dev/.github/workflows/release.yml) also starts by hand and tags after publishing. It has a `check` mode that builds and signs without publishing.
- Both build again for the real release after a trial. We go one step further, and publish the files of the trial.

## Decision

This is repository tooling. It is in no ring, module tier or reload tier, and no package of the engine changes.

### 1. `release.yml` builds and tests, and nothing else

- It starts by hand. The trigger on `v*` tags goes, and so do the jobs `publish` and `site`, the check of the tag's name, and `SAUSAGE_PUBLIC`.
- Every run is a candidate. If it is green, its archives can be published. If not, there is nothing to clean up.
- "Green" means that the run as a whole succeeded. No list of jobs has to be kept up to date for it, unlike `publish.needs` today. No job in this workflow may be skipped by an `if:`, as GitHub counts a skipped job as passed.
- When one job fails for a reason outside the code, "Re-run failed jobs" repeats only that job. The other archives stay.

### 2. `publish.yml` makes one green run public

```sh
gh workflow run release.yml --ref main
gh workflow run publish.yml --ref main -f run=52218215843 -f version=0.0.2
```

It builds no archive. It takes those of the run that is named, and stops before it changes anything unless all of this holds:

- The run is one of `release.yml` in this repository, started by hand on `main`, and it succeeded.
- Its commit is in the history of `main`, and `VERSION` there is the version that was typed.
- It has exactly the archives of Linux, Windows and macOS for that version. (`describe` in [package.ts](../../tools/lib/package.ts) accepts any number of them today.)
- No release of that version is out. A tag of that version may exist only on the same commit.
- The files in `.github/workflows` are the same in that commit and on `main`. Blood checks this too: GitHub may refuse to let a workflow's own token tag a commit whose workflows differ.

### 3. The order in `publish.yml`

1. Upload the archives, `SHA256SUMS.txt` and the notes to a **draft** release, which nobody else sees.
2. Compare the size and SHA-256 of what GitHub has with what the run made.
3. Create the tag `vX.Y.Z` on the run's commit.
4. Make the draft public.
5. Download everything without a login and compare it again, as today.
6. Add the release to the branch `release-site`, `stable.json` included, and deploy `sausage-engine.org`.

The tag comes after everything that can fail on our side, but before steps 5 and 6. Step 5 needs a public release, and a public release needs its tag.

**Running it again is safe.** Each step first looks whether it is done, with the same bytes, and goes on if so. If the bytes differ, it stops. A public file is never replaced. This changes two things: `gh release upload --clobber` is only used on a draft, and `addToSite` in [site.ts](../../tools/lib/site.ts), which refuses a version that is out already, accepts one that is identical.

### 4. What stays as in ADR 0104

`stable.json` still goes last, with its growing `sequence`, and only one release is published at a time. Archives, digests, installers and `sausage toolchain` do not change. The jobs that build still have no right to write. After a release, `main` still moves to the next version at once.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `tools/release.ts publish` with the checks of section 2 and the order of section 3; `addToSite` accepts an identical release; `describe` can require all three archives | User accepts ADR 0111 | `bun test ./tools/`: each check refuses its own bad case; a publish that stops after any step finishes when it is run again; other bytes under the same version are refused | planned |
| 2 | `publish.yml`; `release.yml` without its tag trigger, `publish` and `site`; [ARCHITECTURE.md](../ARCHITECTURE.md) and ADR 0104 say so | Slice 1, and 0.0.1 is out | In a scratch repository, a green run is published from its own archives, the tag appears only after the draft was checked, and a red run and a run of another branch are refused | planned |
| 3 | 0.0.2 is released this way | Slice 2 | One run of `release.yml` on the released commit; `install.sh` gets 0.0.2 from sausage-engine.org | planned |

## Alternatives considered

- **Keep the tag first and skip the trial:** One run too, and nothing to build. But each failure in the code leaves a tag to move, and the first public step happens before anybody knows whether the commit is good.
- **Let the tag's run fetch the archives of an earlier green run:** Also builds once. But then a pushed tag either publishes in a minute or builds for an hour, depending on what it finds.
- **`publish: true` on `release.yml`:** What Blood does. Simple, but after a trial everything is built again.
- **Always stop before publishing and wait for an approval in GitHub:** One workflow and one run. But the guard is then a setting outside the repository. If it is missing, as it was for 0.0.1, every green trial is published.
- **release-please:** It works out versions and notes from commit messages. It says nothing about how often we build.

## Limits & risks

- **Pre-mortem: the wrong run is published.** Somebody copies the number of an older run. *Mitigation:* the version has to be typed too, and `publish.yml` shows the commit. Two green runs of one version still look alike, so the newest is not picked by itself.
- **Pre-mortem: the workflow's token may not create the tag.** Not tried here yet. *Mitigation:* the scratch repository in slice 2 shows it. Whoever publishes can also push the tag themselves: it starts nothing any more, and step 3 accepts it.
- **Pre-mortem: `publish.yml` has a fault, and its fix on `main` makes the workflows differ from those of the green commit.** *Mitigation:* the same tag, pushed by hand. Then no new build is needed.
- **A green run gets old.** Its archives are gone after 90 days, and it does not have what came to `main` later.
- **A new trust between workflows.** `publish.yml` believes archives that another run made. The checks in section 2 limit that to runs of `main` in this repository. Whoever may push to `main` could already publish anything.
- **This does not make GitHub faster.** A Mac can still be missing, and package servers can still be slow. But that now costs one job, and not a second run of everything.
