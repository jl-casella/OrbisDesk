# Compatibility reports and site

[English](COMPATIBILITY_REPORTS.md) | [Español](COMPATIBILITY_REPORTS-es.md)

**Status, 2026-12-05: deployed.** The site is at <https://jl-casella.github.io/OrbisDesk/>, published by GitHub
Pages from GitHub Actions. There are no accepted reports yet. The tests below pass on the host.

Players report which Windows games work on OrbisDesk and with which settings. Reports arrive as GitHub issues, a
maintainer accepts them, and a static page on GitHub Pages lists them with the version each one was tested on.
Submitting needs a GitHub account but no git.

## Submitting a report

Open a new issue with the **Compatibility report** form (`.github/ISSUE_TEMPLATE/compat-report.yml`), or use **Report a
game** on the site. The form asks for:

- The game: name, executable file name (no folder), Steam app id for Steam games, and where it comes from (`steam`,
  `retail-disc`, `other`). GOG is not supported yet.
- The result: `works`, `playable-issues`, `menus-only` or `does-not-start`.
- OrbisDesk's version (shown on the loading screen, `NN.NN`) and release label, the console model (`ps4`, `ps4-slim`,
  `ps4-pro`) and firmware.
- The settings used, with the words OrbisDesk stores:

| Setting | Where it is set | Values |
| --- | --- | --- |
| Architecture | the program | `32`, `64`, `dos`, `unknown` |
| Execution mode | winecfg → Applications ([pw_execution_mode.h](../platform/ps4/pw_execution_mode.h)) | `auto`, `guest`, `separate`, `exclusive`, `translator` |
| Steam launch mode | Big Picture → Triangle → Launch mode ([STEAM_BIG_PICTURE.md](STEAM_BIG_PICTURE.md)) | `direct`, `api`, `coldclient`, `compat`, `online` |
| Steam launch executable | Big Picture → EXECUTABLE | a path inside the game folder |
| DLL overrides | winecfg → Libraries (`AppDefaults\<exe>\DllOverrides`) | `dll=order`, order `native`, `builtin`, `native,builtin`, `builtin,native`, `disabled` |
| Renderer | L3+R3 → GRAPHICS → RENDERER ([OVERLAY_MENU.md](OVERLAY_MENU.md)) | `default`, `dxvk-vulkan`, `dxvk-gl`, `wined3d-vulkan`, `wined3d-gl` |
| FPS limit | L3+R3 → PERFORMANCE | `30` (default), `off`, `60`, `auto` |
| Frame generation, stretch, swap sticks, swap A/B and X/Y, right stick mouse | L3+R3 | on or off |
| Controller | L3+R3 → CONTROLS | `generic`, `x360`, `xone`, `dualsense` |
| Cursor | L3+R3 → CONTROLS | `game`, `always`, `hidden` |
| Key mapping | L3+R3 → CONTROLS → KEY MAPPING | `none`, `default`, `custom` |
| Registry seed entries | `registry.seed` in the game folder | section and value name only |

- An optional comment, plain text, at most 500 characters.
- An optional gameplay video: a YouTube link (`youtube.com/watch`, `youtu.be`, `/shorts/` or `/live/`). Only the video
  id is kept, stored as `https://www.youtube.com/watch?v=<id>`; the site links to it and embeds nothing.

A registry seed entry records **where** a value goes, never the value. Some values are CD keys (Half-Life's
`HKCU\Software\Valve\Half-Life\Settings "Key"`); a line with a value is rejected.

