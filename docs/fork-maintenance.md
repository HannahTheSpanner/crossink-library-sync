# Fork maintenance notes

Where this fork stands against CrossInk, and what the next update has to
carry. The [README](../README.md) explains what the fork changes and why; this
file is the working state behind it. Update it in the same pull request as any
change that alters it: a new base version, a release, a branch, a decision.

Last updated: 2026-12-24

## Where things stand

| | |
| --- | --- |
| Base | CrossInk v2.1.0: upstream commit `1a79aeb7` (tag `v2.1.0`, 2026-12-23), imported as `0761a507` |
| FreeInk SDK pin | `f588436` (the same revision CrossPoint 2.1.0 pins) |
| Build platform | pioarduino platform 55.03.311 (Arduino core 3.3.11), pioarduino core 6.1.19, Arduino-wolfSSL 5.7.2 |
| Latest release | `v2.0.0-library-sync.3` (`44c8966`, 2026-12-04), on CrossInk v2.0.0 final, published as a pre-release. `v2.1.0-library-sync.1` follows from this base |
| Earlier releases | `v2.0.0-library-sync.1` and `.2` (`48a533d3`), pre-releases built on CrossInk's first v2.0.0 release candidate (`b8feaec`, imported as `49395b4d`). `.3` was built on v2.0.0 final (`2cdd6117`, imported as `e981fee`) |
| Device-only release | `v2.0.0-library-sync.2-picco.1`, from `feat/picco-beta2-display` (`0d581e47`); superseded, see Branches |
| Upstream beyond the base | CrossInk `development` at `c4d230cf`; CrossPoint `2.1.0` at `67cd59b8` (both read on 2026-12-24) |

## How an update works

Each CrossInk version arrives as one "Import CrossInk vX" commit whose tree is
exactly upstream's tag, with the previous fork head as its parent. The fork's
own commits are then re-applied on top, one feature group per commit. That
keeps upstream's history out of this repository and makes
`git diff <import commit> <head>` the exact fork delta
(`git diff --stat 0761a507 main` lists it once this base is merged).

Two things follow from that:

- Merge an update's pull request with a merge commit, not a squash. A squash
  folds the import commit into the fork's changes and the delta can no longer
  be read.
- The import commit removes every fork-only file, so the commits after it put
  them back. A file missing from the list below is missing from the fork.

## What the fork carries

One commit per group on top of the import, oldest first. The subject lines
are the ones to look for in `git log 0761a507..main`.

1. **Fixes taken early from upstream.** One commit, upstream's own change.
   Drop it as soon as the base contains it.
   - `fix: mirror brackets before reordering right-to-left text`: CrossPoint
     #4295 (`ec17c4e`). Not in CrossInk v2.1.0.
   The DNS cache patch (`scripts/patch_arduino_dns.py`) and the plugin
   download Range restart, carried here for v2.0.0, are part of v2.1.0 and
   were dropped in its port. The DNS patch refuses to build against any
   Arduino core other than 3.3.11, so a platform bump still forces a review
   of it, now upstream's.
2. **`feat: stream OPDS feeds of either format to a sink`.** The streaming
   mode of the Atom, JSON and combined feed parsers that library sync reads
   catalogues through, with its host tests.
