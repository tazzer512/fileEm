# AGENTS.md

Guidance for coding agents working on fileEm, a file explorer for Linux and macOS (Apple Silicon) in C++20 and Qt 6
Widgets (`cpp/`): an Explorer-style tree + detail list and an optional Commander-style second side. User-facing
features and shortcuts are in `README.md`; build, run, test and the code's layout in `CPP.md`.

## Branches: all work on `main`

All work is done on `main`. Windows was dropped on 2026-12-04: no Windows sources, presets, packaging or CI job; don't
add `_WIN32` code back.

- New features get Catch2 tests (`cpp/tests/unit`, e.g. `preview_pane_test.cpp`) and are documented in `CPP.md`.
- `spec/features` are the Gherkin scenarios of fileEm's behaviour (see `spec/README.md`); the BDD runner runs them on
  every `ctest`. **Never edit them to make the app pass**, and don't change them for a new feature. When a scenario is
  genuinely wrong, fix it and say why in the commit. `@windows` scenarios are always skipped.
- One version number: `cpp/VERSION` (CMake, the .deb and the tests read it). A release doesn't bump it unless asked.

## Shell commands: use rtk wherever possible

[rtk](https://github.com/rtk-ai/rtk) is a CLI proxy that trims command output before it reaches the
agent's context (fewer tokens, same information). **Use it for every command it has a filter for**
(builds, tests, git, GitHub and searches); fall back to the plain command only where rtk isn't installed:

- Check once per session: `command -v rtk`. If it's missing, run every command below without the
  `rtk` prefix. Never install it or change hooks yourself; never make the build, CMake presets,
  CI or scripts depend on it (documented commands in `CPP.md` and CI stay plain).
- A Claude Code `PreToolUse` hook (`rtk hook claude`) may already rewrite Bash commands to rtk; then
  plain commands are filtered automatically. Writing the `rtk` prefix yourself is still right (it
  works without the hook and in other agents). `rtk gain` shows what it saved.
- What to run through rtk:
  - **Build and test**: `rtk err cmake --build --preset <p>` and `rtk ctest --preset <p>` (summary plus each
    failure's output); details in `CPP.md` → "rtk".
  - **git / GitHub**: `rtk git status|diff|log|show`, `rtk gh pr|run|issue ...`.
  - **Searching and reading**: `rtk grep` / `rtk rg` / `rtk find` for searches with many hits,
    `rtk ls` / `rtk tree`, `rtk log <file>` (deduplicated logs), `rtk wc`, `rtk diff a b`.
  - Short, quiet commands (`mkdir`, `mv`, `command -v`) gain nothing; plain is fine.
- If filtered output hides something you need (a full stack trace, a complete diff before
  committing, a failing test's full log), read it with `rtk recall <id>` (the id is in the
  output's footer) or rerun it unfiltered with `rtk bypass <cmd>`.
- Test results are still reported faithfully: the rules under "Tests are mandatory" apply unchanged.
- `rtk ctest` can misread a test whose name holds "..." or parentheses as failed: when its summary and ctest's own
  disagree, ctest's line ("100% tests passed, 0 tests failed out of N", `rtk bypass ctest ...`) is the result.

## Building without freezing the machine

A full build recompiles many Qt-heavy files, each taking about 1 GB of memory: on the user's machine build and test
with at most 2 jobs at low priority (`nice -n 19 ionice -c3 cmake --build --preset <p> -j2`, `ctest ... -j2`), and
build one preset at a time. A change to a widely included header (`main_window.h`) rebuilds most of the UI.

## Keep source files small

One file, one subject. **A source or test file (`.cpp`, `.h`, `.mm`) has at most 1000 lines**: the test
`source files stay small` (`cpp/tests/file_sizes.cmake`) fails above that. Aim for 500, and split before you add:

- A new kind of preview, dialog, command group or format gets **files of its own**, never another block in a big one.
  Reading and decoding goes into `core`, `img` or `ui/preview_load*`; the widget only shows the result.
- A class that grows is split by subject: a helper class of its own if it can stand alone, else a second source file for
  the same class (`preview_pane_text.cpp`, `main_window_files.cpp`). Shared helpers go into a small header
  (`main_window_helpers.h`), never copied.
- Tests are split the same way (`preview_audio_test.cpp`), with the shared fixture in a header.
- Files that were already bigger are listed in `file_sizes.cmake` with their size. They **may not grow**: when you
  change one, move something out and lower its number (or remove the line). Never raise a number or add a file to the
  list to get the test green.

## Tests are mandatory

The test suite is how this project stays working through changes, refactorings and new features.
Treat it as part of every change, not an afterthought:

- **Run `ctest --preset linux-gcc-debug` before and after every change** (unit tests and the BDD scenarios) and
  report the result. A change is not done while any test fails; never delete, skip or weaken a test to get green. If
  a test is genuinely wrong, fix the test and say why. Build with clang too (`linux-clang-debug`: it warns about
  more); warnings are errors.
- **Every new feature or behaviour gets tests** in the same change: unit tests for toolkit-free logic (`core`, `ops`,
  `platform`, `img`), and a UI test (`tests/unit/ui_*_test.cpp`, on Qt's offscreen platform) for anything reachable
  from the UI (shortcut, menu, dialog, drag & drop).
- **Every bug fix gets a regression test** that fails without the fix (see the lesson below).
- **Keep tests in sync when refactoring**: update tests that reference renamed or moved code, and
  keep covering the same behaviour.
- **File operations (`FileOperation`, the Trash, rename, new folder, archives) need integrity tests** for the failure
  paths too: originals intact after failure or cancel, no `.fileem-*.part` leftovers, links not followed, and data
  never deleted before it's safely copied.
- Tests use temp folders only (`TempDir`, the BDD `World`). Never touch real user folders or the real Trash (only test
  the Trash with paths that don't exist or a fake backend), and never pass a real file system root to a delete or
  move (`set_root_check` names a harmless folder as the root).
- Tests never start real programs: `FILEEM_NO_LAUNCH=1` (or `Shell::set_no_launch(true)`) makes `Shell` (open,
  terminal, reveal, run command) only record requests in `Shell::launched()`; assert on that, or use a recording
  `Launcher`.

## Lessons (apply to all work)

Details in `CPP.md`.

- Secondary windows (progress, Properties, preview, search, Manage bookmarks) are parentless
  top-level windows with `WA_QuitOnClose` off, closed by `MainWindow` when its close is accepted:
  a window parented to the main window is blocked by every window-modal dialog on it, and a
  parentless one left with `WA_QuitOnClose` keeps `exec()` from returning. A native transient parent
  (`setTransientParent`) blocks them just the same (tested), so keep them above the owner with
  `ui/keep_above` (`new KeepAbove(owner, window)`: raised, not activated, on the owner's activation). Raising does
  nothing on Wayland: a window that must stay above there too (progress) also gets a `WaylandParent(owner, window)`.
- Quitting never waits forever on an operation thread: after the cancel timeout `main()` stops
  the autosave and leaves with `quick_exit`; `.part` files keep originals safe.
- BDD steps not implemented yet are stubs (`needs_milestone(w, N, what)`) that skip only scenarios tagged below `N`
  (`World::scenario_milestone()`); never let a stub make a scenario look done.
- `QTest::mouseMove(QWindow*, ...)` carries no pressed button: to drag (a tab, later rows) send
  `QMouseEvent`s with `buttons` set. Session numbers written as doubles ("1100.0") need
  `get_double`; a restored tab saves the folder it was asked to open until it has listed.
- A `Jobs` work function never reads `this` or its members on the job thread: copy what it needs
  (and an `alive` token) on the UI thread first; only the UI callback, dropped on cancel, may use
  `this`. Closing a tab cancels its jobs without waiting (a hung mount must not freeze the UI); test
  such races with a hook that stalls the job *before* its first file-system call, under ASan.
- The offscreen platform has no drag loop: tests of a drag install `ui::drag::set_executor` (the driver's
  `Driver::drag`), which delivers enter, move and drop events inside the drag; a drop never asks its question
  before the drag's `DragGesture::finish()` (see `CPP.md` → "Drag & drop and the selection box").
- No `std::filesystem` call on the UI thread, not even in an input handler (drag start, drag-over,
  menus): the throwing overloads terminate the app from an event handler (a symlink loop) and any
  stat hangs on a dead mount. Take facts like "is a folder" from the `FileEntry` already listed.
- Never stuck: a reader of a file the user picked first checks that it is a regular file, in the job
  (`fs_util::require_regular_file`; a pipe blocks `open()` forever); a stop must also reach into long library calls (libarchive
  asks in its read callback). Never call `setSource` on, or delete, a `QMediaPlayer` that is still opening
  (`ui/media_player`: `media::retire`), and never take a `QAudioBufferOutput` off its player (Qt crashes later).
  `QTextDocument` opens files named in a document when `loadResource` answers null, and its picture handler does so by
  itself: show documents only in `ui/rendered_view`. Tests use a pipe as the dead mount ("[hang]").
  Bound what the UI thread lays out too (`preview::cut_long_lines`, `RenderedView::MAX_RENDERED`), and give a thread that
  works slowly requests instead of locking what it holds (`ui/module_player`). PDFs have no fixed size limit on purpose
  (only free memory counts). After a hang read `hangs.log` in the config folder first (`ui/hang_log`).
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
  Saving a turned picture never re-encodes a JPEG (EXIF orientation, `img/rotate`) and replaces the file only
  through `ops::rewrite_file` (temp sibling, flush, rename), in an I/O job. Videos play through `ui/video_view`
  (`QMediaPlayer` into a `QVideoSink`, frames drawn on the picture canvas, never `QVideoWidget`); a paused frame is saved with `ops::write_new_file` (never
  replaces a file); tests use
  `fixtures::mjpeg_avi`, never video files. Qt Multimedia (FFmpeg plugin) and Qt Pdf (PDF previews: `QPdfView` over a `QPdfDocument` read from bytes the load job read, never from a path on the UI thread) are required: `aqt ... -m qtmultimedia qtpdf qtshadertools qtimageformats`.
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
- C++ icons: Material Design Icons by name through `ui/mdi` (`mdi::icon("mdi2f-folder", "<colour class>")`, drawn at
  paint time in the theme's colour, never a stored pixmap); the glyphs are a subset font, drawn through a `QRawFont`
  and never added to Qt's font database (a fallback picked it for text on an offscreen platform), so a new name goes into
  `src/ui/icons/mdi-names.txt` and `cpp/tools/make-icon-font.py` regenerates the font and table (`CPP.md` → "Icons").
- C++ packaging: the app is packaged from the install component `fileem` (`cmake --install … --component fileem`),
  never the whole install (fetched projects add their headers). A Qt plugin the Linux app needs is added to the list in
  `src/app/CMakeLists.txt` (the generic deploy tool copies no plugins). Packaging tests use stand-in folders and
  `XDG_DATA_HOME` in a temp folder, never the real `~/.local`.
- C++ releases (GitHub, public repo): macOS only. CI packages only macOS and uploads it as the run artifact
  `fileem-qt-macOS` (Linux is built and tested there, packaged locally); a release is made by hand from a green
  `C++` run of the commit, only when the user asks:
  `gh run download <run> -n fileem-qt-macOS -D <scratch dir>`, then `gh release create cpp-v<version>-<yyyymmdd>
  --target <sha> --prerelease` with the dmg and zip. The macOS app is signed ad hoc, not notarized: the notes say how
  to open it the first time (right-click → Open, or `xattr -dr com.apple.quarantine fileEm.app`). Same version
  everywhere (`cpp/VERSION`); a release doesn't bump it unless asked.
- C++ archives: ZIP is minizip-ng, 7z and RAR are libarchive (`cmake/Libarchive.cmake`, with
  xz's liblzma, zlib and bzip2; the find modules' results are given up front because the fetched libraries aren't built
  at configure time; zlib and bzip2 are our own targets `fileem_zlib` / `fileem_bzip2` built from their sources, since
  zlib's CMake would clash with zlib-ng's `zlib` target). Keep every other optional library of libarchive off (a system zlib or OpenSSL would become a runtime dependency of the
  package). Both readers go through `Impl::prepare_entry` / `write_entry` (name checks, duplicates, the declared
  size); a new format does too. RAR can't be written by any open tool: RAR tests use libarchive's test files in
  `tests/data/rar`, 7z tests write their archives with libarchive's 7z writer.
  The preview lists archives without unpacking (`ops::archive_listing`, headers only; tar with gzip / bzip2 / xz is
  enabled for the listing alone, Extract doesn't take tar). When libarchive recognises no format its format pointer
  is left past the end of its table: ask `archive_read_has_encrypted_entries` only once `archive_format()` is set.
- C++ text checks: `core/text_check` checks and formats JSON, XML, YAML (yaml-cpp, fetched and static) and
  .properties. Every formatter reads its result back and refuses when the meaning changed; nothing recurses per
  nesting level (macOS job threads have 512 KB stacks), YAML deeper than `kMaxYamlDepth` never reaches yaml-cpp. The
  pane runs checks and formats in jobs on copies of the text; formatting saves only through the quick edit's save.
- C++ documents and certificates in the preview: Word, PowerPoint, Excel, Pages and Numbers (`core/docx`,
  `core/office_docs`, `core/iwork`) share one small XML pull reader (`core/office_xml`) and give HTML + plain text for
  `PreviewPane::show_document`; certificates (`core/x509`, with `core/base64` and `core/sha`) are decoded by a bounded
  DER reader of our own, never OpenSSL (it would become a runtime dependency). Readers of hostile files stay bounded,
  never recurse per input level and get a fuzz target (`tests/fuzz/fuzz_documents`, `fuzz_preview_files`), and bound the
  work, not only the sizes: a file can name one part of itself thousands of times (`core/iwork`'s `Tables::spend`).
  iWork and mesh tests write their files themselves; sample documents aren't committed. Test certificates are made by
  OpenSSL into `tests/data/x509` (keys thrown away, never committed).
- C++ compiled classes: `core/java_decompiler` is our own (no Java at run time). A method it can't write surely
  shows as its bytecode in a comment: refuse (`unsupported`), never guess, since wrong Java looks right. Its test classes
  are compiled into `tests/data/java` with their sources; tests never need a JDK.
- C++ "Show as…": a new way to show a file is a `preview::ViewAs`, and the window loads the file again with it; colours,
  checks and the level box go by `assumed_name`, never by the real name. A kind of file with no preview goes to the
  message with the "text" and "raw" buttons, never to an empty pane.
- C++ archive ticks: Extract takes the ticked rows, else the selected ones; a folder ticked whole is one path, so a
  folder and its files are never both extracted.
- C++ music visuals: a new one is a `Visual` with three colour schemes (`ui/visuals`, or a class of its own like
  `ui/demo_scene`), it moves only by the music's step, never by a timer of its own. SID tunes: `img/sid_chip.cpp` is
  compiled with libsidplayfp (its inner headers), so a new libsidplayfp version means checking it against `residfp-emu`.
- C++ pictures from inside another file (an archive, a document, a data address): `img::picture_of`, never
  `QImage::fromData` or `loadFromData`: Qt goes by the content, and an SVG among them opens the files it names
  (`core/svg_safe`).
- C++ operation icons: `operation_icon(kind)` is the one place; a new kind of operation gets its icon there (a test goes
  through every kind).
- C++ Tools menu: the toolbar's `tools` button holds helpers in windows of their own (`ui/base64_window`),
  made like the other secondary windows (parentless, `WA_QuitOnClose` off, `KeepAbove`, closed with the main window).
- Tab: `MainWindow::handle_key` sends Tab / Shift+Tab to `cycle_focus` from anywhere in the main window
  except a widget being typed into (`editable_text`: an editable line or text edit, so the preview's edit keeps Tab for
  indenting and a rename or the address bar keep theirs).
- BDD doc strings may hold blank lines and tabs (the runner keeps them); a `{string}` can't hold quotes, use a doc string.
- C++ paths: names go through `fs_util::from_utf8` / `to_utf8` (kept from the Windows build, which is gone: they keep
  Linux's raw-byte names exact and are the one place to change if another system comes back).
- C++ on macOS (Apple Silicon): `#ifndef __APPLE__` is "Linux"; Linux-only calls (statx, renameat2,
  copy_file_range, pipe2, inotify, /proc, sysfs) go under `__linux__` with a macOS branch, and `os::is_mac()` /
  `platform::Os::Mac` pick macOS behaviour. The watcher is FSEvents (`dir_watcher_mac.cpp`),
  the Trash `ops/trash_mac.mm`; `install(TARGETS ...)` needs `COMPONENT` after each kind (RUNTIME and BUNDLE). Parse
  doubles with `chars::from_chars` and make file times with `file_time::to_file_clock` (Apple's libc++ lacks both std
  ones). Never destroy a mutex/condvar a thread may still wake from (Darwin aborts): share it. Mac keys go through
  `ui/mac_keys`. macOS is verified in CI only (`CPP.md` → "macOS").
- C++ tree sections: Recent files is always the tree's first row (above Quick access), so count tree rows
  from `quick_header()->row()`, never from 0. It merges fileEm's own opens with the desktop's `recently-used.xbel`
  (`platform/recent_system`, read in a job); tests never read the user's list (`qt_app()` and the BDD runner install
  an empty reader). Picking a recent file only previews it (`MainWindow::preview_recent`); it never moves the tab.
- C++ 3D preview: `ui/model_view` draws through QRhi with shaders baked by Qt Shader Tools (`qtshadertools`
  in `aqt` and CI); the offscreen platform has no QRhi, so tests use `ModelView::set_headless_for_tests` and the real
  GPU check is the hidden `[.gpu]` tests (`FILEEM_TEST_QPA=wayland` or `xcb`, run by hand on a display). Never
  use a `QRhiWidget` (or another texture widget): Qt recreates the whole shown window to composite it through the card
  (the app vanishes and comes back). The view draws in its own native child window (`ModelSurface`, own QRhi and swap
  chain); the `[.gpu]` test checks no top-level loses its native surface.
- Regression tests must fail without the fix: check by reverting it once (a test that only
  passes by timing, like a row already gone, doesn't count). Revert the line that was the fix (a
  guess at it can leave the test green), then compare the restored source with a copy made before. Click through the window system
  (`QTest::mouseClick(QWindow*, ...)`) when modality matters; widget clicks bypass it.

## File operation integrity (do not regress)

`ops::FileOperation` guarantees these; each one has a test in `cpp/tests/unit/file_operation_test.cpp` or the `spec/features/operations` scenarios:

- Files are copied to a hidden temp sibling (`.fileem-<random>.part`), **size-verified**, then
  renamed into place (atomic replace on overwrite). An existing target is only replaced by a
  complete copy; failure or cancel leaves the original intact and removes the temp file.
- Cross-file-system moves make the copy **durable** before deleting the source. On Linux this is
  batched: finished copies queue their sources, and every 1000 files / 1 GB /
  15 s one `sync -f <target>` (syncfs) flushes the destination, then that batch's sources are
  deleted, folders after their contents (37× faster than an fsync per file for many small files).
  If the sync fails, each copy is fsynced on its own; a copy that can't be flushed keeps its
  source. Completed moves are flushed and their sources removed also when the operation is
  cancelled or fails. Elsewhere (no `sync`): fsync per file. A source is
  deleted only after its copy succeeded; skipped or failed children keep their source folder.
  Tests force copy-style moves with `force_copy_moves()` and stand in for syncfs with `set_syncer`.
- Same-file-system moves are renames (no data copied). A failed rename falls back to copying only
  for errors where that makes sense, and never silently overwrites.
- Symlinks are copied/deleted as links, never followed. Special files (FIFOs, devices) are
  skipped with an error instead of blocking.
- "Replace" moves the displaced item aside first and restores it if the replacement fails.
- Moving an item onto itself (through a link, bind mount or hard link) is refused; copying onto
  itself creates "name - Copy". Folders can't be copied or moved into themselves. Drive/file
  system roots are refused for move, delete and trash.
- COMPRESS writes the archive to a temp file and renames it into place; links and
  special files are left out (reported). EXTRACT unpacks into a temp folder, then renames it into
  place (never merging into an existing folder; a single top-level item is not nested). Entries
  that would land outside the target (zip-slip: `..`, absolute paths) or have names that aren't valid
  paths are skipped and reported. An entry is never written past its declared size (zip bomb: the
  free-space check trusts those sizes); one failing archive doesn't stop the others.
- Copying or moving a folder into itself is also refused when the target reaches it through a link
  (real-path check), otherwise the copy recurses into its own output. The source's real path
  resolves its parent folders' links too: on macOS every temp path goes through the `/var` → `/private/var` link.
- Free space is checked before a copy or extract starts. Per-item failures are collected in `errors()` and
  processing continues.

## Diagnosing "stuck" operations

When a copy or move seems to hang, check the device before the app: look at the operation thread's state (`gdb -p
<pid>` → `thread apply all bt`), its kernel wait channel (`/proc/<pid>/task/<tid>/wchan`), `/proc/diskstats` progress,
and `journalctl -k`. A failing USB drive or UAS adapter (`uas_eh_abort_handler` / device resets in the kernel log)
blocks the thread inside a kernel read; Pause and Cancel only take effect once that read returns. This happened once
with an ASMedia `174c:55aa` adapter (fix: the `usb-storage quirks=174c:55aa:u` option to disable UAS).
