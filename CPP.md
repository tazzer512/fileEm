# fileEm in C++ (branch `main`)

fileEm in C++20 and Qt 6 Widgets for Linux and macOS (Apple Silicon). Windows was dropped on 2026-12-04. This file is
the build/test/layout reference; the acceptance tests are the Gherkin features in `spec/features` (see
`spec/README.md`). The section titles name the milestone (`@M<n>` tags of the features) each part was built in.

What exists: core, file operations, platform services, the main window with tabs, the second side, menus, drag & drop,
eight views and thumbnails, the preview, search, bookmarks and drives, themes and the About box, and the Linux
packaging. Not done: see "Open items" at the end (the release checklist has not been run on a real Linux desktop or a
real Mac yet, and there is no AppImage). The macOS build (see "macOS" below) is only built and tested in CI, and not
signed with a Developer ID.

## Prerequisites

- CMake 3.28+, Ninja, a C++20 compiler: GCC 13+ or Clang 17+ (Linux), Apple Clang (macOS).
- Qt 6.8 or newer (Core, Widgets, Multimedia with its FFmpeg plugin, for video in the preview; Shader Tools at build
  time only, for the 3D view's shaders). Catch2 v3, minizip-ng, zlib-ng, OpenJPEG, libarchive, xz (liblzma), zlib,
  bzip2, yaml-cpp (0.8.0, `cmake/YamlCpp.cmake`, for the preview's YAML check), libopenmpt (0.8.9,
  `cmake/Libopenmpt.cmake`, a release tarball pinned by its hash, for tracker modules) and libsidplayfp (2.9.0,
  `cmake/Libsidplayfp.cmake`, the same way, for C64 SID tunes) are fetched by CMake at pinned tags (needs network and git on the first configure; no system zlib, bzip2,
  minizip, libarchive or liblzma headers are used). libarchive's configure checks add about 3 minutes to a first configure.
- **Qt without sudo** (Linux): `pip install aqtinstall`, then
  `aqt install-qt linux desktop 6.8.3 linux_gcc_64 -m qtmultimedia qtpdf qtshadertools qtimageformats -O ~/Qt` (to add the modules to
  an existing install: `-m qtmultimedia qtpdf qtshadertools qtimageformats --noarchives`). CMake finds
  `~/Qt/6.8.*/gcc_64` by itself; otherwise set `QT_ROOT` (or `QT_ROOT_DIR`, which
  `install-qt-action` sets) or `CMAKE_PREFIX_PATH`.
- **vcpkg instead** (`-DFILEEM_SYSTEM_QT=OFF`, with `CMAKE_TOOLCHAIN_FILE` of vcpkg): `vcpkg.json`
  lists the planned dependencies (qtbase, catch2, minizip-ng, openjpeg, zlib-ng). Building qtbase
  from source takes long without a binary cache, so CI uses the official Qt binaries.
- macOS (Apple Silicon, macOS 13.3+: floating-point `std::to_chars` needs it): Xcode's command line tools, `brew install cmake ninja`, and Qt through aqtinstall:
  `aqt install-qt mac desktop 6.8.3 clang_64 -m qtmultimedia qtpdf qtshadertools qtimageformats -O ~/Qt` (CMake finds `~/Qt/6.8.*/macos`).
- Linux, running the app: Qt's own libraries come with the aqtinstall download; the system needs
  `libxkbcommon`, `libfontconfig`, `libegl1`/`libgl1`.

## Build, run, test

All commands from `cpp/`; build trees go to `cpp/build/<preset>` (git-ignored).

```
cmake --preset linux-gcc-debug
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug
build/linux-gcc-debug/src/app/fileem          # the app, with your own settings in ~/.config/fileem
```

- Presets: `linux-gcc-debug|release`, `linux-clang-debug|release`, `linux-asan` (GCC debug with
  AddressSanitizer + UBSan; leak detection off), `macos-clang-debug|release` (arm64,
  macOS 13.3+; the app is `build/<preset>/src/app/fileEm.app`). Test presets have
  the same names and set `QT_QPA_PLATFORM=offscreen`.
- Warnings are errors for our targets only (`cmake/Warnings.cmake`: `-Wall -Wextra -Wpedantic
  -Werror`); third-party code from FetchContent is not
  affected. The build must stay warning free.
- `ctest -R "source files stay small"` keeps files at 1000 lines at most (`tests/file_sizes.cmake`; `AGENTS.md`).
- `ctest --preset <p> -L unit`: the Catch2 tests, one ctest test per test case.
  `-L bdd`: the Gherkin scenarios (see below). `ctest --preset <p> -R <name> --output-on-failure`
  reruns one test and prints it in full.
- Headless: `QT_QPA_PLATFORM=offscreen` (set by the test presets and the ctest tests).
  `QT_QPA_PLATFORM=offscreen timeout 3 build/linux-gcc-debug/src/app/fileem` is the start-up check.
- Formatting and lint are on demand: `clang-format -i <files>` (`cpp/.clang-format`),
  `clang-tidy -p build/<preset> <file>` (`cpp/.clang-tidy`). Neither is part of the build.
- Tests never touch real user folders, the real Trash, real drives or start programs
  (`AGENTS.md`): temp folders only (`World`), `FILEEM_CONFIG_DIR` and `FILEEM_NO_LAUNCH=1` set
  for every scenario.

## One version number

`cpp/VERSION` (one line, like `0.1.0`) is the version. `cmake/Version.cmake` reads it and generates `version.h` (with
the build date) from `src/core/version.h.in`; `core/app_info.h` exposes it, `packaging/linux/make-deb.sh` reads the same
file. The unit test (`app_info_test.cpp`) and the scenario "One version number" check that they agree; CMake re-runs when
the file changes.

## Layout

```
cpp/
  CMakeLists.txt, CMakePresets.json, vcpkg.json, .clang-format, .clang-tidy
  cmake/       Version.cmake (VERSION -> version.h), Warnings.cmake, FindFileemQt.cmake
  src/
    core/      fileem_core: no Qt (text, natural_order, formats, os, fs_util, file_entry, listing, eta,
               jobs + dispatcher, properties + session + autosave, bookmarks, search_history,
               address, places, columns, nav_history, list_status ...)
    ops/       fileem_ops: no Qt (file operations, Trash, ZIP, rename/new item; M3)
    img/       fileem_img: no Qt (image decoding; M5); fileem_img_qt: the QImageReader adapter
    platform/  fileem_platform: QtCore (shell, trash, volumes, watcher; M4)
    ui/        fileem_ui: QtWidgets (main_window, explorer_side, folder_tree + tree_model, file_tab, file_table +
               file_list_model, address_bar, snapshot; everything visible). Big classes have a source file per
               subject: main_window{,_files,_menus,_places,_session,_toolbar}, preview_window{,_entries,_save},
               preview_pane{,_text,_media}; preview_load{,_models} read and decode what the preview shows
    app/       main.cpp -> the `fileem` executable
  tests/
    fixtures/  image file builders (RawFixtures port, PSD/Netpbm/lying headers); fuzz/ libFuzzer targets
    unit/      Catch2: *_test.cpp; also tests of the test infrastructure (gherkin, driver)
    data/      checked-in test data (sample_session.properties: a session file in the format fileEm reads and writes)
    bdd/       the Gherkin runner (runner/), World (world.cpp), the driver (driver/),
               step definitions (steps/*.cpp, one per feature area)
```

Dependencies point down: `ui -> platform, img, ops, core`; nothing depends on `ui`.

## BDD: how the features run

`fileem_bdd` (`tests/bdd`) parses every `spec/features/**/*.feature` and runs the scenarios. It is
an **in-repo runner**, not `cwt-cucumber` (decision at M0): cwt-cucumber reports an undefined step
as a failure with no switch for "pending", has no notion of "highest `@M` tag of the scenario"
or of platform skips by tag; the parser is
~250 lines and handles exactly the subset the features use. The features are unchanged.

- **Parsing**: Feature, Background (prepended to every scenario), Scenario, Scenario Outline with
  one or more Examples (expanded: 376 scenario definitions are 454 runnable scenarios), data tables,
  doc strings, comments, tags on features, scenarios and examples (tags add up).
- **Skips**: `@manual` and `@windows` always (the C++ app runs on Linux and macOS only); their steps are
  gone or do nothing. A step can skip its
  scenario (`throw SkipScenario{"reason"}`), e.g. when the OS refuses symlinks.
- **Milestone gating**: a scenario's milestone is its highest `@M<n>` tag. The CMake cache
  variable `FILEEM_BDD_MILESTONE` (default 16 since M16; set it to the last finished milestone, e.g.
  `cmake --preset linux-gcc-debug -DFILEEM_BDD_MILESTONE=1`) splits the scenarios in two ctest tests:
  - `bdd`: scenarios with milestone <= `FILEEM_BDD_MILESTONE`. **Blocking**: an undefined step
    fails the scenario, like a failing step.
  - `bdd-pending`: all the others. Never fails because of scenarios: undefined steps are reported
    as *pending*, failing ones as *failed*, and the exit code stays 0 (a feature file that does
    not parse still fails it). Its summary line shows the progress.
  Raise `FILEEM_BDD_MILESTONE` in `cpp/CMakeLists.txt` when a milestone lands.
  `bdd-stubs` runs the runner against `tests/bdd/runner_features` (not part of the spec): a stub step
  for a later milestone (`needs_milestone(w, N, what)` in `steps/ui_common.h`) skips scenarios tagged
  below `N` (`SkipScenario`, reported as skipped with the reason) and stays undefined (pending, a failure
  once `N` is finished) in scenarios of `N` or later.
- **Steps**: `tests/bdd/steps/*.cpp` register `static const fileem::bdd::Step s("pattern", fn)`;
  patterns are cucumber-like (`{string}` = `"quoted"`, `{int}`, `{float}`, `{word}`, `{}`), or a raw
  regex starting with `^`. The function gets the `World` and the captured arguments
  (`StepArgs::str(i)`, `table`, `doc_string`) and fails by throwing. A step that matches two
  definitions fails as ambiguous.
- **World**: per scenario a new `<tmp>` folder (removed afterwards), `<tmp>-config` next to it as
  `FILEEM_CONFIG_DIR` (with `home/`, the scenario's `HOME` and `USERPROFILE`), `FILEEM_NO_LAUNCH=1`; `world.app()` starts
  the main window through the driver.
- **Driver** (`tests/bdd/driver`): the test hooks into the app. Steps
  talk to the app only through it; it will own the fakes (launch recorder, test trash, fake
  ejector and drives, fake clock, in-memory clipboard, listing gates). M0: start the main window,
  `wait_until(cond)` (pumps events, never a fixed sleep).
- Running part of it: `build/<preset>/tests/bdd/fileem_bdd --features ../spec/features
  --feature <path or name part> --scenario <name part> --select all -v` (`--select
  finished|open|all`, `--milestone <n>`, `--report-only`).

## Jobs, session and test data (M2)

- `core/dispatcher.h`: `Dispatcher` (post to the UI thread) and `QueueDispatcher` (the creating
  thread is the "UI thread" and runs the queue: `run_pending`, `run_until`). `core/jobs.h`: `Jobs`
  (`io` = one thread per job with a `stop_token`, `operation` = its own thread, `Generation`);
  results go through the dispatcher and a cancelled job never calls back, not even a callback
  already queued. Destroy `Jobs` before the dispatcher; its destructor cancels everything, joins
  operations, waits 2 s for I/O jobs and then leaves the stuck ones behind (a dead mount). Work
  functions that post on their own use `Jobs::dispatcher()`, which goes quiet when `Jobs` ends.
- `core/properties.h` reads and writes the `.properties` format. `Session` writes it as UTF-8 text, so non-ASCII
  stays raw (not `\uXXXX`; the pure ASCII form is `escape_unicode = true`, tested, unused). The reader is strict
  UTF-8.
- `core/autosave.h`: `Autosave` over a `Ticker` (Qt's timer later, `ManualTicker` in tests).
- `tests/data/sample_session.properties` is a reference session file (not written by `Session`): `session_format_test`
  loads it and checks that saving it again gives the same entries in the same format.
- Race tests: `Session::set_before_background_write` holds a background write on its thread.
  TSan has no preset yet; it was run by hand over the M2 and M3 unit tests (`setarch -R` is needed on
  this kernel; configure a build with `-DCMAKE_CXX_FLAGS="-fsanitize=thread -g"` and the matching C flags
  and linker flags, build `fileem_unit_tests`, run `setarch -R .../fileem_unit_tests "[ops]"`).

## File operations (M3)

`src/ops` is `fileem_ops` (no Qt; minizip-ng and libarchive are private to it, see `cmake/Minizip.cmake` and
`cmake/Libarchive.cmake`).

- **7z and RAR**: Extract here / Extract to folder take `.7z` and `.rar` (RAR 4 and 5) besides `.zip`
  (`ops/archive_formats`: the format by extension, the volumes, the folder name). They are read by libarchive
  (`v3.8.11`, static, with liblzma from xz `v5.8.4` for 7z's LZMA and LZMA2, zlib `v1.3.1` for Deflate and bzip2
  `1.0.8` for BZip2, all three built from their sources as static libraries with hidden symbols, so Qt's own zlib is
  never replaced; every other optional library off, so the app depends on nothing new, and only the 7zip, rar and rar5
  readers are registered) behind the same rules as ZIP
  (`Impl::prepare_entry` / `write_entry`, shared with `unpack_zip`): a temp folder renamed into place, names that leave
  the target or aren't valid paths skipped and reported, duplicates skipped, never more written than an entry
  declares, the free space check over the declared sizes. Links are left out and reported (a later entry written
  through one could land outside the target); a RAR hard link becomes a copy of its file, already extracted before
  it. An encrypted archive (data or names) is refused: "This archive is encrypted: fileEm can't extract
  password-protected archives." A RAR split into volumes (`name.part1.rar`, `.part01.rar`, ...) is read from part 1
  to the last one present, whichever part was picked; the folder drops `.partN`. 7z entries may be packed with LZMA, LZMA2, PPMd, Deflate,
  BZip2 or stored, with the BCJ / ARM64 filters. Old-style RAR sets (`name.rar`, `name.r00` … `name.r99`, `name.s00`, …) are read from `name.rar` too, whichever volume was picked (`.r00`–`.r99` files offer Extract; the later
  letters count only inside a set, since `.z01` is a split ZIP and `.s19` an S-record file). Extracted programs stay
  runnable (ZIP, 7z and RAR): when the entry's Unix mode has an x bit (a ZIP's only when made on Unix or
  macOS), the file gets x wherever the umask gave it r; never setuid, setgid or sticky. Tests:
  `archives_7z_rar_test.cpp` (7z archives written by libarchive's 7z writer at test time; RAR and 7-Zip-made files in
  `tests/data/rar` and `tests/data/7z` from libarchive's test suite, see their README.md).

- `file_operation.h`: `FileOperation(kind, sources, target_dir, conflict handler)` with kinds Copy, Move,
  Delete, Trash, Compress, Extract, ExtractToFolder. `run()` works on the calling thread (tests);
  `start(Jobs&)` runs it on a `Jobs::operation` thread (cancelling or destroying the `Jobs` cancels it, also
  while it is paused or asking). `handle()` is a copyable `Handle`: `progress()` (fraction, bytes and items
  done / total), `message()`, `errors()`, `result()`, `state()` (Ready, Running, Succeeded, Cancelled,
  Failed + `failure()`), `pause/resume/cancel`, `await_stopped(timeout)`. Everything is thread-safe.
  A `ConflictHandler` is asked on the worker thread (Replace / Skip / Keep both, "for all", Cancel); it gets
  a `std::stop_token` that fires when the operation is cancelled while the question is open.
- Test seams (`FileOperation::set_*`, call before the start): `force_copy_moves`, `set_syncer` (the batch
  flush; empty = no batching), `set_flusher` (the per-file flush; sees the copy and its source),
  `set_trash_backend`, `set_free_space`, `set_root_check` (tests name a harmless folder as the "root"),
  `set_progress_listener` (called on the worker after every change).
- `fs_ops.h` (`ops::sys`): throwing wrappers over the file system calls (lstat with nanosecond times,
  `renameat2(RENAME_NOREPLACE)`, `copy_file_range` with a read/write fallback, device id, free space) and
  their macOS counterparts; `durable.h`: `fsync` / `syncfs` (macOS: `F_FULLFSYNC`); `io_error.h`: `IoError`
  with the reason texts the errors list shows ("Access denied", "Not found" ...). `trash.h`: `Backend`
  (Linux: `gio trash` with an argument list, batched per 100, freedesktop fallback; macOS:
  `ops/trash_mac.mm`); `names.h`: rename (never replaces, case-only renames), new folder / file.
- Tests: `tests/unit/file_operation_test.cpp` (the operations' cases, including the
  integrity ones), `names_test.cpp`, `trash_test.cpp`; `ops_support.h` and `zip_fixtures.h` (hand-built
  ZIPs: odd names, a deflate stream of zeros for the zip bomb). The BDD steps are `tests/bdd/steps/ops_*.cpp`,
  `archives_steps.cpp`, `pause_steps.cpp`, `file_asserts_steps.cpp`. The Trash is never the real one: only
  missing paths, the `FakeTrash` of the tests or `TestTrash` (`ops_state.h`) are ever used.

## Platform services (M4)

`src/platform` is `fileem_platform` (no widgets; Qt only for the clipboard glue, `Qt6::Gui`). Interfaces and
pure functions are shared; the OS parts are separate files chosen by CMake (`*_posix.cpp` / `*_linux.cpp`,
`*_mac.cpp` / `*_mac.mm`).

- `process.h`: `Launcher` (`start` detached, `run` with timeout and captured output, `open_file`). Always an
  argument vector (fork/exec with a double fork), never a shell. Tests replace it with recording fakes.
- `shell.h`: `Shell(jobs, launcher)` with `open`, `open_terminal`, `reveal`; pure `terminal_command`,
  `show_items_argument`, `reveal_mac_command`. `FILEEM_NO_LAUNCH=1` (or `Shell::set_no_launch`) records
  "open|terminal|reveal <path>" in `Shell::launched()` instead of starting anything; the BDD world sets it.
- `volumes.h`: `Volume`, `volumes::list()`, `StoreLookup` (per-volume lookup thread with a 1.5 s timeout; one stuck
  lookup per drive is reused by later polls), `VolumeMonitor` (5 s polling job on `Jobs`, `poll_now`, changes
  delivered through the dispatcher), mount table functions (`linux_mounts`, `device_for`, `same_drive_mounts`),
  `linux_eject_commands`, `eject_error`, and the `Ejector` interface (`make_system_ejector`; Linux:
  udisksctl unmount + power-off, else `gio mount --eject`, else `umount`). Tests never eject: they use fake
  launchers or only check command lists.
- `dir_watcher.h`: `DirWatcher(jobs, dispatcher, debounce)` returns `WatchHandle`s. Keyed by real path (one OS
  watch for a folder and its link), debounced per folder (400 ms), `report_dropped_events()` (inotify queue overflow,
  FSEvents' dropped events) refreshes every folder. inotify mask has no open, access or close events (reads must
  not count as changes). A folder deleted and created again is recognised by device and inode when watched again.
  After `close()` the listener is never called, not even for a change already queued.
- `clipboard.h`: pure `encode` / `decode` of file lists (`x-special/gnome-copied-files`,
  `text/uri-list`, KDE cut marker), `uri.h` for `file://` URIs (byte-exact,
  so non-UTF-8 names survive); `file_clipboard.h`: `FileClipboard` over a `ClipboardBackend` (`MemoryClipboard`
  for tests, `make_qt_clipboard()` for QClipboard). The unit test of the glue runs on Qt's offscreen platform.
- Tests: `shell_test`, `volumes_test`, `dir_watcher_test`, `clipboard_test`; BDD steps
  `platform_shell_volumes_steps`, `platform_watch_steps`, `platform_clipboard_steps`.
- Not yet checked by hand: the clipboard against Nautilus/Dolphin and Finder.

## Images, preview text, file search (M5)

`src/img` is `fileem_img` (no Qt; OpenJPEG is private to it, fetched by `cmake/OpenJPEG.cmake`, v2.5.4,
static, no codec tools; the module unsets the `EXECUTABLE_OUTPUT_PATH` cache variable OpenJPEG sets, which would
move every executable of the project). `fileem_img_qt` is the Qt adapter.

- `decode.h`: `img::decode(path, max_side, stop_token)` -> `Image` (RGBA, `width/height` shown, `full_width/full_height`
  of the picture) or `nullopt`: never enlarged, upright, a failed, damaged or stopped decode (and any exception, even
  `bad_alloc`) is `nullopt` and costs one picture. `decode(Source&, extension, ...)` does the same over bytes. Formats
  by extension (`format_of`); everything unknown goes to the common decoder by content.
- `CommonDecoder` (injected with `set_common_decoder`; `img::install_qt_decoder()` from `fileem_img_qt`): PNG, JPEG,
  GIF, BMP ... through `QImageReader` over a `QIODevice` reading a `Source`. The size to be decoded is checked against
  `MAX_DECODE_BYTES` before `read()` (JPEG decodes reduced to `max_side` first, so its check is on the reduced size), Qt's allocation limit is raised to the same value, and the adapter does not
  apply the EXIF orientation: it reports it (`QImageReader::transformation()` mapped back to 1-8) and `img::oriented`
  turns the pixels (also used for raw previews, whose orientation comes from the container).
- Readers: `psd` (composite rows sampled; JPEG thumbnail fallback; `Stats::psd_rows_decompressed` for the test that only
  the sampled rows are unpacked), `raw` (TIFF IFDs/sub-IFDs/RW2 tag, CR3 boxes, RAF header; lossless SOF3 skipped),
  `netpbm` (P1-P6, 8/16 bit, side cap 2^18), `jpeg2000` (OpenJPEG: the pixel count is checked from the header before
  `opj_decode`; `cp_reduce` picks the smallest stored resolution at least the limit; grey keeps its stored values; a
  stop is only noticed before and after OpenJPEG runs, it has no cancel hook). All readers work on a `Source`
  (`FileSource`, `MemSource`): every read is checked against the size before anything is allocated.
  Interrupts are `img::Interrupted`, damaged files `img::Error`; `decode` turns both into `nullopt`.
- `core/preview_text` (kinds by name, text sniffing, UTF-8 then Latin-1, 256 KB) and `core/file_search` (matcher,
  `terms`, the walk with a `std::stop_token`; `Listener` with `found/entering/failed/wants_more`). The extension lists
  of all picture formats are in `core/image_extensions.h`, shared by `preview_text` and the readers.
- Fixtures (`tests/fixtures`): `fileem_fixtures` has no Qt (TIFF/IFD builder, CR2, CR3, RAF, PSD, PackBits, Netpbm,
  `png_claiming`, `bmp_claiming`, `lossless_jpeg`, `fake_jpeg` for fuzz seeds); `fileem_fixtures_qt` adds real
  `jpeg()` and `png()`. The OpenJPEG test files are copied to `tests/data/jpeg2000` (made with Pillow/OpenJPEG).
- Tests: `psd_reader_test`, `raw_reader_test`, `image_io_reader_test`, `preview_test`, `file_search_test`
  and `image_decode_test`; tests that need Qt call `testing::qt_app()` (one offscreen
  `QGuiApplication`) and carry `[qt]`. BDD steps: `steps/images_steps.cpp`, `steps/preview_search_steps.cpp`.

### Fuzzing

libFuzzer targets for PSD, raw, Netpbm and JPEG 2000 (`tests/fuzz`, only built with `-DFILEEM_FUZZ=ON`; needs
clang). Use the `linux-fuzz` preset (clang, ASan + UBSan, `-fsanitize=fuzzer-no-link` on every library, so OpenJPEG
is instrumented too):

```
cmake --preset linux-fuzz && cmake --build --preset linux-fuzz
build/linux-fuzz/tests/fuzz/fuzz_seeds build/fuzz-corpus tests/data        # seed corpus from the fixtures
mkdir -p build/fuzz-work/psd && build/linux-fuzz/tests/fuzz/fuzz_psd build/fuzz-work/psd build/fuzz-corpus/psd \
    -max_total_time=300 -rss_limit_mb=4096 -timeout=20
```

(`fuzz_raw`, `fuzz_netpbm`, `fuzz_jpeg2000`, `fuzz_tracker`, `fuzz_sid` the same; the first folder is the working corpus libFuzzer grows.)
M5 run (2026-11-16, clang 18, 300 s per target, libFuzzer, ASan + UBSan, seed corpus from `fuzz_seeds`): psd 702,721 runs, raw 3,158,599, netpbm 1,579,227, jpeg2000 5,253 (OpenJPEG decodes at ~17 runs/s); no crash, leak, timeout or out-of-memory. `-fsanitize=function` is off in the preset: it flags OpenJPEG's own function-pointer casts, which are benign. Crash inputs land in the current folder as `crash-*`; replay one with `fuzz_psd <file>`.
`fuzz_text_check` (the preview's checks and formatters; the first byte picks JSON, XML, YAML or properties; a format
that works must check clean), 2026-12-07: it found two bugs, both fixed with regression tests in `text_check_test` —
yaml-cpp 0.8.0 reading empty documents forever at a lone `,` (now a parser loop with an event handler that stops when
a document starts where the last one did, or events outnumber the text's size), and a NUL byte, which YAML doesn't
allow and yaml-cpp took for the end of the text (control characters are now refused, and every formatter reads back
its final text); then 522,507 runs in 300 s, nothing more. The xz sandbox is off (`XZ_SANDBOX=no`: it is the xz
tool's, none is built), because xz refuses it under `-fsanitize`, which had broken the preset's configure.
`fuzz_documents` (2026-12-08; the first byte picks certificates (`core/x509`), a Base64 round trip, a
PowerPoint or Excel package (the input split at NUL bytes into the parts the reader asks for) or the archive tree's
text): it found one bug, fixed with a regression test in `office_docs_test` — a sheet cell closed after its row wrote
through the row that had ended (a null map); then 1,816,815 runs in 300 s, nothing more.
`fuzz_tga` and `fuzz_svg` (2026-12-23, 300 s each): TGA 3,620,033 runs, clean; SVG found markup that hid a link from
the check (fixed, `svg_safe_test`), then 3,952,415 runs, clean. A survey of 3,000 SVGs found on a system: all accepted.
`fuzz_preview_files` (2026-12-22; the first byte picks compiled classes, STL, OBJ, Pages or Numbers messages, `index.xml`
or a file as text and raw) ran 98,813 inputs in two processes of 75 seconds: no findings.

## Drag & drop and the selection box (M10)

Files are dragged by their icon and name (a press elsewhere on a row, or on empty space, draws the box; Shift adds,
Ctrl toggles, the list scrolls while the mouse is above or below it). Every drop asks Move (default) / Copy / Cancel
once the drag ended; internal drags are accepted as Move, drops from other applications as Copy (our move deletes the
sources itself after copying). The data is `text/uri-list`, so file managers accept it. Tests: `QDrag::exec` does
nothing on the offscreen platform, so `ui::drag::set_executor` replaces it (`Driver::drag` delivers enter, move and
drop inside the drag); the real drag loop and drags to and from other programs are manual checks (the @manual
scenario). Tabs are not drop targets; the grid views take drops the same way (M11).

## View modes, item sizes and thumbnails (M11)

Each tab has one of Explorer's eight views (Extra large / Large / Medium / Small icons, List, Details, Tiles, Content;
view button, toolbar View menu, Ctrl+Shift+1..8, Ctrl+wheel). Details is the `FileTable`; the others are one `FileGrid`
per tab, made on first use, that draws the table's items and uses its selection and focus models (so commands, status
line, sorting and Space marking are the same everywhere). The filter box (left of the view and sort buttons,
136.5% of a default text field: three times the old 70%, then 35% narrower) sits between the address bar and the view and sort buttons; the bottom bar has the size controls (- / slider / +, shown for the icon views and Tiles: steps of x1.25 within
16-320 px, the slider's middle is the view's own size, a double-click on it resets). Sizes are kept per view and tab,
the session keys are (`<side>.tab.<i>.view` = `xl-icons`, `large-icons`, ..., `.size` = `large-icons:2,tiles:-0.5`).
Icons of 48 px and up show thumbnails of images (PNG, JPEG, GIF, BMP, Photoshop, camera raw, JPEG 2000, Netpbm) decoded by
`img::decode` on two threads at load sizes that are multiples of 32, kept in an LRU bounded by 16M pixels; what is no longer
in view is not decoded (the running decode is stopped), a file that has no picture is not tried again until it changes.

- **Layers**: toolkit-free `core/view_mode` (modes, steps, `SizeSteps`), `core/grid_layout` (geometry, keys, box),
  `img/thumbs` (keys, `PixelLru`, `Workers`); Qt `ui/file_grid`, `ui/thumbnails` (`Services::thumbnails`), `ui/mdi` (the icons),
  `FileTab` (view/sort buttons, size controls), `FileTable` (marking).
- **Tests**: `view_mode_test`, `thumbs_test`, `ui_views_test`; the scenarios of `ui/view_modes_and_thumbnails` and the
  Space-marking scenario (`steps/ui_views_steps.cpp`). `Driver::view_widget`, `grid()`, `click_item`, `wheel` are the
  view-aware hooks; the grid's test hooks are `lanes`, `visible_indices`, `item_rect`, `center_of`, `thumbnail`,
  `seen_ranges`, `marquee_active`, `drop_index`; `Thumbnails::set_decoder` swaps the decoder threads' decoder, `decodes()`
  lists what was decoded.
- **Visual check**: `FILEEM_CONFIG_DIR` is a temp folder and `HOME` can point at a folder of sample files: `fileem --snapshot
  <out>` writes `<out>-light.png`, `-dark.png`, the menus and `<out>-view-<id>-light|dark.png` for the eight views and `<out>-preview-floating|floating-text|docked-light|dark.png` for the preview.

## Main window (M6)

`fileem` shows one side: the folder tree, and next to it the tab (address bar, filter box, the Details list, status
line); the toolbar has icon buttons (Back, Forward, Up, Refresh, New folder, Cut, Copy, Paste, Rename, Delete,
Properties, New tab, the bookmark toggle, then View, Preview, hidden files, two sides, Tools, the palette
button (themes, light and dark) and About; see "Icons" below) (M8 added tabs, the second side and the F-key bar, M12 the preview, M15 the themes).
**Still to do**: the release checklist (see "Open items").

- **Tools (asked for 2026-12-08)**: the toolbar's `tools` button (`mdi2t-tools`, an instant-popup menu,
  `MainWindow::tools_menu()`) holds small helpers in windows of their own. **Base64 encode / decode…**
  (`tools-base64`) opens `ui/base64_window` (one window, `MainWindow::open_base64`; parentless, `WA_QuitOnClose` off,
  `KeepAbove`, deleted on close and closed with the main window): text in, Encode (UTF-8, standard or URL-safe
  alphabet) or Decode (`core/base64`: both alphabets, padding optional, white space skipped; bytes that aren't UTF-8 text
  show as hex; what isn't Base64 says which character at which position), Copy result, Use as input. Tests:
  `ui_icons_test` (`[base64]`), `x509_test` (`core/base64`).
- **Run it**: `build/linux-gcc-debug/src/app/fileem` starts the window on the session's folder (the home folder the
  first time); the session (`session.properties`) lives in the real config folder
  (`$XDG_CONFIG_HOME/fileem`, `%APPDATA%\fileEm`). `FILEEM_CONFIG_DIR=<folder>` and `HOME=<folder>` point it somewhere
  harmless for experiments. `fileem --snapshot <out.png>` renders the window offscreen to `<out>-light.png` and
  `<out>-dark.png` (run it with `QT_QPA_PLATFORM=offscreen`); look at them after every UI change.
- **Layers**: toolkit-free in `core` with unit tests: `address` (crumbs, typed text), `places` (Quick access, the
  localized XDG folders), `columns` (ids, widths, order, sort, session keys), `nav_history`, `list_status` (status
  text, type-ahead). Widgets in `ui`: `FileListModel` (master entries, hidden/filter predicate, sort: one reset),
  `FileTable` (header sort, column menu, Home/End by rows, type-ahead, selection restore in one change), `FileTab`
  (navigation, history, watching, refresh), `TreeModel` + `FolderTree` (lazy folders, marks, reveal, scroll),
  `AddressBar`, `ExplorerSide`, `MainWindow` (toolbar, the one key filter, session, autosave every 2 s). `Services`
  bundles what a window shares: `QtDispatcher`, `Jobs`, `DirWatcher`, the session, the shell.
- **Columns fit the list's width**: `columns::fit` gives the shown columns
  their saved widths when they fit; in a narrower list the Name column gives up width first (down to 120 px), then the
  others shrink in proportion to their width above 50 px, and only past those minimums does the list scroll sideways.
  `FileTable` fits them whenever the list's width changes (not its height: the horizontal scroll bar a wider column
  brings must not undo the user's drag), when the layout is applied and when a column is shown or hidden. Fitting never
  changes the saved widths (`columns.<id>.width`); a column the user drags saves that width and keeps it until the
  list's width changes. Tests: `columns_test` (the arithmetic) and `ui_views_test` (a narrower and a wider window, a
  dragged column).
- **Threading**: every file system call of navigation runs in a `Jobs::io` job: the listing, "is it a file?",
  "nearest existing folder", the watch registration (before the listing), the free space, a tree folder's subfolders,
  Quick access. Results of a stale navigation are dropped by a `Generation`; a navigation cancels a running refresh and
  resets `refreshing_` itself; a refresh asked for while navigating is ignored; the watcher's refreshes are coalesced and
  throttled to 2x the last listing time (at least 250 ms). A vanished folder opens its nearest existing parent.
  Destroying a tab or tree node cancels its jobs and waits up to 2 s for them (the jobs use the watcher, which dies
  before the job registry).
- **The tree**: nodes are a plain tree (`TreeNode`) behind a `QAbstractItemModel`; a folder holds a "Loading..." row until
  its subfolders are read, children are synced by path with minimal inserts/removals (so expansion, the selection and
  watches survive), loaded and expanded folders are watched. A selection change counts as the user's pick only when it
  names a different item than before (Qt also reports a selection when rows next to it come and go) and the program
  never navigates through its own changes (`programmatic_`). The tab's folder is marked `CurrentRole` (boxed) and its
  ancestors `OnPathRole` (bold); branches `reveal()` expanded are folded again when the path leaves them, branches the
  user opened stay. Scrolling happens only while shown, `setAutoScroll(false)` keeps a click from moving the tree.
- **Tests**: `ctest -L unit` (`address_test`, `places_test`, `columns_test`, `nav_history_test`, `list_status_test`,
  `ui_models_test`) and the 45 scenarios of `ui/browsing`, `ui/columns_and_keyboard`, `ui/folder_tree_and_watching`
  (`tests/bdd/steps/ui_*_steps.cpp`). The **driver** starts the real `MainWindow` on the scenario's temp config folder
  (`FILEEM_CONFIG_DIR`) with `HOME` pointing at `<config>/home`, sends keys through `QTest::keyClick(QWindow*)` (so the
  application's key filter sees them like a user's), clicks with `QTest::mouseClick` on the real widgets, and holds
  listings with `Driver::hold_listing` (a gate in `FileTab::set_after_listing`, which runs in the listing job). The
  World keeps its config folder next to `<tmp>` (`<tmp>-config`), not inside it.

## File commands, dialogs and clipboard (M7a)

Done: F7 / Ctrl+Shift+N new folder, F2 rename (only the base name preselected, a case-only rename goes through a
temporary name, tabs inside a renamed folder follow), Delete / F8 to the Trash and Shift+Delete permanently (both
ask first; the buttons read "Move to Trash" / "Delete"), Ctrl+C / Ctrl+X / Ctrl+V through the OS clipboard (a pasted
cut moves once, then clears), and the refresh of the tab and tree showing a folder an operation touched. Path-taking
versions exist for M9's menus: `new_file_in`, `duplicate`, `delete_paths`, `rename(path)`, `paste_into`.
(M7b below added the progress rows, inline conflict questions, quitting with operations and Properties.)

- `ui/dialogs`: never blocking. Each dialog opens window-modal with `QDialog::open()` and reports through a callback
  (no nested event loop in a key handler). All are a `QDialog` named `dialog`; buttons `dialog-ok` / `dialog-cancel`,
  name field `dialog-editor`, validation line `dialog-error`. The name dialog checks `validate_name` and the caller's
  validator on OK and stays open with the message. Focus returns to the widget that had it.
- `ui/operation_ui`: `OperationUi::run(kind, sources, target, on_done)` starts the operation on its own thread and
  registers it; a 30 ms timer polls the handles (finished: folders touched = target + the sources' parents go to
  `on_done`, then failures and per-item errors show as dialogs; 350 ms old: a row). `rows_shown()` says whether any
  operation ever got a row. `operation_icon(kind)` is the operation's icon, in its row and in its dialogs (`ui/icon_label`,
  `set_dialog_icon`). `MainWindow::busy()` includes running operations, so the driver's `wait_idle` waits for them.
