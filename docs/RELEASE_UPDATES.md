# OrbisDesk release updates

[English](RELEASE_UPDATES.md) | [Español](RELEASE_UPDATES-es.md)

## Design

The hosted Steam Big Picture client starts checking for a newer OrbisDesk version in the background during startup,
after networking and the CA bundle are ready. This does not block startup or library loading. When a newer release is
found, a small banner appears in the top bar and points the user to Settings. Settings also has an **OrbisDesk updates**
row for a manual check and the download action.

Only published OrbisDesk releases are considered: drafts, CI artifacts, and releases for other tags are ignored. The
project currently labels its published beta releases as prereleases, so those published releases are eligible. The
newest matching release must have the `orbisdesk-NN.NN-<12-hex-SHA>` tag and an `OrbisDesk.pkg` asset with a published
SHA-256 digest.

The user confirms the download. It is saved as
`/data/pkg/OrbisDesk-NN.NN-<12-hex-SHA>.pkg.part` while downloading, then renamed to `.pkg` only after its size/ranges
and SHA-256 have been verified. Interrupted downloads resume from the partial file. The app never installs the PKG;
the user installs it through GoldHEN Package Installer. Release URLs and redirects are restricted to GitHub release
asset hosts.

## Current release-channel state

At implementation time, the repository's publishing workflow marked published OrbisDesk releases as prereleases.
The updater reads the published release list instead of GitHub's stable-only `releases/latest` endpoint, so the
published beta package can be offered while draft releases remain invisible.

## Update channel

Settings has an **OrbisDesk update channel** row above **OrbisDesk updates**. Left, right or Cross switches it between
two channels:

| Channel | Value shown | Releases considered | Downloaded as |
| --- | --- | --- | --- |
| Default | `RELEASES` | Published `orbisdesk-NN.NN-<12-hex-SHA>` releases, made from `main` (unchanged) | `/data/pkg/OrbisDesk-NN.NN-<sha>.pkg` |
| Dev | `DEV BUILDS` | Published `orbisdesk-dev-NN.NN-<12-hex-SHA>` prereleases, made from `dev` | `/data/pkg/OrbisDesk-dev-NN.NN-<sha>.pkg` |

The choice is saved on the console as `/data/orbisdesk/update-channel.txt` (`channel=dev` or `channel=default`). A
missing file or unrecognized value means that the user has not chosen: the channel is then the installed package's own,
`DEV BUILDS` for a dev build and `RELEASES` for any other. Someone whose first install is a dev build from GitHub
therefore keeps getting dev builds, and a console with published releases behaves exactly as before. The package
builder compiles the channel into the package (`HW_DEV_BUILD`, from `ORBISDESK_RELEASE_CHANNEL`; local builds count
as releases), and nothing is written until the user changes the setting. A saved choice always wins. **OrbisDesk
updates** shows the installed version, with `(dev build)` for a dev build. The
file belongs to the console: packages and `tools/upload-hardware.py` do not write it, so it survives upgrades and
uploads. Switching is refused while a check or download runs. A switch clears the last result and checks the new
channel at once. The top bar shows `DEV UPDATE NN.NN` for a dev build. Each channel ignores the other's tags.

A dev release exists only after a successful build. `Build PKG and release` dispatched on `dev` with `publish` checked
runs the same checks and clean product build as `main`. Its publisher job runs only when every required job has
succeeded. It creates the tag `orbisdesk-dev-<NN.NN>-<12-character SHA>` at the built commit and a draft prerelease
named `OrbisDesk dev NN.NN`, never marked latest. The draft is published only after the remote asset inventory and
every digest match. A failed, cancelled or running build therefore has no published release, and the updater never
sees it. Pushes to `dev` do not start this product workflow. Build-only runs (`publish` unchecked) publish nothing. The package's
`C:\orbis\licenses\SOURCE.txt` names the dev tag, because the workflow passes `ORBISDESK_RELEASE_CHANNEL=dev` to the
package builder. The publisher refuses a package whose recorded `release_tag` differs from the tag it would create.

The dev channel applies the same verification as the default channel: the asset must be `OrbisDesk.pkg` at the
expected GitHub URL, with a published size and SHA-256 digest; ranges are verified, and the whole file is hashed
before it is renamed from `.part`. A failed check, a failed download or a wrong size or hash is reported in Settings,
and the installed build stays as it is. Nothing is installed automatically.

The release list is read 100 entries per page, newest first. It is shared with the prebuilt dependency blocks and
the other channel. The check keeps the highest valid version for the selected channel across up to five pages, stopping earlier when a page has fewer than 100 entries. GitHub commit ordering does not guarantee package-version ordering.

Both channels share the SFO version counter, which is the workflow run number. Versions are therefore comparable
across channels. After switching back from a newer dev build, the default channel finds no newer release until one
is published.

## When it checks

This first implementation checks when the hosted Steam Big Picture client starts. It does not check during a Windows
desktop-only start, run on a schedule, or install updates automatically.

## Validation and console checks

```sh
python3 tests/test_steam_release_update_host.py
python3 -m unittest discover -s tools/ci -p 'test_*.py'
```

The host test compiles the actual updater functions with the pinned JSON parser, ASan/UBSan and simulated HTTP/storage. It checks channel separation, drafts/invalid packages, missing or invalid preferences, failed writes, busy operations, versions across pages, page failures and ownership transfer to an immediately completing worker. It does not publish or download real packages or establish PS4 acceptance.

Pending on console: open Settings, check RELEASES by default (DEV BUILDS and `(dev build)` with a dev package and no saved choice), switch to DEV BUILDS and verify persistence after restart; check that each channel offers only its releases and cannot change during a check/download. When a suitable published release exists, verify download to /data/pkg, visible errors and no automatic installation; switch back to RELEASES and check desktop and Big Picture responsiveness.