3. **`fix: reserve a TLS record buffer for HTTPS on the X3 and X4`.**
   `src/network/TlsRecordReserve.*` and the fork's two patches in
   `scripts/patch_wolfssl.py` (the reserve, and the report that a server
   accepted small records). CrossInk sets `-DHAVE_MAX_FRAGMENT` itself from
   v2.0.0 final on; the fork no longer does. From v2.1.0 CrossInk also asks
   for a full-record input buffer itself (`SecureClient::reserveFullRecord()`,
   CrossPoint #4576 and CrossInk #992). That request goes through the same
   `GrowInputBuffer()` allocation the reserve hooks, asks for 16,704 bytes
   with no alignment on TLS, and so borrows the reserve's 16,709-byte block.
   Upstream decides when a connection needs a full record; the reserve
   supplies the memory on a fragmented C3 heap.
4. **`feat: report download status and share a free-space estimate`.**
   Additions to `src/network/HttpDownloader.*` and `RetryBackoff.h`.
5. **`feat: sync missing books from an OPDS catalogue`.** The sync activity,
   its SD-card queue and ledger, name matching, the browser's sync row and
   retries, the strings and the host tests. Rule that drives most of the
   porting work: a synced book is saved exactly as the OPDS Browser would
   save it, so when upstream changes how the browser fetches, names or saves
   a book, the sync follows. In v2.1.0 the browser's download path did not
   change; its feed fetch did (the entry array is freed before an HTTPS
   request without PSRAM and allocated when the body starts, and a linked
   search description is fetched only on search), and the fork's feed
   retries sit on top of that. Download progress keeps the fork's one
   refresh per 10 seconds. The English labels follow upstream's title case
   ("Sync Missing Books").
6. **`feat: build EB Garamond in as a scalable reader font on S3 readers`.**
   Plus the SD font pack description for the X3 and X4.
7. **`feat: build for the Metalio E-Ink 4 and emit a full image for the EEGO
   A4`.** The Metalio environments and app-side behaviour, and two lines in
   upstream's `[env:eego_a4]` that also emit a full-flash image. In v2.1.0
   the Metalio's sleep refresh and clean pass sit in upstream's
   `displayMonochromeSleepScreen()` and overlay gray-base helper.
8. **`ci: build and release the fork's images on CrossInk v2.1.0`.**
   `.github/workflows/build-firmware.yml`, `symbolize.yml`, the release body
   and release notes folder, and the Pages workflow limited to upstream.
9. **Docs.** README, the fork's `CHANGELOG.md` sections, `docs/user-guide.md`
   ("Syncing missing books"), `docs/installation.md`, `docs/index.md`,
   `docs/metalio-eink4.md`, `docs/eego-a4.md`, this file, and the release
   notes file for the version. The v2.1.0 port folds in the wording of
   pull request #8 (which A4 file is for which reader).
10. **`feat: default new OPDS servers to the server's filename`.** One
    default in `src/OpdsServerStore.h` (`useServerFilename = true`), the
    matching new-server default in `web/pages/settings.js`, and two lines in
    `src/OpdsServerStore.cpp` that keep stored and migrated servers off when
    the field is missing. Upstream's default is off, so its
    `OpdsServerStoreTest` and simulator smoke test are adjusted to set the
    toggle off explicitly. Drop it if CrossInk changes its own default.
11. **`fix: tell readers of the same model apart by their default name`.**
    `src/util/DefaultDeviceName.h` (tag from an FNV-1a hash of the factory
    MAC, and the 20-character fit), `getDefaultDeviceName()` in
    `src/CrossPointSettings.cpp` (upstream's model names moved unchanged into
    `modelDeviceName()`), and `test/default_device_name`. CrossInk already
    sends the Device Name setting as the KOSync `device` field; only its
    default was shared by every reader of a model (CrossPoint issue #2272).
    Drop it if upstream gives the default a per-reader part of its own.
12. **`feat: set the reader's network hostname`.** The `networkHostname`
    setting (System > Advanced, with a setter that stores the cleaned-up
    form), `src/util/NetworkHostname.h` (the clean-up rules, host tested in
    `test/network_hostname`), and `src/network/DeviceHostname.*`, which now
    owns upstream's `CrossPoint-Reader-<MAC>` DHCP default and the
    `crosspoint` mDNS default. Callers: `WifiSelectionActivity`,
    `PluginEvents` (its background connect never set a hostname), the web
    server and Calibre activities. Upstream tests adjusted:
    `BASE_SETTINGS_CAPACITY` +1, the smoke test's Advanced menu size, and
    `test/scripts/test_wifi_startup.py`, which now compiles the real
    `applyStationHostname()` (the fork's workflow runs it). On v2.1.0 the
    setting sits after upstream's Battery Logging, `BASE_SETTINGS_CAPACITY` is
    115 and 114 (one above upstream's), the Sync on Sleep join in
    `main.cpp` applies the hostname too, and the Wi-Fi harness stubs the
    connection timeout members v2.1.0 added (upstream does not run it).
13. **`fix: say when an OPDS page has more entries than the browser
    shows`.** CrossPoint 2.1.0's truncation notice (#4767, SDK #272),
    re-made for CrossInk's own `lib/OpdsParser` because CrossPoint's lives in
    the FreeInk SDK's parser. The Atom and JSON parsers count the listable
    entries that did not fit (`truncatedEntryTotal()`), and the OPDS Browser
    shows `src/util/OpdsTruncationNotice.h` above the button hints. Host tests
    in `test/opds_parser`, and the feed recovery harness checks the notice.
    Drop it once CrossInk's parser does the same. (Pull request #12 also
    carried the entry search-link fix; v2.1.0 has it as FreeInk SDK #275.)

## Decided in the v2.0.0 final port

- **EEGO Reader A4.** Upstream's `eego_a4` build replaced this fork's
  `eego-a4` port, and nothing of the port is carried except the full-flash
  image. The device type and board tag changed from `eego-a4` to `eego_a4`,
  so an A4 on `v2.0.0-library-sync.1` or `.2` needs one USB install
  (`docs/eego-a4.md`). Upstream's `scripts/test_eego_a4_release.py` runs in
  its pull request job and has to keep passing with the fork's two extra lines.
- **Metalio gestures and reader refresh.** v2.0.0 final decides these from
  capabilities, not device lists, so the Metalio entries the fork had added
  to those lists were dropped. The Metalio now follows upstream's rule for a
  touchscreen reader with no Home key or frontlight.
- **Wi-Fi connect crash.** Upstream's DNS patch (group 1) replaced this
  fork's own fix (`b03ce763` in pull request #4), by decision. Pull request
  #4 is superseded: its workflow is carried in group 8, its fix and its
  changelog entry (`63319394`) are not. It can be closed without merging.
- **SD font style filenames** (CrossPoint #4325, CrossInk development
  `fe3f579d`) was considered and left out. It applies to v2.0.0 cleanly, but
  its host test fails there: the fix relies on font collection (`.ttc`)
  handling in `lib/EpdFont/FontFileTypes.h` that only CrossInk development
  has. It arrives with the next CrossInk release.
- **Not taken from CrossPoint 2.1.0rc:** its TLS record reservation (this
  fork and CrossInk each have their own), embedded and custom UI fonts, sync
  on sleep, the controls and theme reworks, reader refresh changes, the
  OnePage board and Indic scripts. Each either conflicts with how CrossInk
  does the same thing or is a feature for CrossInk to adopt first.
- **Picco display branch.** Superseded, see Branches.

## Decided since

- **Metalio board tag** (2026-12-04). It stays `metalio-eink4` and is not
  renamed to CrossPoint's `metalio_eink4`. If CrossInk later adds a Metalio
  build under CrossPoint's name, adopting it will cost Metalio owners one
  install over USB, as it did on the A4.
- **Language and hyphenation packs** (2026-12-04). CrossInk's release builds
  are given a download address for them at build time
  (`CROSSINK_ASSET_BASE_URL`). This fork's builds are not given one, so packs
  are installed from the SD card (`docs/languages.md`). Font downloads are
  unaffected.
- **Server filename default** (2026-12-04). New OPDS servers start with Use
  Server Filename on (carry group 10). Existing servers are not changed.
- **CrossPoint 2.1.0** (2026-12-15). The fork stays a CrossInk fork: the
  next base was CrossInk's own 2.1.0, not CrossPoint 2.1.0 directly.
  CrossPoint's "Server filename" download format (#4751) is not taken: the
  per-server Use Server Filename toggle already does the same.

## Decided in the v2.1.0 port

- **TLS record reserve kept** (group 3). CrossInk v2.1.0's full-record
  reservation decides when a connection holds a 16 KB buffer but allocates it
  from the heap after Wi-Fi is up. The fork's reserve supplies that buffer on
  the X3 and X4, so the two compose; neither replaces the other.
- **Download progress cadence.** The fork keeps one progress refresh per 10
  seconds during a book download rather than v2.1.0's every 5% or 5 seconds,
  for the measured cost of each refresh during a sync (about 0.6 s on an X4
  Pro). v2.1.0 refreshes only the progress bar's window on panels that
  support it, so this may be worth measuring again.
- **EEGO A4 display.** v2.1.0 pins the FreeInk SDK revision the fork's A4
  test branch used and has its own Calibrate Display Voltage (System >
  Advanced), so the test branch is superseded and nothing of it is carried.
- **English label case.** The fork's labels follow upstream's title case
  (CrossInk `aee8fb7b`): "Sync Missing Books", "Sync Complete", "Sync
  Cancelled". Messages stay in sentence case.

## Next update

- Group 1: drop the bidi fix when CrossInk takes CrossPoint #4295.
- Group 13: drop it if CrossInk adopts the truncation notice.
- Watch `OpdsBookBrowserActivity::fetchFeed()` and `downloadBook()`, the
  settings capacity (`BASE_SETTINGS_CAPACITY`, where a three-way merge can
  silently drop the fork's increment when upstream adds a setting), and
  upstream's harnesses that the fork's workflow runs
  (`test/scripts/test_wifi_startup.py`, `test_opds_feed_recovery.py`).

## Open questions

- Neither the Metalio build nor this fork's EEGO A4 build has been run on
  hardware.
- Picco: text anti-aliasing on pages with images is now upstream's own
  implementation and has not been compared on a Picco with the one in
  `v2.0.0-library-sync.2-picco.1`.
- Version string. From v2.1.0 every image carries CrossInk's plain version
  (`2.1.0`, with a device suffix on the S3 readers), so the "Firmware" row in
  Settings > System > About cannot tell this fork from official CrossInk, or
  one release of the fork from another. Only the "Build / revision" row can:
  it shows the commit the image was built from. Giving the images the fork's
  own version would fix that, but Check for Updates compares that string with
  CrossInk's releases, so it needs thought first.
- Flash room for EB Garamond. On v2.1.0 the X4 Pro has 33 KB free and the
  A4 43 KB (see Flash headroom), against the font's 610 KB. If a CrossInk
  release no longer fits with the font built in, the choices are fewer
  built-in styles, a smaller character set, or the SD font pack on those
  boards as on the X3 and X4. Worth deciding before the next port.

## Flash headroom

Image sizes as built for the v2.1.0 port, with v2.0.0 final's for
comparison. Every board but the Picco has a 6,553,600-byte app partition, and
`scripts/check_firmware_size.py` fails the build when an image does not fit.

| Image | Size (bytes) | Free (bytes) | Free on v2.0.0 final |
| --- | ---: | ---: | ---: |
| X3 + X4 | 6,249,584 | 304,016 | 205,696 |
| X4 Classic | 6,371,168 | 182,432 | 250,784 |
| X4 Pro | 6,520,176 | 33,424 | 113,920 |
| Sticky | 6,418,144 | 135,456 | 206,720 |
| EEGO Reader A4 | 6,510,416 | 43,184 | 120,656 |
| Metalio E-Ink 4 | 6,484,640 | 68,960 | 134,720 |
| Picco (15,138,816-byte partition) | 6,518,752 | 8,620,064 | 8,685,968 |

The X4 Pro and the A4 are within 0.7% of their partition. CrossInk's next
release may not fit beside EB Garamond on them (see Open questions). The
X3 + X4 image shrank with v2.1.0's smaller C3 firmware.

EB Garamond's four built-in styles take 609,716 bytes of every image except
the X3 + X4 one, which does not carry the font.

## Building and CI notes

- Firmware is built by `.github/workflows/build-firmware.yml` on every push:
  host tests, seven firmware images and the EB Garamond SD font pack.
- Upstream's `CI (build)` also runs on pull requests: clang-format 21 over
  the whole tree, cppcheck on the `default` environment, upstream's EEGO A4
  contract tests and four firmware builds. All of it passed on v2.0.0 final
  with the fork's changes, so a red job there is a finding, not noise. (On
  the release-candidate base its cppcheck job failed on upstream's own
  files.) v2.1.0 also adds firmware recovery and plugin host checks to that
  job.
- Upstream's `scripts/test_wolfssl_buffer_growth.py` and
  `scripts/test_wolfssl_buffer_patch.py` pass with the fork's wolfSSL
  patches.
- Upstream's `I18nTranslationTest` fails here, because the fork's English
  strings are not in the community translation files. That is by design (new
  English keys do not need translations) and the fork's host test job does
  not select it.
- A working tree that has built this fork cannot go back to building upstream
  CrossInk without deleting `.pio/libdeps`: upstream's `patch_wolfssl.py`
  rejects wolfSSL sources carrying the fork's patches. The other direction
  works, including from a tree patched by `v2.0.0-library-sync.2`.

## Branches

- `main`: the released line.
- `fix/ntp-dns-race`: pull request #4, closed without merging on 2026-12-04
  (superseded, see above). Safe to delete; its commits stay reachable as
  `refs/pull/4/head`.
- `feat/picco-beta2-display`: the Picco-only release. Superseded by v2.0.0
  final: its SDK pin (`aad0749`) is an ancestor of the one above, the CrossInk
  display commit it ported is part of v2.0.0 final, and v2.0.0 final
  anti-aliases text on image pages in its own way. Nothing from it is carried.
  Safe to delete once a Picco has been checked on a v2.0.0 final build.
- `feat/a4-display-sdk-test`: an EEGO A4-only test build on v2.0.0 with the
  FreeInk SDK at `f588436` and Calibrate Display (2026-12-15). Never tagged.
  Superseded by v2.1.0, which pins the same SDK revision and has its own
  Calibrate Display Voltage. Safe to delete.
- `fix/opds-truncation-and-search-links`: pull request #12. Superseded by the
  v2.1.0 port, which carries its truncation notice (group 13); upstream has
  the search-link half. Close it without merging once the port is merged.
- `docs/full-image-wording`: pull request #8. Its wording is folded into the
  v2.1.0 port's docs; close it without merging once the port is merged.
- Merged, safe to delete: `chore/fork-maintenance`, `feat/crossink-v2.0.0`,
  `feat/crossink-v2.0.0-final`, `feat/ebgaramond-font`,
  `feat/metalio-eego-devices`, `feat/opds-library-sync`,
  `feat/sync-improvements`, `debug/symbolize-x4-pro`,
  `feat/default-server-filename`, `fix/unique-default-device-name`,
  `feat/network-hostname`, `docs/maintenance-decisions`.

## Releasing

Version tags are `v<CrossInk version>-library-sync.<n>`. Release notes live in
`.github/release-notes/<tag>.md` and the release job publishes them with the
images; [the README in that folder](../.github/release-notes/README.md) has
the details.