The **OrbisDesk settings snippet** field takes a line such as
`odc1;exe=mdk.exe;bits=32;mode=translator;dll=dxgi:native,builtin;fps=30;fg=0` and overrides the matching fields. The
site's **Copy settings** button and OrbisDesk's [SHARE SETTINGS](#exporting-settings-share-settings) produce it.

## What is checked

[compat_report.py](../tools/compat_report.py) parses the issue and runs the same checks in every step:

- every choice must be one of the values above; versions `NN.NN`, firmware like `12.50`, executable names without a
  folder, DLL names and orders, at most 16 DLL overrides and 16 seed entries;
- the privacy box must be ticked;
- free text must not contain an email address, IP or MAC address, a Steam account id, a user folder path (`\Users\`,
  `/home/`), something shaped like a product key or a long token, or words such as PSN, console id or account id. The
  answer names the field, never the matched text;
- the comment must be plain text, without HTML.

The stored report keeps the issue number, not the submitter's name. The issue itself stays on GitHub as the public
trace.

## Review flow

1. **Compatibility report check** ([compat-validate.yml](../.github/workflows/compat-validate.yml)) runs when a report
   issue is opened, edited or reopened. It labels it `compat:valid` or `compat:needs-fix` and keeps one comment with the
   problems. Editing the issue checks it again.
2. A maintainer reads it and adds `compat:accepted`.
3. **Compatibility report ingest** ([compat-ingest.yml](../.github/workflows/compat-ingest.yml)) checks that the person
   who added the label has write access, validates the report again, writes
   `compat/reports/<slug>/<issue>.json` (`<slug>` is `steam-<app id>` or the executable's name), commits it to the
   `compat-data` branch, starts the site build and closes the issue. The first accepted report creates the branch.
4. **Compatibility site** ([compat-pages.yml](../.github/workflows/compat-pages.yml)) takes the page and its tools
   from `dev` and the reports from `compat-data`, tests, builds and deploys.

### Where the data lives

Accepted reports live only on `compat-data`, a branch that shares no history with the code. Nothing is committed to
`dev` and no pull request is opened, so the PR checks and the platform matrix never run for a report, and builds that
track `dev` keep their source revision. A push to `compat-data` starts no workflow at all.

To correct or remove a report, commit the change to its file on `compat-data`, then run **Compatibility site** by
hand (Actions → Compatibility site → Run workflow). The build validates every file again and fails on an invalid one,
leaving the previous page online.

The issue text never reaches a shell command: the workflows hand the event file to the Python tool.

## The site

[site/](../site/) is plain HTML, CSS and JavaScript with no external libraries.
[build-compat-site.py](../tools/build-compat-site.py) copies it, draws the app's PKG icon with [make-app-icon.py](../tools/make-app-icon.py) as `icon.png` (so no image is committed) and writes `compat.json`. The page has English and
Spanish text, search, and filters by status and source. Report text is inserted as text, never as HTML. Each game opens
its settings, taken from the newest report that works (so a regression report doesn't hide the setup that worked), and
its history by version with links to the issues.

### Your version

Every report records the version it was tested on. The visitor chooses **Your version** (by default the latest public
release; the page remembers the choice in the browser), and each game shows a verdict:

| Reports, ordered by version | Verdict |
| --- | --- |
| Newest report is on your version and works | Tested on your version |
| Newest report is older than your version and works | Works since the first version of its working run |
| Works on your version, and on every newer one reported | Works on your version |
| Works only on versions newer than yours | Update to the first public release that works, or later |
| Works only on a newer development build | Works on development build X; not in a release yet |
| Works on your version, fails on a newer one | Don't update: regression in X |
| Works on a newer public release, fails on a later one | Update to X; regression in Y |
| Newest report at or below your version fails, an older one worked | Regression in X; worked on Y |
| No report works | No working version reported |
| Nothing reported at or below your version, nothing newer works | No report for your version |

"Works" counts `works` and `playable-issues`. When a game's newest report is older than the latest public release, the
row also says it was not retested on that release.

**Public releases and development builds.** The site build reads the public versions from the
`orbisdesk-NN.NN-<sha>` release tags (on 2026-12-05: 04.30, 04.37, 04.42). Local and hardware test builds use their own
numbering (for example 05.73), so the page never asks a visitor to update to a version that is not a public release,
and marks such versions as development builds in the selector. Versions are still compared as numbers, so a report on
a development build counts as newer than every lower public release.

## Exporting settings: SHARE SETTINGS

**Status, 2026-12-05: implemented, tested on the host only; not built into a package and not tried on a console.**

L3+R3 → SYSTEM → **SHARE SETTINGS** shows the selected EXE profile's settings as a QR code of this form, and writes
the same text to `C:\orbis\compat\<exe>.txt`. Scan it with a phone: the form opens with the EXE, the OrbisDesk
version and release, and the **OrbisDesk settings snippet** filled in. The player still chooses the game's name, the
result, the console model and firmware. See [the overlay menu](OVERLAY_MENU.md#share-settings) for the screen.

- **What it contains:** the EXE name (left out when the form would refuse it), the architecture the overlay knows,
  the execution mode, the DLL overrides, the renderer (32-bit programs), FPS limit, frame generation, stretch,
  controller, cursor, the stick and button swaps, right stick mouse, whether a key mapping file exists
  (`custom` or `none`), and the version and release.
- **Where the registry values come from:** Explorer's registry worker, the one RENDERER uses, reads the execution mode
  as winecfg does (a per-path profile under `HKCU\Software\OrbisDesk\Execution` whose path ends in the EXE name, then
  `AppDefaults\<exe>\OrbisExecutionMode`, then `OrbisRunsAlone`) and the values of `AppDefaults\<exe>\DllOverrides`.
  `d3d8` and `d3d9` are left out: RENDERER owns them. Two paths with the same EXE name and different modes give no
  mode. With no answer within three seconds, the screen and file say the mode and DLL overrides were not read.
- **What it never contains:** paths, registry seed values, account names, tokens, IP addresses or console ids.
- **The QR code:** OrbisDesk's own encoder ([hw_qr.h](../native/hw_qr.h)), byte mode, level M (L when M does not
  fit), up to version 20. A typical form link is about 210 characters, version 15. A link too long for version 20
  falls back to a QR code of the snippet alone; the file always has both.
- **Steam titles:** the Steam launch mode lives in the game's folder, which the overlay does not read; choose it in
  the form.

## Enabling it (maintainer, once)

- Settings → Pages → Source: **GitHub Actions**.
- The ingest workflow pushes to `compat-data` with the workflow token. If that branch is ever protected, allow
  GitHub Actions to push to it.
- The check workflow creates the `compat:valid`, `compat:needs-fix` and `compat:accepted` labels on its first run; the
  form adds `compatibility`.

## Tests

```sh
python3 tests/test_compat_report.py
python3 -m unittest tools/ci/test_pr_scope.py
```

They cover form parsing (including GitHub's code-block rendering of text areas), the snippet, every rejection, the
privacy patterns, and the site build with releases and an invalid file. The verdict logic in `site/app.js` was checked
in a browser with sample data that was not committed. The ingest workflow's branch step was run against a local bare
repository: the first report creates `compat-data`, the next one adds to it, and accepting the same report again
commits nothing. A pull request that only changes the site's own files on `dev` skips the platform matrix
([pr_scope.py](../tools/ci/pr_scope.py)).
