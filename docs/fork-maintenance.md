# Fork maintenance notes

Where this fork stands against CrossInk, and what the next update has to
carry. The [README](../README.md) explains what the fork changes and why; this
file is the working state behind it. Update it in the same pull request as any
change that alters it: a new base version, a release, a branch, a decision.

Last updated: 2026-12-04

## Where things stand

| | |
| --- | --- |
| Base | CrossInk v2.0.0 release candidate: upstream commit `b8feaec` (2026-11-04), imported as `49395b4d` |
| FreeInk SDK pin | `684ea60` |
| Latest release | `v2.0.0-library-sync.2` (`48a533d3`), a pre-release |
| Device-only release | `v2.0.0-library-sync.2-picco.1`, from `feat/picco-beta2-display` (`0d581e47`) |
| Upstream now | CrossInk v2.0.0 final (`2cdd6117`), released 2026-11-25 |

No further releases are planned on the release-candidate base. The next
release follows the port to CrossInk v2.0.0 final.

## How an update works

Each CrossInk version arrives as one "Import CrossInk vX" commit whose tree is
exactly upstream's tag, with the previous fork head as its parent. The fork's
own commits are then re-applied on top, one feature group per commit. That
keeps upstream's history out of this repository and makes
`git diff <import commit> <head>` the exact fork delta
(`git diff --stat 49395b4d main` lists it today).

## Carry into the next update

Between the release candidate and v2.0.0 final, upstream changed 752 files,
including 44 of the 58 upstream files this fork modifies. The update is
therefore a port, group by group, not a merge.

- **Library sync, OPDS reliability, HTTPS on the X3 and X4, EB Garamond**
  (README sections 1 to 5): carry all of them, after reading how the OPDS
  browser now fetches, names and saves a book, because a synced book has to
  be saved exactly as the browser would save it.
- **Metalio E-Ink 4:** carry. Upstream has no Metalio build.
- **EEGO Reader A4:** upstream v2.0.0 has its own `eego_a4` build. Adopt it
  and drop this fork's `eego-a4` port, keeping only what upstream lacks.
- **Wi-Fi connect crash fix** (pull request #4, branch `fix/ntp-dns-race`,
  commit `b03ce763`): carry. Upstream v2.0.0 still starts SNTP the same way
  in `lib/TrustedTime`. Pull request #4 has not been merged and no release
  is planned from it; its commits stay reachable as `refs/pull/4/head` even
  if the pull request is closed and the branch deleted.
- **Symbolize crash workflow** (same pull request, commit `e7601c96`): carry,
  and correct its README paragraph. The rebuilt ELF hash did not match the
  one in the crash report the first time the workflow was used, so the result
  is judged by whether the trace is coherent, not by the hash.
- **Picco display work** (`feat/picco-beta2-display`): check whether upstream
  v2.0.0 already contains it (CrossInk commit `48d44219` and an SDK pin of
  `aad0749` or later). If so the branch is superseded, and text anti-aliasing
  on image pages is the part to re-check.

## Open questions

- Picco: should text anti-aliasing appear in one pass (a tuned waveform, or
  the image waveform for every page behind a setting)?
- The SNTP and DNS race behind the Wi-Fi connect crash has not been reported
  to CrossInk.
- Neither the Metalio build nor this fork's EEGO A4 build has been run on
  hardware.

## Branches

- `main`: the released line.
- `fix/ntp-dns-race`: pull request #4, not merged (see above).
- `feat/picco-beta2-display`: the Picco-only release. Not for merging into
  `main` as it stands, because its SDK pin changes display behaviour on every
  device.
- Merged, safe to delete: `feat/crossink-v2.0.0`, `feat/ebgaramond-font`,
  `feat/metalio-eego-devices`, `feat/opds-library-sync`,
  `feat/sync-improvements`, `debug/symbolize-x4-pro`.

## Releasing

Version tags are `v<CrossInk version>-library-sync.<n>`. Release notes live in
`.github/release-notes/<tag>.md` and the release job publishes them with the
images; [the README in that folder](../.github/release-notes/README.md) has
the details.
