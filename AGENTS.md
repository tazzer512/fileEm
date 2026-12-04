# AGENTS.md

Guidance for coding agents working on fileEm, a cross-platform (Linux, macOS, Windows) JavaFX file
explorer with an Explorer-style tree + detail list and an optional Commander-style second side.
User-facing features and shortcuts are in `README.md`.

## New features: C++ only

Since 2026-12-02, **new features are built only in the C++/Qt app** (`cpp/`, branch `cplus`). Don't add them to the
Java app (`src/`) or the Rust app (`crates/`), and don't plan them in `MIGRATION.md`. Those two get only fixes
that keep them building and their tests green (and the shared files they read, such as icons, stay consistent).

- Test a C++-only feature with C++ tests (Catch2 unit tests, e.g. `cpp/tests/unit/preview_pane_test.cpp`), not
  Java tests or `spec/features` scenarios: the Gherkin features describe the Java app's behaviour, which the port
  must match. Never change them for a C++-only feature.
- Document it in `CPP.md` and mark it "(C++ only)", like the preview's video, PDF and 3MF parts.
- Ignore older wording below that asks for a feature in all three apps: the rule above takes precedence over it.

## Shell commands: use rtk wherever possible

[rtk](https://github.com/rtk-ai/rtk) is a CLI proxy that trims command output before it reaches the
agent's context (fewer tokens, same information). **Use it for every command it has a filter for**,
in all three apps (Java, Rust, C++) and for git, GitHub and searches; fall back to the plain command
only where rtk isn't installed or a rule below says so:

- Check once per session: `command -v rtk`. If it's missing, run every command below without the
  `rtk` prefix. Never install it or change hooks yourself; never make the build, CMake presets,
  CI or scripts depend on it (documented commands in `CPP.md`, `RUST.md` and CI stay plain).
- A Claude Code `PreToolUse` hook (`rtk hook claude`) may already rewrite Bash commands to rtk; then
  plain commands are filtered automatically. Writing the `rtk` prefix yourself is still right (it
  works without the hook and in other agents). `rtk gain` shows what it saved.
- What to run through rtk:
  - **git / GitHub**: `rtk git status|diff|log|show`, `rtk gh pr|run|issue ...`.
  - **Searching and reading**: `rtk grep` / `rtk rg` / `rtk find` for searches with many hits,
    `rtk ls` / `rtk tree`, `rtk log <file>` (deduplicated logs), `rtk wc`, `rtk diff a b`.
  - **Java**: `rtk err mvn -q compile` (only errors and warnings; a clean compile prints nothing).
  - **Rust**: `rtk cargo build|test|clippy ...` (compact output, failures and warnings kept).
  - **C++**: `rtk err cmake --build --preset <p>` and `rtk ctest --preset <p>` (summary plus each
    failure's output); details in `CPP.md` → "rtk".
  - Short, quiet commands (`mkdir`, `mv`, `command -v`) gain nothing; plain is fine.
- Exception, Maven tests: **don't** use `rtk test mvn test` (it keeps only the last lines, which
  are test log noise, and drops the summary) or `rtk err` (a green run prints nothing). Filter
  instead; this works with or without rtk:
  `mvn test 2>&1 | grep -E "Tests run:|FAIL|ERROR\]|BUILD" | tail -15`
  and rerun the failing class plainly (`mvn test -Dtest=Name`) to read a failure in full.
- If filtered output hides something you need (a full stack trace, a complete diff before
  committing, a failing test's full log), read it with `rtk recall <id>` (the id is in the
  output's footer) or rerun it unfiltered with `rtk bypass <cmd>`.
- Test results are still reported faithfully: the rules under "Tests are mandatory" apply unchanged.

## Rust port (branch `rust`)

A Rust + Slint port is in progress next to the Java app (`crates/`, Cargo workspace at the
root). The Java app in `src/` stays the complete version until the port is finished; don't
remove or break it.

- **`MIGRATION.md`** is the migration plan: what is done, the next stages (with the Java sources
  and tests each one ports), decisions and lessons learned. Read it before continuing the port,
  follow its "How to work a stage", and update it when a stage (or part of one) lands.
- **`RUST.md`**: build, run, test and layout reference for the Rust crates.
- The test rules below apply to the Rust code too: `cargo test --workspace` and
  `cargo clippy --workspace --all-targets` (warning free) next to `mvn test`, Java tests ported
  as Rust tests, UI behavior covered in `crates/fileem/tests/ui.rs`.
- Cargo isn't on the default PATH here: `export PATH=$HOME/.cargo/bin:$PATH`. Run cargo through
  rtk (`rtk cargo test --workspace`, `rtk cargo clippy --workspace --all-targets`); see
  "Shell commands: use rtk wherever possible".
- Slint repeaters: repeat over models from Rust that keep their identity; an int count or a
  `cond ? model : []` expression rebuilds every instance on each update and loses presses in
  progress (see MIGRATION.md's lessons). So does `VecModel::set_vec`: fill row models with
  `app::update_rows`.
- Drag & drop in the Rust app works only inside its window (Slint 1.18 has no native drag on
  winit); other applications exchange files through the clipboard. Don't promise more.
- Always say plainly what the Rust app still lacks compared to the Java app (the open stages in
  `MIGRATION.md`); "stage done" never means "feature-complete".
- The Rust controller keeps all state (`crates/fileem/src/app.rs` + `app/`: `nav`, `commands`,
  `keys`, `dnd`, `views`); `.slint` files only lay out and draw. Toolkit-free logic (`tab.rs`,
  `tree.rs`, `menu.rs`, `columns.rs`, `address.rs`, `properties.rs`, `view_mode.rs`, `grid.rs`,
  `thumbs.rs`) gets unit tests; UI behavior gets a scenario in `crates/fileem/tests/ui.rs`.
  Visual checks: `cargo test -p fileem --test snapshots -- --ignored`.
- Image decoding (thumbnails and the preview) is `fileem_core::images`: one
  `decode(path, max_side)` for common formats (`image` crate, EXIF orientation applied), PSD,
  camera raw, JPEG 2000 (`hayro-jpeg2000`) and Netpbm; never enlarged, `Ok(None)` for what it
  can't show. Test files are built by `images::fixtures` (feature `fixtures`, enabled for the
  UI tests) plus the OpenJPEG files in `crates/fileem-core/testdata/jpeg2000`.
- The preview is `src/app/preview.rs` (loading, docking, session) over `src/preview.rs` (zoom)
  and `fileem_core::fs::preview` (kinds, text); `ui/preview.slint` has one pane used both docked
  and in `PreviewWindow`. Tests read it through `app::preview_state` / `app::preview_window` and
  the window's `preview` property.
- Search is `fileem_core::fs::search` (patterns, the walk) + `search_history`, `src/search.rs`
  (results, toolkit-free) and `src/app/search.rs` (the window). Tests drive search windows
  through `app::open_search` / `search_windows` / `search_results` and the window's own
  properties and callbacks; dialogs over a search window use the same `ui/dialog.slint`.
- Bookmarks are `fileem_core::bookmarks` (saved on every change) and `src/app/bookmarks.rs`
  (toggle, menus, `Tree::set_bookmarks` in both trees, the Manage window in
  `ui/bookmarks.slint`). Change them only through `app/bookmarks.rs` so trees, toolbar and the
  Manage window stay in sync; tests read them with `app::bookmarks` / `bookmarks_window`.
- Drives are `fileem_core::fs::volumes` (listing, space with timeouts, eject commands) and
  `src/app/volumes.rs` (5 s polling thread, the trees' drives, the eject flow). UI tests never
  eject for real: they put in a fake with `app::set_ejector` and show their own drives with
  `app::show_volumes` (which stops the polling).
- Untrusted input never decides an allocation: check a decoded picture's size before decoding
  (`images::MAX_DECODE_BYTES`, `jpeg2000::MAX_DECODE_PIXELS`); a failed allocation aborts the
  app, which `catch_unwind` can't stop. Image tests craft lying headers (`fixtures::png_claiming`).
- File operations join raw names (`Path::file_name()`), never `display_name` (lossy for
  non-UTF-8 Linux names). Programs are started with argument lists, never through `cmd` or a
  shell; Windows opens files with `ShellExecuteW`, and Windows Terminal's `;` is escaped.
- The release profile keeps `panic = "unwind"` on purpose (+2 MB): `images::decode` catches a
  decoder's panic on a damaged file, so it costs one thumbnail instead of the app. Don't switch
  back to `abort`.
- UI tests read thumbnails at the view's load size (Large icons load at 96 px), not the
  icon size shown; check pixels through `thumb.to_rgba8()`. They run with the software
  renderer, so `take_snapshot` (drag images) works headless.
- Slint `changed` handlers run between event-loop iterations, never in the middle of an event:
  don't read a value a handler maintains in the release of a drag (see MIGRATION.md's lessons).
- Themes: `src/theme.rs` has every family's colors (light and dark), `ui/theme.slint` the
  `Theme` global. `.slint` files draw with `Theme.*`, never `Palette.*` or hard-coded colors
  (file type icons and shadows aside). A color the theme lacks becomes a new field of
  `theme::Palette` and `ThemeData`, filled in for every family (`theme.rs`'s contrast test
  covers text colors). Globals are per window: a new kind of window
  gets `theme::style` when created and a line in `theme::set`. Check new styling with the
  snapshots (`theme-<id>-<mode>`).
- One version number: the workspace's `version` in `Cargo.toml` equals the pom's `app.version`
  (`about.rs` tests it); bump both for a release.
- Packaging (`crates/fileem/packaging/`, `icons/`, CI in `.github/workflows/rust.yml`): the app
  id `com.fileem.FileEm` (`about::APP_ID`) names the launcher entry, its icons and the macOS
  bundle id; renaming one breaks the dock icon (`tests/packaging.rs` checks). A new kind of
  window sets `icon: Theme.app-icon;`. Tests run the scripts with `FILEEM_BIN` (a stand-in) and
  `XDG_DATA_HOME` / `FILEEM_DIST` in temp folders: never install into the real `~/.local`.

## C++ port (branch `cplus`)

`CPP_MIGRATION.md` plans a C++/Qt 6 port for Windows 11 and Linux in milestones M0–M16 (macOS on Apple Silicon was added after M16;
**Windows was dropped on 2026-12-04**: the C++ app runs on Linux and macOS only, with no Windows sources, presets, packaging
or CI job; don't add `_WIN32` code back, and `@windows` scenarios are always skipped); its
acceptance tests are the Gherkin features in `spec/features` (see `spec/README.md`), written from
the Java app before any C++ code. When a Java test is added or renamed, trace it in a scenario
(`@java:<Class>.<method>`) and run `python3 spec/check_coverage.py`.
Never edit `spec/features` to make the C++ port pass. C++ builds and tests go through rtk where
it is installed (`rtk err cmake --build …`, `rtk ctest …`, `rtk git …`), plain commands otherwise; see
`CPP_MIGRATION.md` → "How to work a milestone". Build, run and test reference: `CPP.md`
(presets under `cpp/`, local Qt 6.8 in `~/Qt`; BDD runner and milestone gate
`FILEEM_BDD_MILESTONE`, raised when a milestone lands).
C++ lessons that apply to every milestone (details in `CPP_MIGRATION.md` → lessons):
- Secondary windows (progress, Properties, preview, search, Manage bookmarks) are parentless
  top-level windows with `WA_QuitOnClose` off, closed by `MainWindow` when its close is accepted:
  a window parented to the main window is blocked by every window-modal dialog on it, and a
  parentless one left with `WA_QuitOnClose` keeps `exec()` from returning. A native transient parent
  (`setTransientParent`) blocks them just the same (tested), so keep them above the owner with
  `ui/keep_above` (`new KeepAbove(owner, window)`: raised, not activated, on the owner's activation).
- Quitting never waits forever on an operation thread: after the cancel timeout `main()` stops
  the autosave and leaves with `quick_exit` (Java's daemon threads); `.part` files keep originals safe.
- BDD steps for a later milestone's feature are stubs (`needs_milestone(w, N, what)`) that skip only
  scenarios tagged below `N` (`World::scenario_milestone()`); never let a stub make a later
  milestone's scenario look done.
- `QTest::mouseMove(QWindow*, ...)` carries no pressed button: to drag (a tab, later rows) send
  `QMouseEvent`s with `buttons` set. Session numbers Java writes as doubles ("1100.0") need
  `get_double`; a restored tab saves the folder it was asked to open until it has listed.
- A `Jobs` work function never reads `this` or its members on the job thread: copy what it needs
  (and an `alive` token) on the UI thread first; only the UI callback, dropped on cancel, may use
  `this`. Closing a tab cancels its jobs without waiting (a hung mount must not freeze the UI); test
  such races with a hook that stalls the job *before* its first file-system call, under ASan.
- The Java app is the spec, not the scenario wording: when a scenario contradicts Java, fix the
  scenario (CPP_MIGRATION.md step 2, say why in the commit), don't make the C++ app diverge.
- The offscreen platform has no drag loop: tests of a drag install `ui::drag::set_executor` (the driver's
  `Driver::drag`), which delivers enter, move and drop events inside the drag; a drop never asks its question
  before the drag's `DragGesture::finish()` (see `CPP_MIGRATION.md` M10 lessons).
- No `std::filesystem` call on the UI thread, not even in an input handler (drag start, drag-over,
  menus): the throwing overloads terminate the app from an event handler (a symlink loop) and any
  stat hangs on a dead mount. Take facts like "is a folder" from the `FileEntry` already listed.
- Drops from other applications are accepted only as Copy and refused when the source offers no
  Copy; widgets never keep raw `TreeNode*`/row pointers across events (copy the path).
- Helpers that report "refused" need a positive control in the same test, or they pass by never
  delivering the event.
- C++ view modes: Details is `FileTable`, every other view is the tab's `FileGrid`, which has no model of its own (it
  draws the table's items and uses its selection and focus models, so new commands need no view-specific code); Space
  marking lives in `FileTable`. Thumbnails: `img/thumbs` (keys by file version + load size, pixel-bounded LRU, two
  worker threads that stop decodes nobody wants) behind `Services::thumbnails`; a grid says what it shows with `want`.
  `QTest::mouseDClick(QWidget*)` sends only the double-click event (the driver clicks first) and a drag event needs an
  enter before it, like the platform's.
- C++ preview: `ui/preview_window` is the top-level window and the controller (settle, generation, one cancellable load job whose
  work function copies what it needs), `ui/preview_pane` the one content widget that moves between the window and
  `MainWindow::outer_splitter()`; showing the window must hand the activation back to the main window (the app-wide key
  filter needs `focusWidget()`), and closing the main window uses `hide_for_exit` so `preview.enabled` survives.
  Saving a turned picture (C++ only) never re-encodes a JPEG (EXIF orientation, `img/rotate`) and replaces the file only
  through `ops::rewrite_file` (temp sibling, flush, rename), in an I/O job. Videos (C++ only) play through `ui/video_view`
  (`QMediaPlayer` into a `QVideoSink`, frames drawn on the picture canvas, never `QVideoWidget`); a paused frame is saved with `ops::write_new_file` (never
  replaces a file); tests use
  `fixtures::mjpeg_avi`, never video files. Qt Multimedia (FFmpeg plugin) and Qt Pdf (PDF previews: `QPdfView` over a `QPdfDocument` read from bytes the load job read, never from a path on the UI thread) are required: `aqt ... -m qtmultimedia qtpdf qtshadertools`.
- C++ search: `core/search_results` (texts, columns, order) + `ui/search_window` (one job per search whose listener
  queues results and posts one drain at a time; the window drops the run on stop, restart and destruction). Result
  commands call `MainWindow`'s owner-taking `rename` / `delete_paths` / `show_properties`. Tests hold a walk with
  `SearchWindow::set_pace_for_tests`, never with a big folder.
- C++ bookmarks and drives: the trees mirror `Bookmarks` through `MainWindow`'s one listener (`FolderTree::sync_bookmarks`;
  the section is in the tree only while there are bookmarks); `ui/bookmarks_window` is the Manage window. Eject goes
  through `MainWindow::eject` and a `DriveEjector`; tests never eject for real: they put in a fake with `set_ejector`
  and their own drives with `set_volume_lister` (keep a system drive in the list).
- C++ themes: one theme per process (`ui/themes`: the application style sheet and palette), so windows and dialogs never
  style themselves; widgets draw with palette colours. Colours are `@token`s of `src/ui/themes/<id>.qss`, defined in
  both `<id>-light.colors` and `-dark.colors` (`theme_test` checks; text pairs go in `theme::text_pairs()`, contrast
  4.5). Statics holding pixmaps or icons live on the heap and are never freed (a static `QIcon` outlives `QApplication`
  and crashes the exit).
- C++ icons: Java's Material Design Icons by name through `ui/mdi` (`mdi::icon("mdi2f-folder", "<colour class>")`, drawn at
  paint time in the theme's colour, never a stored pixmap); the glyphs are a subset font, drawn through a `QRawFont`
  and never added to Qt's font database (a fallback picked it for text on an offscreen platform), so a new name goes into
  `src/ui/icons/mdi-names.txt` and `cpp/tools/make-icon-font.py` regenerates the font and table (`CPP.md` → "Icons").
- C++ packaging: the app is packaged from the install component `fileem` (`cmake --install … --component fileem`),
  never the whole install (fetched projects add their headers). A Qt plugin the Linux app needs is added to the list in
  `src/app/CMakeLists.txt` (the generic deploy tool copies no plugins). Packaging tests use stand-in folders and
  `XDG_DATA_HOME` in a temp folder, never the real `~/.local`; the C++ and Rust launcher entries share the app id.
- C++ releases (GitHub, public repo): CI only uploads packages as run artifacts (`fileem-qt-Linux`,
  `-macOS`); a release is made by hand from a green `C++` run of the commit, only when the user asks:
  `gh run download <run> -n fileem-qt-macOS -D <scratch dir>`, then `gh release create cpp-v<version>-<yyyymmdd>
  --target <sha> --prerelease` with the dmg and zip. The macOS app is signed ad hoc, not notarized: the notes say how
  to open it the first time (right-click → Open, or `xattr -dr com.apple.quarantine fileEm.app`). Same version
  everywhere (pom `app.version`); a release doesn't bump it unless asked.
- C++ archives (C++ only for 7z and RAR): ZIP is minizip-ng, 7z and RAR are libarchive (`cmake/Libarchive.cmake`, with
  xz's liblzma, zlib and bzip2; the find modules' results are given up front because the fetched libraries aren't built
  at configure time; zlib and bzip2 are our own targets `fileem_zlib` / `fileem_bzip2` built from their sources, since
  zlib's CMake would clash with zlib-ng's `zlib` target). Keep every other optional library of libarchive off (a system zlib or OpenSSL would become a runtime dependency of the
  package). Both readers go through `Impl::prepare_entry` / `write_entry` (name checks, duplicates, the declared
  size); a new format does too. RAR can't be written by any open tool: RAR tests use libarchive's test files in
  `tests/data/rar`, 7z tests write their archives with libarchive's 7z writer.
- C++ paths: names go through `fs_util::from_utf8` / `to_utf8` (kept from the Windows build, which is gone: they keep
  Linux's raw-byte names exact and are the one place to change if another system comes back).
- C++ on macOS (Apple Silicon, after M16): `#ifndef __APPLE__` is "Linux"; Linux-only calls (statx, renameat2,
  copy_file_range, pipe2, inotify, /proc, sysfs) go under `__linux__` with a macOS branch, and `os::is_mac()` /
  `platform::Os::Mac` pick macOS behaviour (Java's `isMac` branches). The watcher is FSEvents (`dir_watcher_mac.cpp`),
  the Trash `ops/trash_mac.mm`; `install(TARGETS ...)` needs `COMPONENT` after each kind (RUNTIME and BUNDLE). Parse
  doubles with `chars::from_chars` and make file times with `file_time::to_file_clock` (Apple's libc++ lacks both std
  ones). Never destroy a mutex/condvar a thread may still wake from (Darwin aborts): share it. Mac keys go through
  `ui/mac_keys`. macOS is verified in CI only (`CPP.md` → "macOS").
- C++ tree sections (C++ only): Recent files is always the tree's first row (above Quick access), so count tree rows
  from `quick_header()->row()`, never from 0. It merges fileEm's own opens with the desktop's `recently-used.xbel`
  (`platform/recent_system`, read in a job); tests never read the user's list (`qt_app()` and the BDD runner install
  an empty reader). Picking a recent file only previews it (`MainWindow::preview_recent`); it never moves the tab.
- C++ 3D preview (C++ only): `ui/model_view` draws through QRhi with shaders baked by Qt Shader Tools (`qtshadertools`
  in `aqt` and CI); the offscreen platform has no QRhi, so tests use `ModelView::set_headless_for_tests` and the real
  GPU check is the hidden `[.gpu]` tests (`FILEEM_TEST_QPA=wayland` or `xcb`, run by hand on a display). Never
  use a `QRhiWidget` (or another texture widget): Qt recreates the whole shown window to composite it through the card
  (the app vanishes and comes back). The view draws in its own native child window (`ModelSurface`, own QRhi and swap
  chain); the `[.gpu]` test checks no top-level loses its native surface.
- Regression tests must fail without the fix: check by reverting it once (a test that only
  passes by timing, like a row already gone, doesn't count). Click through the window system
  (`QTest::mouseClick(QWindow*, ...)`) when modality matters; widget clicks bypass it.

## Tests are mandatory

The test suite is how this project stays working through changes, refactorings and new features.
Treat it as part of every change, not an afterthought:

- **Run `mvn test` before and after every change** and report the result. A change is not done
  while any test fails; never delete, skip, weaken or `@Disabled` a test to get green. If a test
  is genuinely wrong, fix the test and say why.
- **Every new feature or behavior gets tests** in the same change: unit tests for logic in
  `util`/`fs`/`ops`, and a `MainWindowUiTest` case for anything reachable from the UI (shortcut,
  menu, dialog, drag & drop).
- **Every bug fix gets a regression test** that fails without the fix.
- **Keep tests in sync when refactoring**: update tests that reference renamed or moved code, and
  keep covering the same behavior.
- **File operations (`FileOperation`, `Trash`, rename, new folder) need integrity tests** for
  the failure paths too: originals intact after failure or cancel, no `.fileem-*.part` leftovers,
  links not followed, and data never deleted before it's safely copied.
- Tests use `@TempDir` only. Never touch real user folders or the real Trash (only test Trash
  with paths that don't exist), and never pass a real file system root to a delete or move.
- Tests never start real programs. Surefire sets `-Dfileem.noLaunch=true`, which makes `Shell`
  (open, terminal, reveal) only record requests in `Shell.launched()`; assert on that. Watch for
  accidental double-clicks: a robot click right before a drag's press on the same item opens it
  (this once opened `drag.txt` in the user's editor on every test run).

## Build, run, test

- JDK 27 (with JavaFX 27), Maven. If the default JDK is older, point `JAVA_HOME` at a 27 (e.g.
  sdkman's `27.0.0.0+35-tem`); an older JDK fails with "release version 27 not supported". JavaFX
  loads native libraries, so every launch passes `--enable-native-access` (surefire `argLine`,
  `javafx:run` options, jpackage `--java-options` for the `javafx.graphics` module; `PackagingTest`
  checks). `.mvn/jvm.config` silences Maven's own final-field-mutation warning. No module-info: the app runs from the classpath via `com.fileem.Launcher`
  (a non-`Application` main class, which avoids the "JavaFX runtime components are missing" check).
- `mvn -q compile`: must stay warning/error free.
- `mvn javafx:run`: starts the app. It is a GUI; when running it non-interactively wrap it in
  `timeout` so it does not block.
- `mvn -Pdist -DskipTests package`: native app via jpackage in `target/dist/app` (pom `dist`
  profile; it clears `target/dist` first, because jpackage refuses to overwrite an existing image and
  `install-linux.sh` would then install the stale one; `os-*` profiles pick the JavaFX platform jars and icon format). JavaFX is linked into the
  runtime as modules, everything else stays on the classpath. `dist.modules` lists the JDK modules:
  jdeps finds most, but add ones only used reflectively or by name (`jdk.charsets` for IBM437,
  `jdk.localedata`). `tools/install-linux.sh` installs it per user with a `.desktop` entry named
  after the window class (`com.fileem.FileEmApp`; renaming `FileEmApp` breaks the dock icon,
  `PackagingTest` checks). Icons: `tools/make-icon.py` writes `src/packaging/`, the window icons and the Rust app's
  `crates/fileem/icons/`.
- `mvn test`: about 250 tests, a bit over a minute. UI tests run **headless on Monocle** (configured in
  the pom's `headless-ui-tests` profile), so no display is needed.
  - `mvn test -Dtest=FileOperationTest`: a single class. `-Dtest='!MainWindowUiTest'` skips
    the slow UI tests while iterating, but run the full suite before finishing.
  - `mvn test -Dheadless=false`: watch the UI tests on a real display.
- Visual checks: the dev machine runs Wayland, so desktop screenshots don't work. Render the scene
  instead (`scene.snapshot(null)` → PNG via `ImageIO`) from a scratch harness that builds
  `new MainWindow(stage, Session.load(tempFile))`.

### Test layout & conventions

```
src/test/java/com/fileem/
  FxTestSupport        starts the FX toolkit once; drainFx() waits for queued FX events
  SearchHistoryTest    newest first, no duplicates, last 15, survives a restart
  AppInfoTest          version.properties is filtered and matches the pom's app.version
  SessionTest          round trip, atomic + change-only writes, background vs. sync save order
  BookmarksTest
  PackagingTest        dist profile + install-linux.sh stay consistent (window class, icons, modules)
  ui/ThemeTest         theme sheets parse, both modes define all colors, live restyling
  ui/IconsTest         app icon sizes load; dialogs get the icon
  util/                NaturalOrderTest, FormatsTest (fixes Locale.US), FsUtilTest
  fs/                  FileEntryTest, FileTypesTest, DirWatcherTest,
                       PsdReaderTest (modes, depths, RLE/raw, PSB, JPEG fallback, damaged files),
                       RawReaderTest (CR2/NEF/RW2/RAF/CR3 previews, choice by size, orientation,
                       damaged files; RawFixtures builds the files),
                       ImageIoReaderTest (jp2 + bare codestream, resolution levels, shrinking,
                       8/16-bit grey, damaged files; OpenJPEG fixtures; Netpbm P1–P6, 16-bit,
                       hostile headers),
                       FileSearchTest (wildcards, terms and ! exclusions, recursion, hidden, links not followed, unreadable
                       folders, stopping),
                       PreviewTest (kinds by name, text vs binary, truncation, encodings),
                       ShellTest (terminal launch commands per platform), VolumesTest (listing,
                       eject commands, mount table parsing)
  ops/FileOperationTest  copy/move/delete/trash semantics + integrity on failure/cancel, pause/resume
  util/EtaTest         time-left estimate: warm-up, steady rate, speed changes, reset on pause, wording
  util/BgTest          virtual-thread I/O never blocked by stuck jobs, cancel drops results,
                       operations run in parallel on platform threads
  ui/MainWindowUiTest  TestFX end-to-end: keyboard, dialogs, dual pane, clipboard, DnD, session,
                       tree sync (current folder marks, folding branches it opened),
                       autosave, rubber-band selection, stacked progress window (pause/cancel),
                       eject (menu/button, tabs leave first, refused while busy, errors),
                       preview (toggle, image zoom/fit/pan, text, quick selection, PSD, raw upright,
                       JPEG 2000 + PPM preview and thumbnails,
                       docking, session), search (menus, Ctrl+Shift+F, results, open/show, hidden, history),
                       view modes (menu, keys, wheel, grid mouse/keys/box/DnD/menus, thumbnails)
```

- `FileOperation` is a JavaFX `Task`: call `op.run()` synchronously on the test thread, but read
  its properties (`getWorkDone`, `getException`, …) **on the FX thread** after draining events
  (`onFx(...)` helper in the test).
- UI tests: build the window in `@Start` with a temp-file `Session`; read FX state via the `fx(...)`
  helper and wait with `waitUntil(...)`. Never `Thread.sleep` for UI state.
- Monocle quirk: robot key events go to the main window, not to an open dialog. Fill dialogs with
  `answerDialog(robot, text)` (replaces the field's selection, clicks OK) and close them by
  clicking button text.
- Known noise: across UI tests, JavaFX may log `ClassCastException ... while converting value for
  '-fx-background-color'` for tree arrows. It comes from VirtualFlow's detached measuring cell in
  hidden windows left over from earlier tests, not from the app; ignore it, but don't add new
  warnings.
- Context menus: Monocle never turns a robot right-click into a menu request. Open menus in tests
  with `requestContextMenu(robot, node)` (fires `CONTEXT_MENU_REQUESTED`) and check
  `getContextMenu().isShowing()`; test menu contents via `fileMenuItems` / `treeMenuItems` +
  `findMenuItem`/`hasItem`/`hasCommand`.
- Platform-specific tests use `assumeTrue(OsUtil.isPosix())` / `isWindows()` so they skip, not
  fail, elsewhere.
- UI test hooks are package-private accessors (`MainWindow.left()/right()/isDual()/activeSide()`,
  `FileTab.table()/grid()`, `ProgressWindow.of(owner)/operations()/pauseButton(op)/cancelButton(op)/
  conflictButton(op, text)`). Add more of these
  rather than reaching in with reflection.
- Long-running operations in UI tests: build a `FileOperation` whose `ConflictHandler` blocks on a
  latch (copy onto an existing name) and start it with `OperationUi.start(...)`; it stays running
  until the latch opens or it is cancelled. No big files or sleeps needed.
- Monocle quirk: a mouse drag that isn't a drag-and-drop (rubber band) leaves Monocle's
  `MouseInput.dragView` set and breaks the next test's DnD; `MainWindowUiTest`'s `@AfterEach`
  resets it. Keep that reset.
- Known flake: `rightClickInTheTreeShowsAMenuWithoutNavigating` has failed once on the outline
  check and passed on rerun. Rerun before digging in; fix it if it fails again.
- Grid UI tests: switch with `tab.setViewMode(..)`, click items at `FileGrid.screenCenterOf(i)`,
  read cells via `cellFor(i)` / `visibleIndices()` / `lanes()`.
- `Autosave` and the shutdown hook are only started by `FileEmApp`; tests drive
  `Autosave.saveInBackground()` directly with a temp `Session`. Never let a test write
  `OsUtil.configDir()`.

## Dependencies

- `atlantafx-base` (Primer light/dark user-agent stylesheet, `Styles.*` classes, `CustomTextField`).
- `jai-imageio-jpeg2000` (+ `jai-imageio-core`): an ImageIO plugin for JPEG 2000 (pure Java, JJ2000
  and BSD-3 licenses), registered through `META-INF/services` on the classpath; needs only
  `java.desktop`. Its *writer* produces wrong colours: test files come from OpenJPEG (fixtures in
  `src/test/resources/com/fileem/fs/jpeg2000/`, made with Pillow).
- `ikonli-javafx` + `ikonli-materialdesign2-pack`. Icons are referenced by **string literal**
  (`"mdi2f-folder"`). An unknown literal throws at runtime, not at compile time, so verify new
  ones exist in the pack jar (e.g. `unzip` it and run `strings` on `MaterialDesign?.class`).
- Test only: JUnit 5, TestFX (`testfx-junit5`), `openjfx-monocle` (headless glass platform).
- Add no other dependencies without a good reason; AWT (`java.desktop`) is used only for
  `Desktop.open` / `moveToTrash`, always off the FX thread.

## Layout

```
com.fileem          Launcher, FileEmApp (stage), Session (properties file), Autosave,
                    Bookmarks (ordered named folders, saved on every change),
                    SearchHistory (last 15 search patterns),
                    AppInfo (version + build date from version.properties)
com.fileem.util     OsUtil, Bg (background executor → FX callbacks), Formats, FsUtil, NaturalOrder
com.fileem.fs       FileEntry (row snapshot), FileTypes, Volumes (mount polling), DirWatcher,
                    Trash, Shell (open with OS), Preview (kinds, text reading), PsdReader, RawReader,
                    ImageIoReader (JPEG 2000 via jai-imageio, Netpbm via NetpbmReader),
                    FileSearch (recursive name search with wildcards)
com.fileem.ops      FileOperation (copy/move/delete/trash Task), FileClipboard
com.fileem.ui       MainWindow (toolbar, F-key bar, ALL commands + key handling)
                    └ ExplorerSide ×2 (left/right): FolderTree + TabPane of FileTab
                       └ FileTab: AddressBar + view/sort MenuButtons + filter + FileTable + status line
                       └ FileTable + Marquee (Details view: rubber band, autoscroll)
                       └ FileGrid (the other ViewModes: virtualized grid on the table's models)
                         + Thumbnails (image thumbnail LRU)
                    OperationUi (starts operations, conflict dialog)
                    ProgressWindow (one per main window; a row per running op with Pause/Resume,
                      Cancel and inline conflict questions)
                    PreviewWindow (one per main window: previews the active tab's selection;
                      floats or docks into MainWindow's `outer` SplitPane), RawImages
                    SearchWindow (one per search: pattern, streaming results table)
                    PropertiesDialog, BookmarksDialog, Dialogs, Dnd, Theme, Icons, Views, TreeNode
src/main/resources/com/fileem/app.css   author stylesheet on top of AtlantaFX
src/main/resources-filtered/            resources Maven fills in (${...}): version.properties
                                        (app.version, build date); keep binaries out of it
src/main/resources/com/fileem/themes/   theme overlays: <id>.css shapes, <id>-light/-dark.css colors
src/main/resources/com/fileem/icons/    app icon PNGs (16–512 px); regenerate with tools/make-icon.py (Pillow)
src/packaging/                          jpackage icons (png Linux, ico Windows, icns macOS)
tools/                                  make-icon.py, install-linux.sh (per-user install + .desktop)
```

## File operation integrity (do not regress)

`FileOperation` guarantees these; each one has a test in `FileOperationTest`:

- Files are copied to a hidden temp sibling (`.fileem-<random>.part`), **size-verified**, then
  renamed into place (atomic replace on overwrite). An existing target is only replaced by a
  complete copy; failure or cancel leaves the original intact and removes the temp file.
- Cross-file-system moves make the copy **durable** before deleting the source. On Linux this is
  batched: finished copies queue their sources (`pendingSources`), and every 1000 files / 1 GB /
  15 s one `sync -f <target>` (syncfs) flushes the destination, then that batch's sources are
  deleted, folders after their contents (37× faster than an fsync per file for many small files).
  If the sync fails, each copy is fsynced on its own; a copy that can't be flushed keeps its
  source. Completed moves are flushed and their sources removed also when the operation is
  cancelled or fails (`work()`'s finally). Elsewhere (no `sync`): fsync per file. A source is
  deleted only after its copy succeeded; skipped or failed children keep their source folder.
  Tests force copy-style moves with `forceCopyMoves()` and stand in for syncfs with `syncer(..)`.
- Same-file-system moves are renames (no data copied). A failed rename falls back to copying only
  for errors where that makes sense, and never silently overwrites.
- Symlinks are copied/deleted as links, never followed. Windows junctions are never descended
  into (delete removes only the junction; copy skips it). Special files (FIFOs, devices) are
  skipped with an error instead of blocking.
- "Replace" moves the displaced item aside first and restores it if the replacement fails.
- Moving an item onto itself (through a link, bind mount or hard link) is refused; copying onto
  itself creates "name - Copy". Folders can't be copied or moved into themselves. Drive/file
  system roots are refused for move, delete and trash.
- COMPRESS writes the archive to a temp file and renames it into place; links, junctions and
  special files are left out (reported). EXTRACT unpacks into a temp folder, then renames it into
  place (never merging into an existing folder; a single top-level item is not nested). Entries
  that would land outside the target (zip-slip: `..`, absolute paths) or have names that aren't valid
  paths are skipped and reported. An entry is never written past its declared size (zip bomb: the
  free-space check trusts those sizes); one failing archive doesn't stop the others.
- Copying or moving a folder into itself is also refused when the target reaches it through a link
  (real-path check), otherwise the copy recurses into its own output. The source's real path
  resolves its parent folders' links too (`realPathNoFollow`): `toRealPath(NOFOLLOW)` resolves
  none, and on macOS every temp path goes through the `/var` → `/private/var` link.
- Free space is checked before a copy or extract starts. Per-item failures are collected in `errors()` and
  processing continues.

## Performance notes (keep it fast)

- Listing reads one attribute call per entry. The owner name (`getpwuid` per file, about 80% of
  listing time) is **lazy**: `FileEntry.attributes()` is built only when the Attributes column or
  Properties needs it. Don't add eager per-file lookups to `FileEntry.read`.
- Directory watcher refreshes go through `FileTab.requestRefresh()`, which coalesces bursts and
  throttles to 2× the last listing time. The tree reloads a folder only when its set of
  subfolders changed.
- `FileOperation` caches `FileStore` lookups (each one parses the mount table on Linux), uses
  `Files.copy` for files ≤ 8 MB and chunked `FileChannel.transferTo` above that (kernel copy,
  cancellable, with progress). Linux trash is batched (one `gio trash` per 100 items).
- Never touch the file system on the FX thread except trivially cheap calls (rename, mkdir). That
  includes watcher registration (`DirWatcher.watch` runs in a `Bg` job) and existence checks in cells.
- `Volumes` polls space with a per-volume timeout; a hung mount keeps one stuck lookup (reused by
  later polls), never blocking the poller or piling up threads.
- Restore selections with one `selectIndices` call, never `select(i)` per item: every change re-runs
  the selection listeners (status line, grid), so per-item selects are quadratic.

## Conventions & invariants

- **Threading** (`Bg`): short blocking I/O (listings, tree loads, free space, launching programs)
  goes through `Bg.run(work, onSuccess, onError)` on **virtual threads** (`Bg.IO`, one per task, so
  a hung network mount never delays anything else); callbacks arrive on the FX thread. It returns a
  `Future`: cancel stale work (`FileTab.startLoad` cancels the previous listing) and call
  `Bg.checkInterrupted()` in long loops. Cancelled work gets no callback. File operations run on
  **platform threads** (`Bg.OPERATIONS`, one per operation, all in parallel): they are long and
  sit in blocking file I/O, which holds a virtual thread's carrier for the whole call (the JDK
  only compensates with extra carriers). Since JDK 24 `synchronized`/`wait` no longer pin virtual
  threads, so either style of locking is fine; the existing `java.util.concurrent` locks stay.
  Async loads also use a generation counter (`loadGeneration`, `revealToken`) to drop stale
  results: keep that pattern. A watcher refresh is skipped while a navigation is loading
  (`navigating`), or it would replace the navigation's generation and drop it. A navigation
  cancels a running refresh, which then never calls back, so `go` resets `refreshing` itself.
- **No file system calls on the FX thread** in navigation paths, not even `Files.isRegularFile`:
  on a dead network mount they hang the UI. Do them in the `Bg.run` job (see `FileTab.go`).
- **Commands live in `MainWindow`** and act on the *active* side's active tab. Keyboard
  shortcuts are a single scene-level `KEY_PRESSED` **filter** (`MainWindow.onKey`), which skips
  most keys while a `TextInputControl` has focus. Add new shortcuts there, add them to the README
  table, and add a UI test for them.
- **Sorting**: `FileTable` items are `SortedList(FilteredList(master))`; the SortedList
  comparator is bound to `FileTable.effectiveComparator()` (folders first → user column →
  natural name) and the table's sort policy is `t -> true`. Don't bind it to
  `table.comparatorProperty()` directly or folders-first breaks.
- **Hidden files** stay in `master` and are filtered by predicate, so toggling them needs no reload.
- **FolderTree**: children load lazily (`FolderItem.load/reload`) and are updated with
  `syncChildren` (minimal diff) so expansion and selection survive refreshes. Any programmatic
  selection/children change must be wrapped in `programmatic++ / --`, otherwise the selection
  listener navigates the active tab.
- **Tree ↔ tab sync**: the tab calls `ExplorerSide.tabNavigated` after a successful load, and the
  tree `reveal`s the path (no-op if the selected item already shows it). Tree clicks call
  `FileTab.navigateTo`. `FolderTree.currentItem()` is the item showing the tab's folder; cells mark
  it `:current` (boxed; themes give the box their selection's insets) and it and its parents
  `:on-path` (bold `.tree-name`), also while the tree has no focus. Branches `reveal` expanded are
  remembered (`autoExpanded`) and collapsed once the current folder leaves them; a branch the user
  expands or collapses is theirs and left alone. Every navigation scrolls the item into view
  (`scrollToItem`: 3 rows below the top, and sideways when a deep name starts outside the tree),
  also when the folder didn't change, except right after a click in the tree (`clicked`): the clicked
  row stays put. Watcher refreshes don't call `tabNavigated`, so they never move the tree. The
  horizontal range only settles in the next layout pass, so `scrollToItem` checks again in a
  post-layout pulse listener.
  Scrolling and folding happen only while the tree is `shown()` (window showing; it catches up when
  the window appears): in the hidden/detached windows earlier UI tests leave behind they re-measure
  cells outside a shown scene and log hundreds of CSS lookup warnings.
- **Refreshing**: `DirWatcher` refreshes tabs. After our own operations
  `MainWindow.refreshDirs` refreshes explicitly too, because macOS watching is slow.
  `DirWatcher` keys folders by real path (a folder opened through a link and directly shares the
  OS's one watch). A navigation registers its folder's watch in its listing job **before**
  listing (`FileTab.Watch`; reports that arrive before the listing is shown trigger one refresh
  after it), or changes in between were lost. The tree watches every loaded, expanded folder
  (`FolderItem.updateWatch`; not on a drive being ejected) and reloads it on changes and once
  the watch is registered; a reload asked for while one runs follows it (`reloadPending`).
  Same in the Rust app (`nav::go_with`, `nav::watch_tree_folders`, `Tree::open_folders`; the
  core watcher also refreshes every folder when the OS dropped events).
- **Context menus** are built per request with `Views.dynamicContextMenu(control, supplier)`. Never
  fill a `ContextMenu` in `onShowing`: `ContextMenu.show` silently ignores a menu that is still
  empty, so it would never open (this bug shipped once). Menu contents live in
  `MainWindow.fileMenuItems` / `treeMenuItems`; commands there take explicit paths so the tree and
  the list share them. Quick access, bookmark and volume tree items are shortcuts: no cut, rename,
  delete or duplicate. Right-click in the tree must not select (selection navigates).
- **Drag & drop**: every drop goes through `MainWindow.drop` → `moveOrCopy`, which asks Move
  (default) / Copy / Cancel after the drag ended (never show a dialog inside the drop event).
  Internal drags are accepted as MOVE; drops from other applications are accepted as COPY even
  when the user picks Move (our MOVE deletes sources itself, after copying; reporting MOVE could
  let the source delete originals before our async copy finishes). In tests, answer with the
  dialog's own buttons (`answerDrop`): the F-key bar also has "Move" and "Copy". The question is
  asked through `MainWindow.afterDrag`: for our own drags only after DRAG_DONE reaches the source
  (2 s timeout). On Linux JavaFX runs our drags in a nested loop that keeps the mouse grab until then;
  a dialog opened earlier took Enter but no mouse clicks (Move "did nothing"). Keep `Dnd.canDrop` (check) separate from
  `Dnd.accept` (check + accept modes): row handlers must not consume drops they can't handle.
- **Cross-platform**: branch with `OsUtil.isWindows/isMac/isLinux`. Use `isShortcutDown()` for
  Ctrl/Cmd. Paths: compare with `Path.equals`/`startsWith` (case-insensitive on Windows), never
  string ops. Config dir comes from `OsUtil.configDir()`.
- **Styling**: use AtlantaFX looked-up colors (`-color-fg-muted`, `-color-accent-emphasis`, …) in
  `app.css` so every theme and mode works; never hard-code colors there. Icon colors are CSS
  classes (`icon-folder`, …) applied via `Icons.apply`, not `setIconColor`; their colors are
  looked-up colors (`icon-folder: …` on `.root`) that themes may retint. New scenes and dialogs
  must call `Theme.style(stylesheets)` (`Dialogs.prepare` does), never add `Theme.APP_CSS` alone.
- **Themes** (`Theme.Family`: Classic, Windows 11, macOS, Adwaita, Aurora; each light + dark): an
  AtlantaFX user-agent stylesheet plus, except Classic, `themes/<id>.css` (shapes) and
  `themes/<id>-light.css` / `-dark.css` (colors: AtlantaFX `-color-*` plus the theme's own `-fe-*`
  looked-up colors). `Theme.apply` swaps the sheets in every open window; they always sit right
  after `app.css`. Every `-fe-*` color a shape file uses must be defined in both mode files
  (`ThemeTest` checks). Keep effects (shadows, blur) off rows and cells: they are re-rendered while
  scrolling. Check new styling with the scene-snapshot harness in light and dark.
- **Session**: everything persisted goes through `Session` keys (`window.*`, `left.*`/`right.*`,
  `columns.*`, `sort.*`, `dual`, `showHidden`, `theme.name`, `theme.dark`, `bookmarks.*`,
  `search.history.*`). `Autosave` collects
  the state every 2 s (`MainWindow.saveSession` + window geometry) and writes it in the background
  only when it changed; close, `Application.stop` and a JVM shutdown hook save too, so a kill or
  logout loses nothing. `Bookmarks` saves on every change. Writes are atomic (temp file + rename),
  and an older background write never replaces a newer save. New persisted state only needs to be
  put into the session from `saveSession` (or on change); don't add other save paths.
- **Operations UI**: start every operation through `OperationUi.run/start` (it registers it in
  `OperationUi.running()`). An operation still running after 350 ms gets a row in its owner's
  `ProgressWindow`; rows are removed when the operation ends and the window closes with the last
  one. Each row's Pause/Resume and Cancel act on that operation only; Escape is the cancel button
  only while one row is shown; closing the window cancels all. Each row's speed and time left come
  from `util/Eta` (sliding 10 s window, nothing before 2 s of measuring), sampled by the window's
  1 s ticker (`ProgressWindow.tick(now)`, driven with a fake clock in tests); the row resets its
  `Eta` while paused or asking, so waiting never reads as slow progress. Pause blocks the worker in
  `FileOperation.checkCancel` (every item and chunk), so new loops must call `checkCancel()`.
  **Conflicts are asked inline** in the operation's row (`OperationUi.askInProgressRow` →
  `ProgressWindow.ask`), never with a modal dialog: a modal `showAndWait` blocks the whole app, and
  with several operations the nested event loops can only return last-opened-first, so answering
  the first question appears to hang. The operation's thread reads the file details and waits on a
  `CompletableFuture`; the FX thread never blocks. Don't add modal dialogs to operation flows.
  Closing the main window with operations running asks, then `OperationUi.cancelAllAndWait`
  (waits on `FileOperation.awaitStopped`, i.e. until cleanup is done) before exiting; a shutdown
  hook does the same for 3 s on SIGTERM/logout.
- **View modes** (`ViewMode`, Explorer's eight, per tab, saved as `<side>.tab.<i>.view`): Details is
  `FileTable`; the others are one `FileGrid` per tab (created on first use). The grid has no model
  of its own: it draws `table.getItems()` and uses the table's selection and focus models, so
  commands, status, restoreSelection and sorting need no view-specific code. Go through
  `FileTab.view()`, `ensureVisible`, `focusTable` and `typeAhead` rather than the table directly.
  `FileGrid` is virtualized (fixed slots, cells reused, unmanaged so the layer pane doesn't resize
  them); keep per-layout work O(visible items) (e.g. List's column width is cached per items change).
  Thumbnails (`Thumbnails`) load with JavaFX background loading into a pixel-bounded LRU cache.
  Each tab's bar has a view and a sort `MenuButton` (`FileTab.viewButton()/sortButton()`) whose items
  come from `MainWindow.viewItems(tab)` / `sortItems(table)` (shared with the right-click menu;
  sort columns are `FileTable.SORT_COLUMNS`), rebuilt on every opening; their icons follow the view
  mode and the sort direction.
  Item size (slider, + / −, Ctrl++ / Ctrl+−): only `ViewMode.resizable()` views (icon views, Tiles).
  Sizes are fractional steps; each whole step scales the icon by 1.25, clamped to 16–320 px
  (`ViewMode.iconSize(steps)`, `minSteps/maxSteps`). The slider runs -1…1 with the view's default in
  the middle, each half mapped to its limit (`stepsForSlider` / `sliderForSteps`; snaps to 0 near the
  middle). The cell grows by the icon's change and keeps its text area. `FileTab` keeps steps per view
  (`<side>.tab.<i>.size` = `large-icons:2,tiles:-0.5`) and gives them to `FileGrid.setSizeSteps`,
  which rebuilds its cells only when the pixel size changes (cells take their icon size when created).
  Icons of 48 px and up show thumbnails. `Thumbnails.request(entry, px, callback)` loads at fixed
  sizes (`loadSize`: multiples of 32) so the slider doesn't re-decode per pixel; JavaFX formats use
  background loading, PSD/PSB (`fs/PsdReader`), camera raws (`fs/RawReader`, via `RawImages`) and JPEG 2000 / Netpbm
  (`fs/ImageIoReader`, `Preview.Kind.IMAGEIO`) go on two daemon threads (composite image,
  sampled rows only; falls back to the embedded JPEG; failures remembered per file version). Cells
  drop late callbacks with a request counter. The status line is an
  HBox (`.status-bar`: themes style its background there, text stays on `.status-label`).
- **Preview window** (`PreviewWindow`, F3 / toolbar toggle `#preview-toggle`, session `preview.*`):
  an owned, non-modal Stage. `FileTab` reports selection and focus changes to
  `MainWindow.selectionChanged`, which forwards the active tab's `previewEntry()` (focused item if
  selected, else the first selected); `tabChanged` does too. `select` waits `SETTLE` (120 ms) so arrow
  keys through a folder load only the last item, and every load bumps a generation and cancels the
  previous one (`Bg` future / `Image.cancel`). Kinds come from `fs/Preview` (FX-free:
  `kindOf`, `readText` with binary sniffing, UTF-8 then Latin-1, 256 KB). Images: the header size is
  read first (`imageSize`, ImageIO) because JavaFX *enlarges* to a requested size; decode at natural
  size or bounded to 4096 px with background loading. PSD: `PsdReader` at 2048 px. Camera raws:
  `RawReader` finds the embedded JPEGs (TIFF IFDs, sub-IFDs, RW2 tag 0x2E; CR3 PRVW box; RAF header),
  skips ones a decoder can't show (lossless SOF3 sensor data also starts with FFD8), and picks the
  smallest one at least the asked size (thumbnails) or the largest (preview); `RawImages` decodes and
  turns it upright per EXIF orientation (IFD0, CR3's CMT1, else the JPEG's own EXIF). Zoom = image scale
  or font scale; fit never enlarges; pan buttons move a quarter of the viewport. Showing it hands focus
  back to the main window. Closing it, F3 or Escape switches it off. JPEG 2000 (`ImageIoReader`, at
  2048 px like PSD): the COD marker gives the number of resolution levels; the smallest level at
  least the asked size is decoded (`J2KImageReadParam.setResolution`; ~0.3 s instead of ~4.5 s for a
  thumbnail of 6000×4000), then shrunk by area averaging. Grey images are read from the raster:
  `getRGB` treats grey as linear and would brighten it. Netpbm (`.ppm .pgm .pbm .pnm`) goes to our
  own `NetpbmReader` (P1–P6, 8/16 bits, whole-pixel steps then shrink, sides capped against damaged
  headers): jai-imageio's PNM reader reads 16-bit files as twice as many 8-bit pixels.
  **Docking** (`dockedProperty`, session `preview.docked`, divider `split.preview`): the same content
  node (`pane()`) moves between the window's scene (a placeholder stands in while docked) and the
  main window's `outer` SplitPane through `PreviewWindow.DockHost`; `place()` puts it where
  enabled/docked say. The host adds/removes only the pane: `setAll(sides, pane)` would detach and
  re-add the whole explorer (a full restyle, and stray CSS lookup warnings from detached nodes). The header has the dock toggle and, only when docked, a close button; the
  zoom/pan buttons are a FlowPane at the bottom so they wrap in a narrow pane. Split dividers are
  styled by class (`.sides-split`, `.main-split`), not by nesting. Tests: `preview()` hooks (`kind`,
  `image`, `textContent`, `messageText`, `button(id)`, `scrollPane`, `pane`, `dockedProperty`).
- **Search** (`SearchWindow`, *Search in folder…* in the file/tree/background menus, Ctrl+Shift+F;
  `MainWindow.search(dir)` / `searches()`): `FileSearch.matcher` splits the pattern at spaces/`;`
  (quotes keep spaces); a name matches any plain term and no `!` term. `fs/FileSearch` walks the tree without following links
  (a linked start folder is walked through its target, results keep the asked path), skips hidden
  items and hidden folders' contents unless asked, reports unreadable folders and keeps going, and
  stops when interrupted or `Listener.wantsMore()` says no (the window caps at `MAX_RESULTS`).
  The walk is a `Bg` job; results queue up and reach the table in batches (one pending
  `runLater` at a time); each run is an object, and only the current one may touch the table.
  Search, Stop, Escape and closing the window cancel the job. The pattern field is an editable
  `ComboBox` over `SearchHistory` (one per `MainWindow`, last 15 patterns newest first, session
  `search.history.<i>`, added on every search with something to look for; the list is refreshed on
  opening). Enter (editor key filter) and a click on a list cell search; not the ComboBox's action
  event, which fires while arrowing through the list and not for Enter on an unchanged value. Results are `FileEntry`s shown with
  `FileTable.NameCell`. Result commands (menu + keys in a table key filter) reuse `MainWindow`'s
  owner-taking versions, so dialogs and progress open over the search window:
  `delete(owner, paths, permanent)` returns the operation (results gone when it ends leave the list,
  checked with `Files.exists` in a `Bg` job), `rename(owner, src, onRenamed)` (results under a renamed
  folder are re-read at their new paths), `properties(owner, paths)`, `clipboardPut`. Folders open in the active tab (`FileTab.showItem` opens a result's folder
  with it selected), files with `Shell.open`.
- **Version** (`AppInfo`, About box from the toolbar's `#about-button`, `MainWindow.showAbout`):
  one number, `app.version` in the pom, used by jpackage and filled into `version.properties`.
  Bump it there for a release; `AppInfoTest` checks they agree.
- **Mnemonics**: `Button`/`MenuItem` treat `_` as a mnemonic marker and hide it. Anything showing a
  file name (address bar crumbs, `MainWindow.item`) sets `setMnemonicParsing(false)`.
- **Rubber band** (`Marquee` in Details, built into `FileGrid` in the other views): event filters
  on the table. A press on a row's name (icon + text, plus a few pixels of slack) drags files; anywhere else (empty space, other columns) starts the box. Rows are tracked in
  content coordinates (index × row height) so autoscroll keeps the anchor. Shift adds, Ctrl/Cmd
  toggles.
- **Eject** (`Volumes.eject`, `MainWindow.eject`): `Volume.ejectable` marks drives people plug in
  (Linux: on a USB/MMC bus per sysfs, or mounted by the desktop under `/media`, `/run/media`; not
  internal disks under `/mnt`. Windows: `volume:isRemovable`/`isCdrom`. macOS: `/Volumes`). The
  tree shows an eject button and an *Eject* menu item for them (`TreeNode.ejectable`). The whole
  drive goes, like Windows/macOS: `Volumes.sameDrive` finds its other mounted partitions (sysfs
  parent disk). Ejecting is refused while a running operation uses any of them, moves tabs on them
  to home first and waits for them to leave (open folders and watchers keep a drive busy), then
  runs the blocking eject on `Bg`. Linux: `udisksctl unmount` each partition + `power-off` the
  disk (a failed power-off still counts: the data is safe), else `gio mount --eject`, else
  `umount`. Tests swap the real eject with `MainWindow.setEjector` (`drive` + `eject`) and show
  fake drives via `FolderTree.syncVolumes`; never eject for real.
- **Bookmarks**: one `Bookmarks` model per `MainWindow`, shared by both trees. The tree's
  Bookmarks section (`TreeNode.Kind.BOOKMARK_HEADER` / `BOOKMARK`) mirrors it via `syncBookmarks`
  and is hidden while empty. Bookmark items are lazy `FolderItem`s like volumes, but `reveal`
  only walks volumes. Mutate through `Bookmarks` (its list is read-only).
- Code style: 4-space indent, braces always, `final` classes, package-private UI internals, short
  Javadoc on non-obvious classes/methods, no wildcard imports.

## Diagnosing "stuck" operations

When a copy or move seems to hang, check the device before the app: take a `jstack` of the
running JVM and look at the operation thread's state, its kernel wait channel
(`/proc/<pid>/task/<tid>/wchan`), `/proc/diskstats` progress, and `journalctl -k`. A failing USB
drive or UAS adapter (`uas_eh_abort_handler` / device resets in the kernel log) blocks the thread
inside a kernel read; Pause and Cancel only take effect once that read returns. This happened
once with an ASMedia `174c:55aa` adapter (fix: the `usb-storage quirks=174c:55aa:u` option to disable UAS).

## Known gaps / ideas

CI (`.github/workflows/java.yml`) runs `mvn test` and builds the `-Pdist` app image on Linux,
Windows and macOS (`rust.yml` does the same for the Rust app). Its first run on Windows and macOS
(2026-10-28) found failures that are being worked through (causes not yet verified): a folder
renamed from the tree on Windows (likely watched folders inside it blocking the rename, as in the
Rust app), grid Ctrl-click and Ctrl+Shift+F on macOS (likely tests pressing Ctrl where macOS wants
Cmd), search results not leaving the list after a delete on macOS, and a new tab opened while an
operation asks (Windows and macOS). The link check in copy/move was a real bug, now fixed. The installer types (`deb`/`rpm`/`dmg`/`msi`) are untested, and on
macOS the Dock icon only comes from the packaged `.app`. Possible next steps: archive browsing,
folder-size column.