- `Services` holds the Trash `Backend` (default `system_backend()`) and the OS clipboard + `FileClipboard`. The driver
  replaces the Trash with one the system "doesn't have" (Delete then asks to delete permanently) and scenarios put in
  a `TestTrash` with `Given a test trash`; the clipboard is Qt's offscreen one in tests.
- Tests: `ui_dialogs_test` (dialog and `OperationUi` behaviour), 12 scenarios of `ui/file_commands` and
  `ui/clipboard_and_progress` (`steps/ui_commands_steps.cpp`); `qt_app()` is a `QApplication` now (widgets).

## Progress window, quitting, Properties (M7b)

Done: `ProgressWindow` (one per main window, `ui/progress_window.*`): a row per operation still running after 350 ms
(title, current item, bar, detail line `42%   ·   1.2 GB of 3 GB   ·   40 MB/s   ·   About 1 minute left`, Pause/Resume,
Cancel), titled "N operations in progress" (the row's own title for one). A 1 s ticker feeds `Eta` (`tick(now_nanos)`;
tests call `stop_ticker()` and tick with their own clock); paused and asking rows reset it, so no estimate is guessed.
Escape cancels only with exactly one row; closing the window cancels all; the window hides with the last row.
The window keeps its width while it works: every row is `ProgressWindow::ROW_WIDTH` wide, and paths (the
current item, a question's Source and Existing) are `ui/elided_label`s: one line, cut from the left ("…/folder/file.txt")
when too long, the whole path in the tooltip; the height still follows the rows and questions.
Name conflicts are asked inside the operation's row (`OperationUi` gives each `run()` a `RowConflictHandler`: it builds
the question on the worker thread, posts it to the UI, and waits on a `condition_variable_any` with the engine's
`stop_token`, so Cancel wakes it). No modal dialog, the UI thread never blocks; Pause is disabled while a row asks.
Closing the main window with operations running asks ("Stop and quit"), cancels them and waits for their cleanup with
`OperationUi::cancel_all` (a 20 ms poll of `await_stopped`, event loop running, 15 s limit), then closes.
`cancel_all_and_wait` is the blocking variant for tests and shutdown. Properties (`ui/properties_window.*`, Alt+Enter
in the list, `MainWindow::show_properties(paths)` for M9's menus): a non-modal `QDialog` (type, location, link target,
size, dates, attributes; several items show a total); folders are counted by `core/measure`
on a job that is cancelled when the window closes. Test hooks: `OperationUi::row_id/progress_window/progress_visible`,
the window's `pause_button/cancel_button/conflict_button/detail_text/current_text/current_shown/is_asking`, `PropertiesWindow::value/measure_job`,
`Driver::press_in`. M7 is done. Not done: the real app icon on the window (M15). The three @M7 scenarios that needed M8
("Keep both", "Two operations ask at once", "refresh every tab and tree") run for real since M8.
Tests: `ui_progress_test`, `measure_test`, `steps/ui_progress_steps.cpp`, `steps/ui_properties_steps.cpp`.

