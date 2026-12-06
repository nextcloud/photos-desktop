# Testing

How the automatic checks run, here and in CI. The rules are in [SPEC §11](SPEC.md#11-testing-and-running); this page
is the how-to.

## One script

```sh
scripts/check.sh                 # macOS, Linux
scripts\check.ps1                # Windows, from a Developer PowerShell for VS 2022
```

`check.sh` runs, in this order: clang-format on the changed lines, the build with warnings as errors, clang-tidy on the
changed `.cpp` files, the qmllint ratchet, the unit tests, REUSE, a well-formedness check of the translation files, the
version check, and the layering check (`scripts/check-layering.sh`: no layer of SPEC §4.1 includes a header of one
above it; the `#include`s of `net/` in `src/ui` are counted against `scripts/layering-baseline` and may only become
fewer). Useful options:

| Option | Meaning |
|---|---|
| `--preset NAME` | A configure preset of `CMakePresets.json` (default `dev-debug`); the build is in `build/<preset>` |
| `--jobs N` | Parallel build and test jobs. On a shared machine, keep it low |
| `--base REF` | What "changed" is compared with (default: the merge base with `origin/main`) |
| `--steps a,b` | Only these steps: `format`, `build`, `tidy`, `qmllint`, `tests`, `reuse`, `translations`, `version`, `layering` |
| `--skip-format`, `--skip-tidy`, `--skip-qmllint`, `--skip-tests`, `--skip-reuse` | Leave a step out |
| `-- -DNAME=VALUE …` | Extra arguments for the configure step |

The last lines list what **passed**, what was **SKIPPED** and what **failed**. A step is skipped when its tool is not
installed (clang-format with `git clang-format`, clang-tidy, `reuse`); the script then ends with "no failures, but N
step(s) did not run", not with "all checks passed". With `CI=1` in the environment a missing tool is a failure.

`check.ps1` has the format, build, clang-tidy, test, REUSE and translation steps (no qmllint ratchet, no version
check) and the same kind of summary.

Tools: clang-format 23 (Homebrew's `clang-format`; CI installs the same major version, other majors format
differently), clang-tidy, `reuse` (`pipx install "reuse<6"`: CI's REUSE action is version 5, and version 6 objects to
SPDX tags quoted in three older files), `xmllint` or Python 3.

## What CI runs

`.github/workflows/build.yml`, on every pull request and push to `main` (and from `release.yml`):

| Job | What it does |
|---|---|
| Linux | `check.sh --preset ci --steps build,qmllint,tests -- -DNCP_REQUIRE_ALL_DEPS=ON` with every optional library installed (QtKeychain, libheif, LibRaw, Exiv2, libgphoto2, minizip), then starts the app with `--self-test` (offscreen) |
| Lint | `check.sh --preset ci --steps format,tidy,translations,version` against the pull request's base |
| Linux (ASan, UBSan) | The `asan` preset: build and the whole suite under the sanitizers |
| Windows | The `ci` preset with MSVC `/W4 /WX`, the unit tests, then the Windows-only tests on the runner's desktop with `NCP_REQUIRE_GPU=1` and `NCP_REQUIRE_MEDIA_BACKEND=1`, `windeployqt`, the Explorer integration test |
| Windows (installed app, updater) | Installs an MSI, starts the app (`--self-test`), the tray, the screen saver, the self-update to a newer MSI, and a same-version upgrade |
| macOS | `check.sh --preset dev-debug --steps build,tests`, then `--self-test` (offscreen) |
| REUSE | `reuse lint` (the REUSE action) |

Only CI does these: the Windows desktop-session tests and the installed-app job, the release packages
(`release.yml`), REUSE with the action's version of the tool. Only a developer's machine does these: runs against a
real server, and looking at the app through the automation interface.

The Linux, Windows and sanitizer jobs list the **test functions that skipped themselves** in the job summary
(`scripts/list-skipped-tests.sh`): a test without a GPU or a video backend passes for ctest, and the list shows what
did not really run. `check.sh` prints the same list after the tests.

## Unit tests

QtTest programs in `tests/`, one per `test_*.cpp`, registered in `tests/CMakeLists.txt` (count them with
`ctest --test-dir build/dev-debug -N`).

```sh
cmake --preset dev-debug && cmake --build build/dev-debug
ctest --test-dir build/dev-debug --output-on-failure -j 4
ctest --test-dir build/dev-debug -R test_store --output-on-failure      # one suite
build/dev-debug/tests/test_store -functions                             # QtTest's own options: list the functions,
build/dev-debug/tests/test_store <function> -v2                         # run one of them verbosely
```

- Every test has a time limit (`NCP_TEST_TIMEOUT`, a CMake cache variable; 600 s, 1800 s in the `asan` preset) and
  runs with `QT_QPA_PLATFORM=offscreen` and `NCP_DEV_SECRETS=1` (the file store, never the machine's keychain).
- The tests with time budgets or timing windows have the label `timing` and never run next to another test under
  `ctest -j` (`RUN_SERIAL`): `ctest -L timing` runs only them, `ctest -LE timing` leaves them out. Budgets measure the
  thread's CPU time (`tests/ThreadCpuTimer.h`), not the wall clock.
- **The mock server:** `tests/MockNextcloud.h` is just enough of a Nextcloud server, in the test's own process
  (files, albums, SEARCH, the Photos user config, system tags). Its `intercept` answers a request with another status
  (423, 503, …) and `before` sees each request first; the sync engine, outbox, offline and label-sync tests use it.
  Tests of single requests use the canned answers in `tests/fixtures/`. `enableLogin()` adds what a signing-in app
  asks for. `tests/TinyHttpServer.h` is a scriptable plain HTTP server (status, headers, an answer that never comes)
  for tests of the network layer.
- **UI tests:** `test_qml_components` runs `tests/qml/tst_*.qml` with Qt Quick Test (shared components on their own).
  `test_app_routes` (label `ui`, never next to another test) starts the built app offscreen as a child process with a
  profile in a temporary folder, signed in to the mock server, and drives it with `--automation` commands: every route
  of `MainView.qml`'s route table, the accessibility audit on the core pages, QML errors in its output, a prompt quit.
- **Windows-only tests** (`test_win_*`) skip themselves elsewhere. Parts that change the system (attach a virtual disk,
  move the mouse, set the screen-reader flag) run only on CI runners, or with `NCP_TEST_CHANGE_SYSTEM=1`.

Environment variables of the tests:

| Variable | Effect |
|---|---|
| `NCP_UI_TEST_OUTPUT=<file>` | `test_app_routes` writes what the app printed (its stderr) there |
| `NCP_REQUIRE_GPU=1` | `test_editgpu`: no GPU API is a failure instead of a skip |
| `NCP_REQUIRE_MEDIA_BACKEND=1` | `test_poster`, `test_editlive`, `test_film_audio`, `test_film_export`: no video backend is a failure instead of a skip |
| `NCP_TEST_OUTPUT_DIR=<folder>` | `test_film_export` and `test_editgpu` keep the files they make there |
| `NCP_GOLDEN_DUMP=<folder>` | `test_editgolden` writes its renders and difference maps there |
| `NCP_TEST_CHANGE_SYSTEM=1` | The Windows tests may change the system (see above) |

## Sanitizers

Some tests only walk a path that once crashed (closing the editor or the image pipeline while a worker still runs) and
end without an assertion of their own; they need AddressSanitizer to mean anything.

```sh
cmake --preset asan && cmake --build build/asan
ctest --preset asan -j 4
```

The `asan` preset is a Debug build of every target with `-fsanitize=address,undefined` (GCC or Clang; `NCP_SANITIZE`).
Its test preset sets `ASAN_OPTIONS` and `UBSAN_OPTIONS`: a report ends the test as failed, with a stack. Leak detection
is off (it is not available with Apple's Clang, and Qt's own allocations at exit have not been sorted out on Linux).
Qt and the other libraries are not instrumented.

## The qmllint ratchet

SPEC §12 wants no qmllint warnings; the tree has about 170 (Qt 6.12). Until they are gone,
`scripts/qmllint-ratchet.sh` keeps them from growing: it runs qmllint over the QML modules of a built tree, counts the
warnings per category and compares with `scripts/qmllint-baseline/qt-<major>.<minor>.txt`. A category with more
warnings than the baseline fails.

```sh
scripts/qmllint-ratchet.sh                        # compare (build/dev-debug)
scripts/qmllint-ratchet.sh --list unqualified     # the warnings of one category
scripts/qmllint-ratchet.sh --update               # after fixing warnings: lower the baseline, and commit it
```

qmllint finds different things from one Qt version to the next, so there is one baseline per Qt minor version.
Without a baseline for the Qt in use the script only reports and writes the counts to
`<build dir>/qmllint-counts-qt-<x.y>.txt`. CI builds with Qt 6.10: its Linux job uploads that file as the artifact
`qmllint-counts`; checking it in as `scripts/qmllint-baseline/qt-6.10.txt` turns the ratchet on in CI.

## Running the app for a check

- `nextcloud-photos --self-test` starts the app, loads the main window and Settings and quits: exit code 0, 1 when the
  window's QML does not load, 3 when a QML module or plugin is missing. CI and the release workflow run it for every
  build and package.
- `NCP_PROFILE=<name>` gives a run its own data folder and its own single instance.
- `PHOTOS_DEBUG_LOGIN='nc://login/server:<url>&user:<user>&password:<app password>'` signs a debug build in without the
  browser.
- **The automation interface** ([SPEC §11.3](SPEC.md#113-automation-interface)): a second start with the same
  `NCP_PROFILE` sends a command to the running app and prints the answer,
  `nextcloud-photos --automation "navigate albums"`, `--automation "screenshot /tmp/library.png"`. The commands are in
  `src/ui/qml/Automation.qml` and `OverlaysAutomation.qml` (a few are added by the part they drive, through
  `AutomationRegistry`). Debug builds always answer; release builds only with `NCP_AUTOMATION=1`.
- `NCP_LOOK=windows|kde|gnome` and `NCP_COLOR_SCHEME=dark|light` force a look.
- Development overrides (`NCP_DEV_OVERRIDES`, on in debug builds and builds with the tests, off in release packages):
  `NCP_POLICY_FILE`, `NCP_DEV_SECRETS`, `NCP_UPDATE_URL`.

## Manual checks

The per-platform manual checklist of [SPEC §11.4](SPEC.md#114-manual-test-plan) is not written as a file yet; the
list in the spec is what there is. What a release needs from a person is in
[RELEASE-CHECKLIST.md](RELEASE-CHECKLIST.md).