## Tabs, second side, F-key bar, session (M8)

Done: `ExplorerSide` (`ui/explorer_side.*`) is a folder tree plus a `QTabWidget` of `FileTab`s (document-mode tab bar,
closable, movable = drag to reorder, a "+" corner button, middle-click closes, a per-request tab menu
`ExplorerSide::tab_menu(tab)`: Duplicate tab, Open in other side, Close tab, Close other tabs; the last tab is never
closed; new tabs inherit the active tab's folder and view). `MainWindow` owns two sides in a `QSplitter` (`sides_`),
the second hidden until F9 (`set_dual`; hiding it while active hands the focus to the left), the active side
(`active_side()`, an accent line on top of it only in dual mode) follows focus changes and any mouse press in a side,
Tab and Shift+Tab (from anywhere in the main window but a field being typed into, `editable_text`: the address bar,
the filter, a rename, the preview while editing keep their Tab; since 2026-12-08 also from the docked preview's text, the
tab bar and the tool boxes; `cycle_focus` goes round the left tree, the left files and the
right files when the second side shows, back with Shift+Tab; a click into the right tree counts as between the left and
the right files), F5/F6 (`transfer_to_other`) ask `dialogs::ask_target`
(prefilled with the other side's folder, all selected) and check the folder in a `Jobs` job before running the
operation. The F-key bar (`build_function_bar`, buttons named `fkey-F2` ... `fkey-Tab`, text "F2 Rename") sends the
command and puts the focus in the list first; F5/F6 are disabled without the second side; F3 toggles the preview (M12). `refresh_dirs` and `show_created` refresh every tab and tree on both sides. The window title is
"<folder> — fileEm". Session: both sides save `<id>.tabs`, `.selected`, `.tab.<i>` (+ `.view`,
`.size`, parsed since M11), `.treeWidth`; `dual`, `split.sides`;
tab entries of other keys (theme, ...) are untouched, the preview's keys are written since M12, `remove_prefix("<id>.tab.")` drops the tabs that are
gone. A tab that is still being opened saves the folder it was asked to open (`FileTab::saved_dir`), never the home
folder. Window geometry reads numbers written as doubles (`window.w` is "1100.0": `get_int` returned the default, so the
size never came back before M8). The tree width and the sides' split are pixels only once laid out: they are kept
as wanted values until the first resize. Ending: `MainWindow::terminate()` (SIGTERM/SIGHUP/SIGINT through
`ui/termination.*`, a self-pipe + `QSocketNotifier`; `main()` installs it) saves the session, cancels the operations
(3 s, event loop running; also while the user's "Stop and quit" waits, whose question it closes) and closes without
asking. `commitDataRequest` (X11 XSMP when Qt has `xcb-sm`, macOS's log out) only saves
(`end_session()`), since the end can still be vetoed; the operations are stopped on `QCoreApplication::aboutToQuit`
(`cancel_all_and_wait`, 3 s). Tests: `ui_tabs_test` (34 cases),
`steps/ui_tabs_steps.cpp` (tabs and dual-pane, the session scenarios, sessions with unknown keys), the SIGTERM and refresh
steps at the end of `steps/ui_progress_steps.cpp`.

## Install and packages (M16)

All from the repository root. The app needs its Qt next to it: `cmake --install <build> --component fileem --prefix
<folder>` makes a folder that runs without an installed Qt (`bin/fileem`, `lib/` with the Qt libraries, `plugins/` with
the ones Qt loads by name: xcb, Wayland and its shells and decorations, offscreen, image formats, input methods, the
desktop's file dialogs). The component `fileem` leaves out what fetched projects (OpenJPEG) would install.

- **Linux, per user** (no root, `~/.local/share/fileem-cpp`, launcher entry and icons):
  `cpp/packaging/linux/make-dist.sh && cpp/packaging/linux/install.sh`; `install.sh --uninstall` removes it and keeps
  the settings (`~/.config/fileem`). `make-dist.sh` builds `linux-gcc-release` into `cpp/build/dist`.
- **Linux, .deb**: `cpp/packaging/linux/make-deb.sh` after `make-dist.sh` writes `cpp/build/fileem-qt_<version>_<arch>.deb`
  (`/opt/fileem-qt`, `/usr/bin/fileem-qt`, the entry and icons; about 22 MB). It conflicts with the older `fileem`
  package, which used the same app id `com.fileem.FileEm` for the launcher entry and icons (`install.sh` replaces an
  entry with that id too).
- **CI** (`.github/workflows/cpp.yml`) packages macOS only: it uploads `fileem-qt-macOS` (the dmg and a zip of
  `fileEm.app`, see "macOS"), the files a GitHub release is made from. Linux packages are made locally, as above.
- Tests: `packaging_test` (install refuses without a build, reinstalling replaces, the .deb's files, owner and
  permissions) and `steps/packaging_steps.cpp` (the packaging scenarios install this build's component into a temp
  folder and start the app from there with `LD_LIBRARY_PATH` cleared). Install tests use a stand-in folder and
  `XDG_DATA_HOME` in a temp folder, never the real `~/.local`.

## Themes, the app icon and About (M15)

`core/theme` (families, sheet names, colour and token parsing, contrast) and `ui/themes` (the process's theme: the
application style sheet and palette, the app icon). The sheets live in `src/ui/themes` and are compiled in as resources
(`:/themes/<name>`): `app.qss` under every theme, and for each family but Classic a shape sheet `<id>.qss` whose colours
are `@token`s and `<id>-light.colors` / `<id>-dark.colors` (`token: colour;` per line) that define them. A new colour:
add the token to both colour sheets of every family (`theme_test` checks they define the same tokens and every one the
shapes use); a new text colour on a surface: add the pair to `theme::text_pairs()` (contrast at least 4.5). The app
icon's PNGs and the macOS `.icns` are in `cpp/packaging/icons`, drawn by `cpp/tools/make-icon.py` (Pillow). Tests:
`theme_test`, `ui_theme_test`, `steps/ui_theme_steps.cpp`. Visual check: `fileem --snapshot <out>` also writes
`<out>-theme-<id>-<mode>.png` (+ `-menu.png`, `-about.png`) for the ten looks.

- **The macOS theme's title bar (Linux, Wayland; asked for 2026-12-14)**: GNOME draws no title bars for Wayland apps,
  so Qt draws them with a decoration plugin (Adwaita's grey buttons). fileEm builds its own into the executable
  (`ui/wayland_decoration.cpp`, a static plugin: `QT_STATICPLUGIN` on that file, `Q_IMPORT_PLUGIN` in `ui/app_setup`;
  only when CMake finds `Qt6::WaylandClientPrivate` and `wayland-client.h`, which define `FILEEM_WAYLAND_DECORATION`)
  and asks for it with `QT_WAYLAND_DECORATION=fileem` (`ui::use_own_title_bar`, unless the variable is set already;
  programs fileEm starts inherit it, and Qt apps that don't know the name fall back to their default). It keeps Qt's
  Adwaita decoration inside and hands it everything (margins, mouse, drawing) unless the qApp property
  `mac_titlebar::kProperty` is `"macos"`, which `themes::apply` sets for the macOS family; then it draws
  `ui/mac_titlebar` (traffic lights on the left with their symbols on hover, grey without the focus, the title, rounded
  top corners, a shadow) with Adwaita's margins, so changing the theme repaints the open windows' title bars without
  resizing them (the decoration watches qApp's property and palette changes). It uses Qt's private WaylandClient API
  (`QWaylandAbstractDecoration`), so a Qt upgrade may need it adjusted. On X11 and macOS the window manager draws the
  title bar. Tests: `ui_titlebar_test` (layout, colours, drawing, the theme's switch, the plugin's registration, the
  environment variable); the plugin's input handling needs a compositor and is checked by hand.
- **The macOS theme's toolbar icons (asked for 2026-12-14)**: `mdi::toolbar_icon` (every toolbar button) draws the
  glyph, except under the macOS theme when the system's icon theme has the freedesktop symbolic icon that
  `core/toolbar_icons` names for it: then the icon's shape in the same toolbar colours (normal, disabled, checked).
  `ui/system_icons::find` looks in `WhiteSur` first, then the system's own theme (`QIcon::themeName()`), through
  `QIcon::themeSearchPaths()` and each theme's `index.theme` `Directories` (cached); its `QIcon::name()` is then the
  symbolic name. A new toolbar button needs a name in `core/toolbar_icons` (`ui_titlebar_test` checks every button).

## Icons

Material Design Icons, by ikonli's names (`"mdi2f-folder"`): the glyphs the app uses are a subset font
(`src/ui/icons/materialdesignicons-subset.ttf`, 11 KB, embedded as the resource `:/mdi/...`; licence Apache 2.0 in
`LICENSE-materialdesignicons.txt`, installed to `share/doc/fileem`). `ui/mdi` draws them: `mdi::icon("mdi2c-content-copy",
"<colour class>")` gives a `QIcon` whose engine draws the glyph when it is painted, in the colour the current theme gives
the class (`icon-folder`, `icon-quick`, `icon-volume`, `icon-header`, `icon-bookmark`, `icon-missing`, ...; none =
the text colour, `toolbar` = the toolbar's; disabled, selected and checked (accent) states too), so a theme change
recolours every icon without setting it again. The font is a `QRawFont` of the embedded bytes, never added to Qt's font
database (`addApplicationFont`): there a fallback can pick it for text (an offscreen platform once drew every letter
0 px wide; `ui_icons_test` checks it stays out). Class colours default to `app.qss`'s; a theme retints one with a token
of the same name in its `.colors` files (Aurora's file types, `toolbar-icon` and `icon-header`, Adwaita's `icon-folder`,
macOS's `icon-header`, `icon-quick`, `icon-volume`). `mdi::for_category` / `mdi::pixmap` are the file types' icons
(`core/file_types`). Names written in the code are checked while compiling (`mdi::Name` is consteval over the generated
table); names from tables (`file_types`, `view_mode`, `places`, `menu::icon_for`) go through `mdi::icon_named` and
`ui_icons_test` checks every one.

- **Adding an icon**: put its ikonli name in `src/ui/icons/mdi-names.txt`, then regenerate the
  font and the table (`mdi_table.inc`) from ikonli's jar (`https://repo1.maven.org/maven2/org/kordamp/ikonli/ikonli-materialdesign2-pack/12.3.1/ikonli-materialdesign2-pack-12.3.1.jar`):
  `python3 -m venv /tmp/venv && /tmp/venv/bin/pip install fonttools && /tmp/venv/bin/python cpp/tools/make-icon-font.py`
  (`--jar <the downloaded jar>`, or a copy in `~/.m2` is found by itself). The script takes the code points from
  ikonli's own enum classes, cross-checks them against the font's glyph names, renames the family ("fileEm MDI") and fixes
  the webfont's left side bearings (all 0, which FreeType trusts); the same input gives the same file.
- The F-key bar keeps its text. Widgets that show an icon carry its name as the `icon-id` property (tests).
  The unit tests' `QApplication` is never destroyed: removing the application font at a static destructor's time crashes.

## The preview (M12)

F3, the toolbar's Preview button (checkable) or the F-key bar's F3 show the preview of the active tab's selection (the
focused item when it is selected, else the first selected one): in a window of its own (first to the right of the main
window; size and place in `preview.width/height/x/y`) or docked on the right of the sides (`preview.docked`, the
divider as a fraction in `split.preview`; the docked pane is the fixed-width side of `MainWindow::outer_splitter()`).
`preview.enabled` brings it back at the next start. F3 and Escape in its window, closing it, the docked pane's close
button and F3 again switch it off. A selection change waits 120 ms (arrow keys through a folder load only the last
item); a new load cancels the one before. Pictures come from `img::decode` at 4096 px (Photoshop, JPEG 2000 and Netpbm
at 2048), never enlarged and fitted to the pane until the user zooms; Ctrl+wheel and the buttons (Zoom out/in, Fit, 100%)
zoom, a drag on the picture pans (no pan arrows: removed on request); text (UTF-8 then Latin-1, 256 KB, binary refused) zooms
by font size. A longer text shows its first 256 KB with "… (reading the rest of the file)", and
the rest is read in the background after it, 1 MB at a time (`preview::read_more`: pieces end at a line end and keep the start's encoding), up to 64 MB with a note
past that; each piece is added where the text ends while the scroll position, the cursor, the line filter and the find
bar's current match stay; the quick edit is offered once the whole file is in. A new file or a reload drops the pieces
(generation); tests make the sizes small with `PreviewWindow::set_whole_text_limits_for_tests` and act between
pieces with `hold_pieces_for_tests`. The scenario "Long text is shown whole" replaced the old cut at 256 KB on request. Folders, binary files and pictures a decoder cannot show give a message with the name, type and size.
Showing the window hands the activation back to the main window and keys pressed in it go on to the file list.
- **Layers**: toolkit-free `core/preview_zoom` (limits, steps, fit, decode sides, messages) over `core/preview_text`;
  Qt `ui/preview_pane` (the content: a message, a picture or text, and the buttons), `ui/preview_window` (the window,
  settle timer, generation counter, load job and the docking callbacks), `MainWindow` (the splitter, the actions, the
  session), `FileTab::preview_entry` and `ExplorerSide::tab_selection_changed`.
- **Turning and image information **: the tools sit on the left on
  one row: zoom, Rotate left / Rotate right, Save (these three only for pictures, since 2026-12-08), then the information button and a summary
  ("1200 × 800 · PNG · 130 KB") that shrinks first in a narrow pane. Turning only changes the view until Save, which is enabled while the
  picture is turned and the type can be kept turned: JPEG keeps its compressed data and gets a new EXIF orientation
  (`img/rotate`: lossless; the tag is changed in place, added to IFD0 by rewriting IFD0 at the end of the Exif block so
  no other offset moves, or a small Exif block is added after JFIF), PNG and BMP are re-encoded turned (`img/qt_rotate`,
  lossless). Other types turn in the view only (Save's tooltip says why). The save runs in an I/O job and replaces the
  file in one step (`ops/rewrite`: hidden `.fileem-<random>.part` sibling, size check, flush, the file's permissions,
  rename; a link's target changes; a read-only file is refused); an error opens a dialog and the turn stays. Another
  file shows as it is (an unsaved turn is dropped). The information button opens a popup (`img/info`: dimensions, type,
  size, modified, orientation, folder, and from the EXIF of a JPEG, TIFF or TIFF-based camera raw `img/exif`: camera,
  lens, date taken, shutter speed, aperture, ISO, exposure compensation, focal length (and its 35 mm equivalent),
  exposure program, metering, flash, white balance, software; APEX shutter and aperture values stand in when a camera
  wrote only those; every offset bounds-checked, numbers never in the locale's format).
- **Video**: the extensions of the Video category (`mp4 mkv avi mov wmv webm m4v mpg mpeg flv 3gp ts`) are
  `preview::Kind::Video`, played by `ui/video_view`: Qt Multimedia's `QMediaPlayer` (FFmpeg backend, its own threads; a
  job first checks that it is a regular file) decodes into a `QVideoSink`, and each frame goes as a `QImage` to the pane's picture canvas, so fit, zoom and
  drag work as for a picture (no `QVideoWidget`: it needs a native window the offscreen platform lacks). A file opens
  paused on its first frame; the bar under it has Play / Pause, a position slider (drag or click to seek), the time
  ("0:12 / 1:05") and Mute; a click on the picture plays or pauses. Another file, switching the preview off or hiding it
  stops or pauses it. The information button shows the dimensions, duration, frame rate, codecs, type, size, modified
  and folder (`img::info::describe_video`, filled in as the player learns them); a file the player can't open gives
  "Cannot play this video: <reason>". While paused, the camera button (`preview-video-snapshot`) saves the frame on
  screen as a PNG next to the video ("clip frame 1-05.png", "(2)" when taken) in an I/O job through
  `ops::write_new_file` (temp sibling, flushed, renamed without replacing: nothing existing is ever overwritten); the
  bar says "Saved as …" for a few seconds. Packaging: `multimedia/libffmpegmediaplugin.so` and the FFmpeg libraries it
  needs (it also pulls in Qt Quick and QML: the Linux dist folder grows to about 112 MB); macdeployqt adds them on
  macOS. Tests play a Motion-JPEG AVI that `fixtures::mjpeg_avi` writes (one colour per frame), so no video files and
  no encoder are needed.
- **More pictures (2026-12-23)**: WebP, TIFF and ICO (its biggest size) decode through Qt's plugins
  (`image_ext::is_common`; aqt module `qtimageformats`), TGA through `img/tga`, as previews and thumbnails. **SVG** is a picture too, drawn as big
  as the preview wants it (at most 2048 pixels); "Show as…" gives its text, and one that can't be drawn shows its text.
  Before anything draws it, `core/svg_safe` blanks links to other files (Qt opens them: a pipe would hang the job) and
  refuses drawings that nest, repeat or use themselves too much. It reads the markup as strictly as it judges it:
  style sheet instructions are blanked (Qt opens those too), and malformed tags, attribute defaults in a DOCTYPE and
  unusual encodings are refused, so a link can't hide in what two readers see differently. Qt tells pictures by their content, so a drawing can hide
  behind any name: bytes from archives and documents go through `img::picture_of`, never `QImage::fromData`.
  **Moving GIF and WebP** pictures play (`img/animation`, `ui/moving_picture`): frames are decoded in jobs a few ahead
  (at most about 48 MB), shown at the picture's own pace while the pane is seen; `preview-moving` pauses.
  Tests: `picture_formats_test`, `svg_safe_test`, `preview_pictures_test`.
- **Folders (2026-12-23)**: the preview counts a folder in a job (`core/folder_summary`): the files and folders in it, the
  size of everything, the eight largest files; links aren't followed, it reports as it goes and stops after a million
  items or 30 seconds.
- **Music (asked for 2026-12-10)**: the Audio category but MIDI (`mp3 flac ogg oga opus wav m4a aac wma
  aiff`) is `preview::Kind::Audio`, played by `ui/audio_view` (a page of the pane's stack, `PreviewPane::Content::Audio`):
  `QMediaPlayer` as for videos, opened paused. It shows the cover picture (if the file has one), the title
  (else the file's name) and "artist · album · year", the visualiser, and a bar with Play / Pause, the position slider,
  the time, Mute and the visualiser button (`preview-audio-visualiser`). The **visualiser** is an equaliser-style
  spectrum (`ui/spectrum_view` over the toolkit-free `core/spectrum`): the samples the player plays come through a
  `QAudioBufferOutput` (Qt 6.8), are mixed to mono into a 2048-frame window, Hann-windowed and FFT'd into 32 bands spaced
  on a log scale from 40 Hz to 16 kHz on a 60 dB scale; bars jump up and fall back, peak caps hold 0.6 s. Its timer
  runs only while it is shown and something moves; turned off it is hidden and analyses nothing. The button goes through
  the **visuals** (asked for 2026-12-23; `ui/visuals`: bars coloured by height from green to red, a wave for every
  channel, coloured levels in blocks; `ui/demo_scene`: an Amiga-style scene, drawn 480 lines high and enlarged, moved
  only by the music: five shots of eight beats that fade into each other, with a dancer in silhouette, `ui/dancer`,
  our own figure of smooth curves (limbs as `flesh` around their bones) with a pose for each of 16 beats, legs worked
  out from where the feet stand, and hair that trails; behind her fly three to five wireframe solids, `ui/wireframes`,
  drawn by lot for every shot, that swell and turn away on the beat)
  and off; a click in the picture goes to the visual's next colour scheme (three each). Session: `preview.visual`,
  `preview.colours.<visual>` (`preview.visualiser` is read from before). The waves are the speakers' (`push`), or the
  channels `ModulePlayer::channels_heard` gives, kept only while the waves show: a SID's three voices worked out from
  what the tune writes to the chip (`img/sid_voices`), a module's tracks from the module once more per track with the
  others muted (at most 16 tracks and about 48 MB, at a quarter of the rate; else left and right). Tests: `visuals_test`.
  The information button shows title, artist, album, year,
  genre, track, duration, codec, bit rate, sample rate and channels (`img::info::describe_audio`; rate and channels come
  from the samples, so after playing starts). Known gap: Qt's player drops a date tag that is a bare year ("1987").
  Tests: `spectrum_test`, `preview_pane_test` (`[audio]`), `rotate_test` (`describe_audio`); they play WAVs that
  `fixtures::wav` writes, silently: `AudioView::set_silent_for_tests` (in `qt_app()` and the BDD runner) gives the
  player no audio output, so nothing is heard and no sound device is needed.
- **Tracker modules (asked for 2026-12-10)**: ProTracker MOD, OctaMED (`med`, `mmd0`..`mmd3`), Scream
  Tracker, Fasttracker, Impulse Tracker, Oktalyzer and the other formats in `file_types::is_module` (all in libopenmpt's
  list, tested; left out where the extension usually means something else, like `stp`) are Audio files and
  `preview::Kind::Module`; so is an Amiga-style name, `MOD.name`, `MED.name` or `OKT.name` (`file_types::module_prefix`,
  only when the extension says nothing else). They play in the same music view. libopenmpt 0.8.9 (BSD) is fetched as
  its release source and built as our static `fileem_libopenmpt` (`cmake/Libopenmpt.cmake`, URL + SHA-256; none of its
  optional libraries, so MO3's MP3/Vorbis samples play silent and J2B isn't read). `img/tracker` wraps it toolkit-free:
  the load job reads the file (at most 64 MB) and parses it there, never on the UI thread; a module that isn't one says
  "Cannot play this module: …". `ui/module_player` plays it: a thread of its own renders 32-bit float stereo at 48 kHz
  up to half a second ahead (a module with many channels never stalls the UI), and a 15 ms timer on the UI thread
  pushes it to a `QAudioSink` (250 ms buffer). The position is what the sink has played (`processedUSecs`), and the
  samples go to the visualiser when they are heard, not when rendered. It plays once to its end (Play starts it again).
  The heading is the module's title (else the name) with "artist · format · year"; the information adds Format, Tracker,
  Channels (the module's), Patterns, Instruments, Samples and Subsongs ("MOD · 0:03 · 4 channels · 2.1 KB"). Silent
  (tests, or no sound device that takes float samples): a clock consumes the samples in real time instead. Tests:
  `tracker_test` (`fixtures::protracker_mod` and `fixtures::octamed_mmd0` write tiny modules: a looping square wave;
  facts, length, seek, refusals, cut-short files) and `preview_pane_test` (`[module]`); the sink itself is only
  exercised by the hidden `[.sound]` test, run by hand on a machine with a sound device (it plays muted).
- **C64 SID tunes (asked for 2026-12-10)**: `sid`, `psid` and `rsid` files are Audio and
  `preview::Kind::Sid`, played in the same music view by the same `ui/module_player` (which renders any
  `img/music_source`). libsidplayfp 2.9.0 with reSIDfp (GPL 2 or later; fileEm is GPL 3) is fetched as its release
  source and built as our static `fileem_libsidplayfp` (`cmake/Libsidplayfp.cmake`: its configure isn't run; config.h,
  siddefs-fp.h and sidversion.h are written there; reSIDfp behind our own builder, the internal MD5; the C64 driver binaries
  come prebuilt in the release). `img/sid` wraps it: the load job reads (at most 128 KB) and parses the tune; reSIDfp
  resamples (`RESAMPLE_INTERPOLATE`) to 48 kHz mono, played on both sides. **No C64 ROMs** are used or shipped: PSID
  tunes run on libsidplayfp's own driver; a tune that needs BASIC says so ("Cannot play this SID tune: it needs the
  C64's BASIC, which isn't included"). A SID tune has no end and the file says nothing of its length (no HVSC
  Songlengths database): a song ends after `sid::SONG_SECONDS` (3 minutes), or after 5 seconds of silence. The slider
  seeks (asked for 2026-12-23; `ui/seek_slider`: a click beside the handle goes there, in videos too): the emulator can't jump, so it runs the C64 to the place without the sound chip, which is
  nearly all of the work (`img/sid_chip`, compiled with libsidplayfp for its inner headers), and the last second with it;
  back means from the start. A newer request interrupts a seek. A song that ends is followed by the next one, the last
  one by the next SID tune in the file list (`DockHost::next_tune`; not when something else is selected); the repeat
  button (`preview-audio-repeat`, session `preview.repeat_song`) keeps the song. A file with more songs
  (subtunes) shows previous / next song buttons (`preview-audio-previous-song`, `-next-song`, round) and "2 / 14"; a
  song starts from its start and plays on when the last was playing. The heading is "author · PSID · year" (the year
  from the release line); the information adds Released, SID chip (MOS 6581 / 8580), Clock (PAL / NTSC) and "Song 2 of
  14" ("SID · 14 songs · 4.2 KB"). Header texts are Latin-1, shown as UTF-8. Tests: `sid_test` (`fixtures::psid` writes
  a PSID whose 6502 init sets the SID's first voice to a held pulse at 255 Hz, 511 Hz in its other songs: the pitch is
  measured from the rendered samples; refusals at every cut length) and `preview_pane_test` (`[sid]`). Debug builds
  emulate at about real time, release builds far faster. MrSID pictures share the `.sid` extension: they say "Cannot
  play this SID tune".
- **Text tools**: a word wrap button (`preview-wrap`, off by default, kept for the next file) and a find
  bar (`preview-find`: every match marked, Enter / Shift+Enter step round, Escape closes; it stays on for the next text
  file without taking the focus from the list).
  A line filter (`preview-line-filter`: only the lines that match, `*` and `?`, never a regex, case ignored, anywhere in
  the line; "12 of 340 lines"; cleared when another file shows, Escape shows every line again). Log files (`*.log`,
  `*.log.<n>`) colour their lines by their first level word (`core/preview_lines` `log_level`: errors red, warnings
  yellow, debug green; colours `log-error`, `log-warning`, `log-debug` in `ui/mdi`'s defaults, which a theme may
  retint). A log file's level box (`preview-log-level`: All, Fatal, Error, Warning, Info, Debug, Trace; asked for
  2026-12-07; exactly that level since 2026-12-08, as wide as its longest item) shows only the lines at that level
  (`core/preview_lines` `log_severity`, the first level word, info and notice included, and `lines_at_level`): a line
  without a level, or an indented one (a stack trace, whatever words it holds), goes with the line above it, lines before
  the first level show only for All. "12 of 340 lines" next to it; it works together with the
  line filter (lines that pass both) and the quick edit (hidden lines stay as they were), and the choice is kept for the
  next log file. Programming languages and formats are coloured by syntax (`core/syntax`: the language by file name or
  extension, a line scanner with a state for what goes on to the next line: block comments, Python's and TOML's triple
  quotes, JavaScript templates, XML comments, CDATA and tags; C/C++, C#, Java, Kotlin, Scala, Groovy, JavaScript,
  TypeScript, Go, Rust, Swift, Dart, PHP, CSS/SCSS, Python, Ruby, Lua, shell, PowerShell, batch, SQL, CMake, Makefile,
  Dockerfile, ignore files; JSON keys, YAML, properties / INI / systemd units / .env, TOML, XML / HTML / SVG; colours
  `syntax-comment`, `-string`, `-number`, `-keyword`, `-literal`, `-key`, `-tag`, `-attribute`, `-section`, `-meta` in
  `ui/mdi`'s defaults). One highlighter (`TextHighlighter`) does both; one button (`preview-colours`, the palette, its
  tooltip naming the language) switches them, on by default and kept. Markdown files show rendered by default
  (`preview-markdown` switches to the text and back, kept; GitHub dialect, links not followed, nothing loaded: `ui/rendered_view`).
  The text's zoom is kept for the next text file.
- **Quick edit**: `preview-edit` makes a text file editable (not a truncated one, not one whose lines end
  in more than one way, not an Outlook message); Save or Ctrl+S saves, Cancel and Escape ask before dropping changes.
  While it is being edited the text has a red border, focused or not (asked for 2026-12-07; the property
  `editing="true"` on `preview-text`: the theme sheets' `@danger`, `app.qss`'s red under Classic, which gets a frame
  only while editing).
  It works while the line filter shows some lines too: the edited view's lines go back among the hidden ones
  (`preview::merge_filtered_edit`: unchanged shown lines are found again, changed ones replace theirs in place, new
  ones follow the shown line above them, hidden lines stay as and where they are), so the save always writes the whole
  file; another filter while editing is made from the edited whole text. The save (`PreviewWindow::save_text`, an I/O
  job) reads the file again and refuses when it no longer reads as what was opened, then writes the edited text in the
  file's own encoding (UTF-8 with or without its byte order mark, or Latin-1, refusing characters Latin-1 lacks) and
  line ends (`preview::encode_edit`) through `ops::rewrite_file` (temp sibling, flushed, renamed). The editor's raw text
  is used (`toPlainText` would turn non-breaking spaces into spaces). While there are unsaved changes, selecting another
  item asks (once) whether to discard them (Discard shows the selection, Cancel keeps the edited file), and switching
  the preview off, closing its window or quitting asks first.
  While editing, Tab and Shift+Tab indent instead of moving the focus (asked for 2026-12-07; outside an edit
  Tab still moves it): Tab inserts the file's own indentation at the cursor (a tab, or the spaces to the next stop) or
  indents every selected line (empty ones stay empty), Shift+Tab takes a tab or one step of spaces from the start of
  the cursor's line or the selected lines; the lines stay selected, and each press is one undo step. The indentation
  is worked out when editing starts (`preview::edit_indent`: `text_check::indent_of` for JSON, XML, YAML and
  .properties, so YAML gets spaces; any other file its own, or a tab when nothing is indented). Ctrl+Tab stays the
  window's. Tests: `preview_lines_test`, `preview_pane_test` (keys through the window).
- **Checking and formatting JSON, XML, YAML and .properties (asked for 2026-12-07)**: `core/text_check`
  (toolkit-free; the kind by extension, `text_check::kind_for`). The check bar under the text (`preview-check`) shows
  "✓ Valid JSON" or the first problem, "Line 3, column 9: ..." (columns count characters), whose link puts the cursor
  there; the problem's line is marked (a full-width red background next to the find marks, only while every line
  shows). The check runs as the file shows and again 400 ms after typing pauses while editing, in an I/O job that
  gets a copy of the whole text (whatever the filters show); a newer check or another file drops the result. JSON: own
  strict RFC 8259 reader (no comments or trailing commas). XML: well-formedness only (one root, tags closed in order,
  quoted attributes once each, the five entities or any once a DOCTYPE may declare them, no `--` in comments, the
  declaration first); no DTD or schema. YAML: yaml-cpp (every document), plus a quoted string left open to the end,
  which yaml-cpp lets pass; nesting deeper than 100 levels is not handed to it (job threads have small stacks on
  macOS). Properties: malformed `\uXXXX` escapes and keys given twice (the later value wins).
  The format button (`preview-format`, a menu): **Formatted view** shows the file formatted without changing it (the
  check, the find bar and the filters work on it; Edit from there starts with the formatting as the change), **Format
  and save** formats and saves through the quick edit's save (the file's encoding and line ends kept; only where Edit
  is offered), and while editing **Format the text being edited** replaces the edit in one undoable step. Not while
  the line filter or the level box hides lines. Formatting uses the file's own indentation (`indent_of`: tabs, or the
  most common step of 2, 3, 4 or 8; 2 when nothing is indented) and never changes what the file means: each formatter
  reads its result back and compares (JSON's tokens; XML's nodes but whitespace-only text; YAML's documents through
  yaml-cpp, kinds, tags, scalars and key order; the properties' entries) and refuses ("Formatting would change what
  this file means") when they differ. JSON: one value per line, `{}` and `[]` kept together, strings and numbers as
  written. XML: elements that hold only elements, comments and instructions get one per line; an element with text,
  CDATA or `xml:space="preserve"` is kept byte for byte, and so are tags, attributes and comments. YAML: a line-based
  formatter (no library writes YAML back with its comments): block nesting re-indented by one step, one space after
  `-` and `key:`, trailing spaces dropped; comments, quoting, flow collections, block scalars (moved with their key)
  and plain scalars over lines kept; complex keys (`? `) and content after `---` are refused. Properties: `key =
  value`, continuation lines indented by the file's own step, comments, blank lines and order kept. Nothing recurses
  per nesting level; JSON and XML deeper than 500 levels aren't formatted (the indentation alone would be huge).
  Tests: `text_check_test` (problems with places, formatting, refusals, the repository's own files, deep nesting),
  `preview_pane_test` (the bar, live checks while editing, the three ways to format) and the BDD feature
  `spec/features/ui/preview_text_check.feature` (asked for 2026-12-07; a new, C++-only feature, so its scenarios were
  written for it: they click the format button and pick from its menu the way a user does); fuzz target
  `fuzz_text_check` (a format that works must check clean). A survey of 3,000 JSON, XML, YAML and .properties files
  on a Linux system (2026-12-07) found only real problems (JSON Lines, empty files, a bare `&`, a missing space
  between attributes) and one bug, fixed: a quote in a comment of a DOCTYPE's internal subset.
- **BDD for the 2026-12-08 additions**: `spec/features/ui/preview_documents_and_tools.feature` (7
  scenarios, steps in `tests/bdd/steps/ui_preview_tools_steps.cpp`): the level box's exact levels, rotate buttons only
  for pictures, a presentation and a workbook, an archive's tree, a certificate's details and its PEM, the Tools menu's
  Base64 (picked from the real button's menu) and Tab from the docked preview but not while editing. Writing it found a
  runner bug, fixed with a test in `gherkin_test`: a blank line inside a doc string threw (`substr` past an empty line).
  `gherkin_test` counts 389 definitions now (376 + 6 + 7).
- **Word documents**: `preview::Kind::Office` (`docx docm dotx dotm`; not the old binary `.doc`).
  `core/docx` reads `word/document.xml` through `ops::zip_entries` with a small XML pull reader: paragraphs, bold /
  italic / underline / strikethrough runs, tabs and line breaks, headings by the paragraph styles' names in
  `styles.xml` (localised ids such as "Kop1" work; "Title" and outline levels too), bullet and numbered lists from
  `numbering.xml` (nested), tables; pictures show as "[picture]", deleted text is left out, `mc:Fallback` skipped. It
  gives HTML for the rich text view (`PreviewPane::show_document`, the Markdown view and its rendered / text button,
  with a Word icon) and plain text (cells split by tabs) for the text view, find and the line filter. Read-only;
  bounded (`MAX_PART_BYTES` per part, `MAX_TEXT_BYTES` of text, then truncated).
- **Certificates (asked for 2026-12-08)**: `preview::Kind::Certificate` (chosen by the window:
  `x509::is_certificate_file`, `pem crt cer der cert ca-bundle p7b p7c`). The load job reads the file (up to 8 MB) and
  `core/x509::decode_file` takes its PEM blocks (`core/base64`, any number: a chain; UTF-16 text too), Base64 without the BEGIN and END lines, one DER certificate or
  a PKCS #7 collection of them, and decodes
  them with a small bounded DER reader of its own (no OpenSSL): common name, subject, issuer (self-signed marked),
  validity in UTC with "valid, 84 days left" / "expired 3 days ago", serial, alternative names, key algorithm and size
  (RSA modulus bits, EC curve), signature algorithm, CA and path length, key usage, extended key usage, version and the
  SHA-256 / SHA-1 fingerprints (`core/sha`). Other PEM blocks are only named (a private key is never shown). Shown with
  `show_document` (a table per certificate; the button, with a certificate icon, says "Show the certificate's
  details" and goes back to the PEM text; a DER file's text is the details); read-only. A file that holds no
  certificate (a key in a .pem) shows as text, editable as before. Tests: `x509_test` (files in `tests/data/x509`, made
  by OpenSSL, fingerprints checked against `openssl x509 -fingerprint`; every cut and flipped byte of a certificate is
  survived), `preview_pane_test`.
- **Archives (asked for 2026-12-08)**: `preview::Kind::Archive` (chosen by the window from the whole name,
  `ops::archive_listing::listable`: what Extract takes, `.zip .7z .rar .r00…`, plus `.jar` and tar: `.tar .tgz .tbz
  .tbz2 .txz .tar.gz .tar.bz2 .tar.xz`). `ops::archive_listing::list` reads only the headers (minizip-ng for ZIP,
  libarchive for 7z, RAR with its volumes, and tar with the gzip / bzip2 / xz filters, which only the listing enables),
  up to `MAX_ENTRIES`; `core/archive_tree::to_text` makes the text: a summary ("ZIP archive · 3 files, 1 folder · 1.20
  KB"), then the tree (folders first, natural order, folders only implied by names shown too, links and encrypted
  entries marked) with sizes and dates in columns. Shown in the text view (find and the line filter work), read-only;
  an unreadable archive gives the reason. Lesson: when libarchive recognises no format its format pointer is left past
  the end of its table, so `read_failure` asks about encryption only once `archive_format()` is set (this crashed
  Extract on a junk file named `.7z`; regression test in `archives_7z_rar_test`).
- **Browsing an archive (asked for 2026-12-11)**: the archive shows in `ui/archive_view` (`PreviewPane::Content::Archive`,
  `show_archive`): a `QTreeWidget` (Name, Size, Modified) built from `archive_tree::build` (the `Tree` of `Node`s:
  `path` is the folders and name joined by `/`, what extraction takes; `entry` the stored name, empty for an implied
  folder), the summary above it and the selected entry's preview below it. `PreviewPane::text()` still gives
  `archive_tree::to_text`. Selecting a file starts one cancellable job in `PreviewWindow::load_entry` (its own
  generation; a new file or a new selection drops the old read): `ops::archive_listing::read_entry` reads that one
  entry, bounded (`kMaxEntryBytes`, never past it whatever the header says); a picture is decoded there (at most 2048
  px a side), text shows up to `MAX_TEXT_BYTES`, anything else, a link, an encrypted or a too big entry says why. The
  right-click menu (`ArchiveView::make_menu`: Extract here, Extract to…) emits `extract_requested`; the window asks
  for the folder with `dialogs::ask_target` (made in a job when missing) and calls `DockHost::extract_entries` →
  `MainWindow::extract_entries` → `OperationUi::run` with a `configure` that calls
  `FileOperation::set_archive_entries`. With a choice, Extract counts and unpacks only the entries inside a chosen path
  (`Impl::is_chosen`; the free-space check too), drops the folders above the chosen item (`chosen_depth`, also for a
  RAR hard link's file) and places each top-level item of the temp folder on its own (unique names, never merging);
  ExtractToFolder keeps the folder named after the archive. Tar is listed and previewed but not extracted (the menu is
  disabled with the reason). Every row has a box to tick (a folder's stands for all in it): the bar under the tree says
  how much is ticked, and its buttons extract the ticked rows, else the selected ones (`chosen_paths`; 2026-12-22). Size and
  Modified are aligned columns as wide as their texts. Tests: `archives_7z_rar_test` ("[chosen]": placement, free space, nothing chosen in the
  archive, a damaged entry, zip-slip inside a chosen folder, hard links), `preview_pane_test`.
- **Never stuck (2026-12-22)**: the app "hung" while files inside a big solid 7z were previewed. An entry of a solid
  block needs everything before it unpacked, in one call into libarchive that no loop of ours can end, so libarchive
  reads through our own callbacks (`LaReader::Volume` in `ops/archives.cpp`, 32 KB at a time) which ask for a stop before
  each block (the preview's stop token; Extract's cancel and pause). `load_entry` reads one entry at a time (`entry_turn_`,
  at most 2 s of waiting for the stopped one) and after 0.7 s says how much was read, with Cancel and then "Preview it".
  Every preview load starts with `fs_util::require_regular_file`: opening a pipe waits for its writer forever (thumbnails
  and the ZIP readers check too). `QMediaPlayer::setSource` and its destructor wait on the UI thread while the backend
  opens a file: a player still opening is let go with `ui/media_player`'s `media::retire` and replaced, and `main()`
  leaves with `quick_exit` when such an open never ends. `ui/rendered_view` never opens what a document names. Tests:
  "[hang]" (`ui_hang_test`, `archives_7z_rar_test`, `preview_pane_test`), pipes standing in for dead mounts.
  Large files: laying out one 20 MB line took 6.5 s, so `preview::cut_long_lines` gives the text view only the start of
  very long lines (10,000 characters each, plus 100,000 for all of them together) with a note; the pane's `full_text_`
  has everything, so the check, the line filter and the formatted view work on all of it, and such a view can't be
  edited (`view_cut_`; `current_text()` never reads it back). `RenderedView` builds a document before showing it (filling
  one that shows took 8 times the parsing) and renders at most the first 256 KB of a Markdown file, once. A PDF or
  Outlook message may have any size that a third of the free memory holds (`os::available_memory`).
  Music: a seek or a song change is a request to `ModulePlayer`'s render thread, the only one that touches the source;
  `position()` and `song()` are what was asked for until it answers. The end of the app waits for these threads (at most
  2 s, `ModulePlayer::settled`): the SID engine's tables were freed under one that still rendered.
- **The hang log (2026-12-23)**: `ui/hang_log` writes to `hangs.log` in the config folder when the UI thread shows no sign
  of life for 3 s: the time, the file last previewed, the UI thread's call stack (taken in a SIGURG handler; "no answer"
  means it is stuck in the kernel) and each thread's state and processor time (Linux), then when it responds again. It
  is never sent anywhere; past 256 KB it starts again (`hangs.log.old`). Frames are `file(+0xoffset)`: `addr2line -Cfe
  <binary> 0xoffset` with the same build names them.
- **PowerPoint and Excel (asked for 2026-12-08)**: also `preview::Kind::Office` (`pptx pptm ppsx ppsm potx
  potm`, `xlsx xlsm xltx xltm`; not the old binary formats). `core/office_docs` shares the XML pull reader with
  `core/docx` (`core/office_xml`) and gives the same HTML + plain text: a presentation slide by slide in the order of
  `ppt/presentation.xml` (its `sldId`s through the relationships, `resolve_target` refuses targets outside the
  package), titles (`ph type="title"`/`ctrTitle`) as headings, other paragraphs, line breaks and tables; a workbook
  sheet by sheet (`xl/workbook.xml`), each a table with column letters and row numbers, shared strings (without
  phonetic hints), inline strings, booleans, and numbers as written (no number formats, so dates show as serials).
  Bounded: `MAX_SLIDES`, `MAX_SHEETS`, `MAX_ROWS`, `MAX_COLUMNS`, then `truncated`. The rendered/text button shows the
  type's icon; the edit button's tooltip names the type. Tests: `office_docs_test`, `preview_pane_test`.
- **Pages and Numbers (asked for 2026-12-22)**: also `preview::Kind::Office` (`pages`, `numbers`).
  `ops::zip_entries::read_all` reads the parts `iwork::wanted` names in one walk, `core/iwork` makes the HTML and plain
  text. Two formats share the names. Since 2013 the content is in `Index/*.iwa`: Snappy blocks without checksums
  (`iwork::unpack`), in them protobuf messages, each with an id and a type (tables 6000 to 6005, texts 2001, styles
  2021 to 2023); Pages gives the running text (headings by the English style names, bold / italic, lists, tables where
  they stand, "[picture]", tracked deletions left out) and then its text boxes, Numbers each sheet's tables (cell storage 5
  and the older 1 to 4; decimals, thousands, percentages and currencies as formatted, dates as 2026-12-22, a formula's stored
  result). Tables can stand in `CalculationEngine.iwa` too. Before that (iWork '09) it is `index.xml`: Pages shows the
  `QuickLook/Preview.pdf` the program saved in it (as a PDF), else its text; Numbers its tables (`sf:ct`: rows * 256 +
  columns from the last cell). Without text the file's own `preview.jpg` shows; a password-protected file says so.
  Read-only. Bounded: `MAX_*_BYTES` and `Tables::spend` (a damaged file can name one tile any number of times). Not
  shown: charts, shapes, headers, comments, and documents saved as a folder (a package), which fileEm lists as a folder.
  Tests: `iwork_test` (writes its documents field by field), `preview_pane_test` (`[iwork]`).
- **Compiled Java classes (asked for 2026-12-22)**: `preview::Kind::JavaClass` (`.class` with the class file's magic
  number, also inside an archive), shown as Java source, read-only. A decompiler of our own, so no Java is needed:
  `core/java_class` parses the file, `core/java_code` turns bytecode into statements (`core/java_ast.h`: control flow by
  dominators), `core/java_decompiler` prints them. A method it can't write as Java shows as its bytecode in a comment,
  never as wrong Java. The enum numbers of a switch come from the class files next to it (`Options::sibling`). Bounded by
  `MAX_CLASS_BYTES` and `MAX_JAVA_BYTES`. Tests: `java_decompiler_test`, with the classes of `tests/data/java`.
- **Show as… (asked for 2026-12-22)**: the pane's button at the bottom opens a menu with the ways to show the file
  (`preview::ViewAs`: automatic, plain text, raw, Java, certificate, Markdown, log, JSON, XML, YAML, properties); the
  window loads the file again with the choice, and the colours, checks and the level box go by `assumed_name`. A file
  without a preview offers "text" and "raw" buttons under the message, also inside an archive. Raw is `preview::hex_dump`
  of the first `MAX_RAW_BYTES`.
- **ASP.NET pages (asked for 2026-12-22)**: `.aspx`, `.ascx`, `.asax`, `.ashx`, `.asmx`, `.master`, `.cshtml`, `.vbhtml`,
  `.razor`, `.asp`, `.jsp` and `.vb` are text, the pages with colours. UTF-16 text, which Visual Studio may write,
  is read with and without a byte order mark. Tests: `preview_test`.
- **PDF**: `preview::Kind::Pdf`; the load job reads the whole file, whatever its size (no "Too large to
  preview."), and the pane
  hands the bytes to a `QPdfDocument` in a `QPdfView` (Qt Pdf: `aqt ... -m qtpdf`; its libraries are deployed like the
  others, it has no plugins): pages one below the other, fitted to the width, the zoom buttons and Ctrl+wheel, the page
  count and the document's facts in the information popup. Tests use `fixtures::pdf`.
- **Outlook .msg**: `preview::Kind::Mail`, shown as text: `core/cfb` reads the OLE compound file and
  `core/outlook_msg` its MAPI properties (from, to, cc, date, subject, attachments, the plain body or the HTML one as
  text); the file is read whole, whatever its size (attachments make big ones). Both are bounded for hostile files (every chain, size and loop checked against the file); tests build files with
  `fixtures::outlook_msg` and cut and flip them.
- **3MF**: `preview::Kind::Model3d`; `core/model3mf` reads the package's model parts through
  `ops::zip_entries` (start part from `_rels/.rels`, components in other parts as Bambu Studio and PrusaSlicer write
  them, build transforms, units); the information popup has objects, triangles, size in mm and the metadata. The model
  shows in an interactive 3D view on the graphics card (`ui/model_view`: Metal on macOS, OpenGL on Linux, its own `QRhi` and swap chain in a native child window, `ModelSurface` in a `createWindowContainer`, that hands
  the mouse to the view and takes no focus. Never a `QRhiWidget`: that turns its whole top-level window into one
  composited through the card, and Qt does it to a shown window by destroying and recreating it, so the main window
  vanished and came back when a model was picked with the preview docked. The child window draws only while visible and
  exposed, and its swap chain goes when its native surface does): drag
  turns it, the wheel zooms towards the cursor, right / middle drag or Shift+drag pans, a double-click (or Fit) shows it
  whole again, the zoom buttons zoom around the middle (no 100%, no Save). A row of 3D controls of its own
  (`preview-3d-tools`, only for a model, in place of the picture's rotate buttons): turn left / right and tilt by 15°
  (`orbit::tilt`), pan by a tenth of the view, and the standard views in the cube's menu (Front, Back, Left, Right, Top,
  Bottom, `orbit::look_from`; "3D" is the starting view). The camera is `core/orbit_camera` (no Qt: orbit about a target, Z up, pitch within 89°,
  perspective with near/far around the bounding sphere, OpenGL clip space corrected by `clipSpaceCorrMatrix`). The load
  job bakes the placed copies into chunks of at most `CHUNK_TRIANGLES` (`model3mf::bake`: centred, each chunk only its
  own vertices; refused past `MAX_SHOWN_TRIANGLES`); the shaders (`ui/shaders/model.vert/.frag`, compiled by
  `qt_add_shaders`: Qt Shader Tools at build time, `aqt ... -m qtshadertools`) shade flat from the screen-space
  derivatives of the view position, both sides lit, in the software picture's blue-grey. When the card can't be used
  (no `QRhi`, a frame or a buffer refused; a lost device makes a new `QRhi` first) `ModelView::gpu_failed()` holds for the session and the file loads again as the
  shaded picture, its summary ending "picture only (no 3D graphics)" (z-buffer, 2x supersampling, `MODEL_SIDE` 1600 px). A model it can't draw falls back to the package's
  own `Metadata/*.png`. Tests use `fixtures::threemf` (stored ZIP, boxes); the offscreen platform has no windows to present into, so
  the view fails there before it makes a device (Direct3D and Metal would make one, and a Metal swap chain without a
  layer crashes): the UI tests use `ModelView::set_headless_for_tests` (the view stays without drawing) for the mouse and
  buttons, and the fallback test runs that failure. The drawing itself is checked by hand on a display:
  `FILEEM_TEST_QPA=xcb build/<preset>/tests/unit/fileem_unit_tests "[.gpu]"` (`FILEEM_GPU_SHOT=<png>` keeps the frame;
  the second shows a model in the real preview window, docked and floating, and checks that neither the main window
  nor the preview window loses its native surface, that a drag on the child window turns the model and that a click
  there leaves the keys with the list).
- **STL and OBJ (asked for 2026-12-22)**: also `Kind::Model3d`: `core/mesh_files` reads them into the `model3mf::Model`
  the view above draws (STL text or binary, equal corners joined; OBJ faces of any number of corners, Y up turned to Z
  up; no colours, materials or textures). Tests: `mesh_files_test`, `preview_pane_test`.
- **Tests**: `preview_pane_test` (`[preview]`, `[video]`), the 14 scenarios of `ui/preview` (`steps/ui_preview_steps.cpp`);
  `rotate_test` (`[rotate]`, `[exif]`, `[info]`, `[rewrite]`: all eight orientations against `img::oriented`, crafted
  Exif blocks in both byte orders, hostile offsets, failed and read-only rewrites).
  `PreviewWindow::set_load_hook` stalls a load on its job thread (tests hold a decode there).
- A JPEG over 512 MB of RGBA is decoded reduced (`max_side` reaches `QtDecoder`); a PNG or TIFF that needs more than that to decode in full (`MAX_DECODE_BYTES`) is refused ("Cannot show this image"). The preview, progress and Properties windows are parentless and raised by `ui/keep_above` when the main window is activated. Wayland has no raise: there the progress window also gets a `ui/wayland_parent`, which tells the compositor its parent (`xdg_toplevel.set_parent`) and leaves Qt's transient parent unset, so modal dialogs still don't block it. Checked by hand on a Wayland session: `FILEEM_TEST_QPA=wayland build/<preset>/tests/unit/fileem_unit_tests "[.wayland]"`.

## Context menus (M9)

Right click (or Menu key / Shift+F10, at the focused row) opens the file menu of the selection, or the folder's menu
on empty space; the tree has one per item. The rules are `ui/menu_model` (no Qt; unit tests in `ui_menus_test.cpp`):
a file, a folder, one archive (zip, 7z and rar), several items, the empty space, a tree folder, Quick access, a bookmark, a drive. Shortcuts
(Quick access, bookmarks, drives) never offer cut, rename, delete or duplicate; drives not even Copy and Compress.
The search results' menu also has Open in terminal (in the result's folder, or in a folder result itself).

**Run command…**: in the file menu, the folder's empty-space menu and the tree's menus, after Open in
terminal. `dialogs::ask_command` asks for a line (an editable list of the last 15, newest first: `SearchHistory` under
the prefix `run.history.`) and has a "Run in terminal" box (session `run.terminal`). `Shell::run_command` runs it with
`/bin/sh -c <line> fileem <files…>` in the folder: the selected items (absolute paths) are the line's `"$@"`, and
` "$@"` is added at the end when the line names none of its arguments ($@, $*, $1 … $9); file names are never part of
the script, so no name is ever parsed by the shell (`shell_test` runs it with `$(…)`, quotes and backticks in names).
In the background nothing is shown (for programs with windows); in a terminal (`Shell::terminal_run_command`: each
known terminal's own way, `--`, `-e`, `-x`, tilix one string, `$TERMINAL -e`; macOS Terminal through `osascript` and
`do script`) the script cds into the folder first and ends with the exit status and a wait for Enter. With
`FILEEM_NO_LAUNCH` it is recorded as "run <dir>: <line> (<names>) [terminal]".

**Recent files**: the tree's first section, always there (a muted "Files you open appear here" row,
`TreeNode::Kind::Note`, while it is empty). It merges two lists newest first (`RecentFiles::merged`, at most 15):
the files opened from fileEm (the list's Open / Enter / double-click, search results, the section itself; the last 10
with their times, session `recent.files.<i>` / `recent.times.<i>`) and the desktop's own list
(`platform/recent_system`: freedesktop's `recently-used.xbel` in `$XDG_DATA_HOME` or `~/.local/share`, which GNOME and
KDE Plasma programs write, parsed by `recent::parse_xbel`; files that no longer exist are left out; none on macOS yet), read in a job at start, after each open and every minute. Remove and Clear never touch the desktop's
file: a removed entry is remembered as hidden (`recent.hidden.<i>`, until it is opened here again) and Clear hides the
desktop's entries up to then (`recent.cleared`). `MainWindow::recent_changed` updates both trees, `open_file` opens
and records. Picking an entry selects it in the section and previews it (`FolderTree::recent_picked` →
`MainWindow::preview_recent`, the entry read in a job; a newer pick in the list wins); the tab stays where it is. A
double-click or Enter opens it; Open containing folder shows it selected in its folder. Its menu: Open, Open containing folder, Open in terminal,
Remove from recent files, Clear recent files, Copy path, Properties; the header's menu: Clear recent files. Tests never
read the user's list: `qt_app()` and the BDD runner install an empty one (`recent_system::set_reader_for_tests`).

## CI

`.github/workflows/cpp.yml`: `ubuntu-24.04` (GCC) and `macos-15` (Clang, Apple Silicon),
Release presets, warnings as errors, `ctest` (unit + bdd), and on macOS the packages (dmg + zip; Linux isn't packaged
in CI). Qt 6.8.3 comes from
`jurplel/install-qt-action` (official binaries; vcpkg would build qtbase from source on every run).
It runs on pushes and pull requests that touch `cpp/**`, `spec/**` or the workflow.

## macOS

Built like the other systems from `cpp/` (`cmake --preset macos-clang-release`, `cmake --build --preset ...`,
`ctest --preset ...`), only on Apple Silicon. What differs from Linux:

- Folder watching: FSEvents (`platform/dir_watcher_mac.cpp`), one stream per watched folder with file events. FSEvents
  reports a whole tree, so only events about the folder or a direct child count (`fsevent_concerns`, tested on every
  OS). Streams are stopped on their dispatch queue, never on the caller's thread. FSEvents also delivers changes from
  just before a stream started: an event about an item whose ctime is older than the stream is dropped as stale.
  Only folders are watched (FSEvents would take a file). `DirWatcher::events()` lists each FSEvents event with its
  flags.
- Trash: `NSFileManager trashItemAtURL` (`ops/trash_mac.mm`, the only Objective-C++ file; ARC on). Copies are flushed
  with `F_FULLFSYNC` (fsync alone leaves them in the drive's cache); no batched syncfs, one flush per file.
- Drives: the entries of `/Volumes` (`platform/volumes_mac.cpp` over the toolkit-free `volumes::mac_volumes`): the one
  that is `/` names the system volume, network file systems are network drives, the rest removable; eject is
  `diskutil eject <volume>` (the whole disk).
- Shell: `open` (default application), `open -R` (show in Finder), `open -a Terminal <folder>`; "Finder" in menus.
- Keys: Qt's Control is the Cmd key, so every Ctrl shortcut is Cmd; Cmd+Down opens, Cmd+Up goes up, Cmd+Backspace
  deletes. Explorer's Ctrl+arrows (focus without selecting) and Ctrl+Space (mark) are on the physical Ctrl key (Qt's
  Meta) in the list and the grid. All in `ui/mac_keys`, switched on in Linux tests with `set_for_tests`; the BDD
  driver presses the physical Ctrl for such "Ctrl+" steps on macOS.
- Apple's libc++: `std::jthread` / `stop_token` need `-fexperimental-library` (top-level `CMakeLists.txt`); there is
  no floating-point `from_chars` (use `chars::from_chars`, `strtod_l` in the C locale there) and no
  `std::chrono::clock_cast` (use `file_time::to_file_clock`); floating-point `to_chars` needs macOS 13.3, the
  deployment target. The file clock counts in `__int128`, which Catch2 can't print: compare `mtime_ns`.
- Darwin aborts where Linux lets undefined behaviour pass: a mutex or condition variable destroyed while a thread
  still wakes from it gives "mutex lock failed: Invalid argument". State a left-behind thread waits on is shared
  (`shared_ptr`) with that thread. `FILEEM_BDD_TRACE=1` (on in the macOS CI job) names each scenario before it runs,
  so a crash shows which one.
- Settings live in `~/Library/Application Support/fileEm`; the Videos place is `~/Movies`.
- Icon: no application-wide icon on macOS (`themes::set_application_icon`): Qt would replace the Dock icon with one
  drawn from the PNGs at a fixed size, blurry next to the bundle's `fileem.icns` (up to 1024 px). Every window sets
  its own icon instead (`ui_theme_test` checks with the application icon removed).
- Package: `fileEm.app` (bundle id `com.fileem.FileEm`, `src/app/macos/Info.plist.in`, `cpp/packaging/icons/fileem.icns`).
  `cmake --install build/macos-clang-release --component fileem --prefix "$PWD/build/dist"` runs macdeployqt and signs
  the bundle ad hoc (Apple Silicon runs nothing unsigned; the executable's install rpath is
  `@executable_path/../Frameworks`, where macdeployqt puts Qt); `FILEEM_DIST="$PWD/build/dist" packaging/macos/make-dmg.sh`
  writes `fileem-qt-<version>-macos-arm64.dmg` and `.zip`. Not notarized: the first start needs right-click → Open
  (or `xattr -dr com.apple.quarantine fileEm.app`).
- Tests: `@linux` scenarios run on macOS too (most are POSIX, or pure functions with Linux input); the ones about Linux
  programs pin `Os::Linux` or skip outside Linux.

## rtk

Where [rtk](https://github.com/rtk-ai/rtk) is installed (`command -v rtk`) it trims the noisy
output: `rtk err cmake --build --preset <p>` (only warnings and errors; the exit code is kept) and
`rtk ctest --preset <p>` (summary plus the output of each failure). Rerun a failing test plainly
(`ctest --preset <p> -R <name> --output-on-failure`) or read it with `rtk recall <id>` (the id is in
the footer). Use rtk for git, gh and searches too. Where rtk is missing, run the plain commands. Never make the
build, the presets, CI or scripts depend on rtk. All rtk rules: `AGENTS.md` → "Shell commands: use
rtk wherever possible".

## Quitting with a stuck operation

When "Stop and quit" times out (15 s) because an operation ignores the cancel, the window closes and `main()` ends the process with `std::quick_exit` after `MainWindow::prepare_abandon()` (autosave stopped, its write finished). Limitation: the destructors don't run, so on X11/Wayland fileEm's clipboard contents are not handed to the clipboard manager; files cut or copied and not pasted yet vanish from the clipboard. A half-written copy is only a hidden `.fileem-*.part` file next to the untouched original.

## Open items

- **Release checklist** (the `@manual` scenarios plus a smoke test of the packages), on a real Linux desktop and a
  real Mac, not run yet:
  1. `ui/drag_drop_and_selection_box` "Drag and drop with other applications" (Nautilus/Dolphin, Finder).
  2. `ui/bookmarks_and_eject` "Ejecting a real USB stick" (two partitions on Linux; macOS).
  3. `operations/delete_and_trash` "Trash goes to the desktop's Trash" (freedesktop Trash; the macOS Trash with
     "Put Back").
  4. `ui/themes_session_properties` "Each theme looks right": the snapshots were looked at on Linux (offscreen); on a
     real Linux desktop and on macOS not yet.
  5. The clipboard against Nautilus/Dolphin and Finder.
  6. Install the .deb and the per-user install on a real Linux desktop (launcher entry, dock icon on Wayland and X11);
     on macOS, the dmg from a GitHub release (first start through right-click → Open, Dock icon, sharp text on a
     Retina screen, folder changes made in Finder show within a second, a USB stick appears under `/Volumes`).
- **Not done**: the AppImage (it needs linuxdeploy, which isn't on the dev machine or in CI; the .deb and the per-user
  install cover Linux); a Developer ID signature and notarization for macOS (needs an Apple account); Intel Macs;
  Finder's own clipboard and drag formats beyond `text/uri-list`.
