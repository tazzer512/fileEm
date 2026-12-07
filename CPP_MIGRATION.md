# Migration plan: Java/JavaFX → C++/Qt

The plan for porting fileEm to C++, written for AI agents that implemented it one milestone at a time. **The port is
finished and this file is now its history**: the milestone sections below keep the decisions and lessons as they were
made, so they still talk about the Java app in `src/` and the Rust port in `crates/` (both now on their own frozen
branches, `java` and `rust`), about Windows (dropped on 2026-12-04: no sources, presets, packaging or CI job) and about
`mvn test`. For the app as it is, read `CPP.md`; for the rules, `AGENTS.md`.

**Goal** (as planned): a C++ fileEm with the Java app's features and behaviour, one native app per platform, for
Windows 11 (x64) and Linux (X11 and Wayland). **Now**: Linux (X11 and Wayland) and macOS on Apple Silicon (added after
M16).

**Acceptance**: the BDD specification in `spec/features` (376 scenarios, every Java test traced;
see `spec/README.md`). It was written before any C++ code. A milestone was done when its
scenarios passed in CI, plus its unit tests.

**Status (2026-12-07)**: M0–M16 done, plus the icons and macOS. Linux (GCC and Clang) is built and tested locally and
in CI; macOS is built, tested and packaged (dmg + zip, signed ad hoc) in CI only, and GitHub releases are macOS only.
Still open: M16's release checklist (the `@manual` scenarios and the packages, by hand on a real Linux desktop and a
real Mac, see M16), so the app is not signed off for daily use until that has been run. M4's manual clipboard check
is part of it. `FILEEM_BDD_MILESTONE` (CMake cache, see `CPP.md`) is the last finished milestone.

| Milestone | Scope | Scenarios (highest `@M` tag) | Status |
| --- | --- | --- | --- |
| M0 | Build, CI, test runners, test driver skeleton | 1 | done |
| M1 | Core utilities, file entries, ETA | 41 | done |
| M2 | Background jobs, session, bookmarks, search history | 23 | done |
| M3 | File operation engine (copy/move/delete/trash/archives) | 51 | done |
| M4 | Platform services: shell, volumes, eject, watcher, clipboard | 29 | done (manual clipboard check open: M16 checklist) |
| M5 | Image readers, preview text, file search | 44 | done |
| M6 | Main window: tree, Details list, navigation, address, filter | 40 | done |
| M7 | Dialogs, clipboard, progress window, properties | 26 | done |
| M8 | Tabs, second side, F-key bar, session restore | 17 | done |
| M9 | Context menus and their commands | 13 | done |
| M10 | Drag & drop, selection box | 11 | done (1 @manual scenario: drags with other programs) |
| M11 | View modes, item sizes, thumbnails | 25 | done |
| M12 | Preview pane | 14 | done |
| M13 | Search window | 8 | done |
| M14 | Bookmarks UI, drives in the tree, eject flow | 14 | done (1 @manual scenario: a real USB stick) |
| M15 | Themes, icons, About | 14 | done (1 @manual scenario: each look checked by eye) |
| M16 | Packaging, release checklist, cutover | 5 | done in code; the manual checklist is open (Linux and macOS) |

`spec/check_coverage.py` on the `java` branch printed these counts (it needs the Java tests).

---

## How to work a milestone (for the agent)

Every milestone is sized for one focused session (M3 and M6 may take two). Work it like this:

1. **Read** this milestone's section, then the Java sources and Java tests it lists (they are the
   detailed specification: edge cases live in the code), then its feature files. Skim the Rust
   equivalent named in the section when one exists: it shows a second, non-JVM way to do it and
   the bugs found on the way (`MIGRATION.md` → lessons).
2. **Red first**: write the step definitions for the milestone's scenarios
   (`ctest -L bdd -R <feature>` shows them failing or pending), and port the listed Java unit
   tests to Catch2 (`cpp/tests/unit`). Don't weaken a scenario to make it pass; if a scenario
   is wrong about the Java app, fix the scenario, say why in the commit, and rerun
   `spec/check_coverage.py`.
3. **Implement** in the layer the section names. Logic goes into the toolkit-free libraries
   (`core`, `ops`, `img`) with unit tests; widgets only lay out, draw and forward input.
4. **Verify**: `cmake --build --preset <p> && ctest --preset <p>` (unit + BDD) warning free, on
   Linux locally; Windows through CI (the `cpp.yml` workflow). `mvn test` must stay green
   (nothing in `src/` changes, but run it before committing anyway, per `AGENTS.md`).
   Use rtk where it trims output, plain commands where it isn't installed or doesn't fit
   (check once with `command -v rtk`; never install it or make CMake, CI or scripts need it):
   - build: `rtk err cmake --build --preset <p>` (only warnings and errors; a clean build prints
     nothing; the exit code is kept);
   - tests: `rtk ctest --preset <p>` (pass/fail summary plus each failure's output; exit code
     kept). Rerun a failing test plainly (`ctest --preset <p> -R <name> --output-on-failure`)
     to read it in full, or `rtk recall <id>` from the footer;
   - `rtk git status|diff|log`, `rtk gh run|pr ...` (CI), `rtk grep` / `rtk find` for searches
     with many hits; `rtk bypass <cmd>` when a filter hides something you need;
   - `mvn test` is not run through rtk: `mvn test 2>&1 | grep -E "Tests run:|FAIL|ERROR\]|BUILD" | tail -15`.
5. **Visual check** for UI milestones: `fileem --snapshot <out.png>` renders the main window
   offscreen (light and dark) — look at it.
6. **Update this file**: tick the milestone, note decisions and lessons, adjust later milestones
   if something moved. Commit with the milestone in the subject (`C++ M3: ...`).

Agent rules that come from `AGENTS.md` and apply unchanged: tests never touch real user folders,
the real Trash, real drives or real programs; file operations keep every integrity rule; no file
system calls on the UI thread; untrusted input never decides an allocation; say plainly what the
C++ app still lacks (the open milestones) — "milestone done" never means "feature-complete".

A good prompt to start a milestone: *"Read CPP_MIGRATION.md and do milestone M<n>, following
'How to work a milestone'. Stop when its scenarios and unit tests pass, CI is green and this
file is updated."*

---

## Decisions

| Topic | Decision | Why |
| --- | --- | --- |
| Language | **C++20** (no modules). GCC ≥ 13, Clang ≥ 17, MSVC 17.10+ | `std::filesystem`, `std::jthread`/`stop_token`, `std::format`, concepts; C++23 support in MSVC is still partial. |
| UI toolkit | **Qt 6 Widgets**, the current LTS (6.8 or newer) | Native look and DPI on both targets, real tree/table/item views, native **drag & drop with other applications** (what Slint lacks), Wayland and X11 clipboard, `QImageReader`, style sheets for themes, headless `offscreen` platform for tests. LGPLv3, compatible with the project's GPLv3. Qt Quick was rejected: the app is dense desktop widgets, and Widgets is easier to drive from tests. |
| Paths | `std::filesystem::path` everywhere in `core`/`ops`/`img`; `QString` only for display | Linux names are bytes: a `QString` round trip loses non-UTF-8 names. File operations join raw names (`path::filename()`), never display names (same rule as Java/Rust). |
| Libraries | `fileem_core`, `fileem_ops`, `fileem_img` use the standard library plus the third-party libraries below, **no Qt**. `fileem_platform` may use QtCore. `fileem_ui` is the only one using QtWidgets. | Logic stays unit-testable and fast to build; the UI is replaceable. |
| Build | **CMake ≥ 3.28 + `CMakePresets.json` + vcpkg manifest** (`cpp/vcpkg.json`). Linux presets may use an installed Qt instead (`-DFILEEM_SYSTEM_QT=ON`, `CMAKE_PREFIX_PATH`; the dev machine has the official prebuilt Qt 6.8.3 in `~/Qt/6.8.3/gcc_64`, installed with aqtinstall, no sudo). Catch2 and the Gherkin runner may come from `FetchContent` (pinned tags) when vcpkg isn't used. | One build description for both OSes; vcpkg pins versions for reproducible CI. |
| Third-party | `minizip-ng` (ZIP read/write, CP437/UTF-8 names, zip64), `OpenJPEG` 2.5 (JPEG 2000, resolution reduction), `zlib-ng`; Qt's own JPEG/PNG/GIF/BMP plugins (`libjpeg-turbo`). Tests: `Catch2` v3 (FetchContent, v3.7.1) and an **in-repo Gherkin runner** (`cpp/tests/bdd/runner`). | Each one replaces a JDK or Java library the app uses. PSD, camera raw and Netpbm readers are ported from Java (they are small and tested). M0 decided against `cwt-cucumber`: it can't report undefined steps as pending without failing, nor gate by the highest `@M` tag or skip by OS tag; the features use a small Gherkin subset the in-repo parser covers (outlines, tables, doc strings, Background, tag inheritance). |
| Threads | `Jobs::io(work, onSuccess, onError)`: one `std::jthread` per I/O job (detached into a registry), a `std::stop_token` for cancel, results posted to the UI thread with `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`; cancelled jobs never call back. Each file operation gets its own `std::jthread`. | Java's virtual threads guarantee a hung network mount never delays another job; a fixed pool can't. Threads are cheap at this rate (the Rust port does the same). Generation counters drop stale results, as in Java. |
| Settings | Same `session.properties` file, keys and formats as Java (`$XDG_CONFIG_HOME/fileem`, `%APPDATA%\fileEm`); unknown keys are kept | Switching between the Java, Rust and C++ apps keeps settings. |
| Icons | Material Design Icons (Pictogrammers; the set `ikonli-materialdesign2` wraps), embedded as the webfont + a generated name → code point header, so `"mdi2f-folder"` style names port 1:1 | Same icons as Java; a missing name fails at build time (generated header), not at runtime. |
| Themes | A token table per family and mode (`theme.cpp`, like Rust's `theme.rs`), a `QPalette` from it, plus one QSS template per family filled with the tokens | Every colour is defined once per mode; a contrast test checks text colours. |
| CI Qt | `jurplel/install-qt-action` (Qt 6.8.3) in `cpp.yml`, not vcpkg; locally `~/Qt/6.8.*` is preferred over newer installs (`QT_ROOT`, `QT_ROOT_DIR`, `CMAKE_PREFIX_PATH` override) | Building qtbase with vcpkg takes too long without a binary cache; the same Qt version locally and in CI. `vcpkg.json` stays for later; its `builtin-baseline` is still a placeholder. |
| BDD gate | ctest `bdd` (blocking) runs scenarios whose highest `@M` ≤ `FILEEM_BDD_MILESTONE`; there an undefined step fails. `bdd-pending` runs the rest as a report and never fails on results. 376 scenario definitions are 454 runs after outline expansion. | Finished milestones can't regress; progress on open ones stays visible. |
| Version | Read from `pom.xml`'s `app.version` by CMake into `version.h` | One version number for Java, Rust and C++ (`AppInfoTest` rule). |
| App id | `com.fileem.FileEm` (`QGuiApplication::setDesktopFileName`, `.desktop` `StartupWMClass`, Windows AppUserModelID) | Dock/taskbar icon grouping, as in the Rust app. |

---

## Architecture and layout

```
cpp/
  CMakeLists.txt, CMakePresets.json, vcpkg.json
  src/
    core/       natural_order, formats, fs_util (unique names, validation, matcher, inside, hidden),
                file_types, file_entry (+ lazy owner), listing, eta, jobs (thread-per-job + cancel),
                session (.properties reader/writer, atomic + change-only + ordered background saves),
                autosave, bookmarks, search_history, file_search, preview_text, preview_zoom, app_info
    ops/        file_operation (copy, move, delete, trash, compress, extract; pause/cancel; conflicts),
                names (rename, new folder/file), clipboard_model, durable (syncfs / FlushFileBuffers)
    img/        decode(path, max_side) facade, common (via an injected QImageReader adapter), psd,
                raw (TIFF/CR3/RAF/RW2), netpbm, jpeg2000 (OpenJPEG), shrink, exif orientation, limits
    platform/   shell (open, terminal, reveal; launch recorder), trash, volumes (+ eject), watcher
                (inotify | ReadDirectoryChangesW), clipboard formats, config dir, signals (Linux)
                linux/ and windows/ subfolders; the interface headers are platform-neutral
    ui/         main_window (commands, key filter), explorer_side, folder_tree (+ model),
                file_tab, file_table (+ model, columns), file_grid (view modes), marquee,
                address_bar, view_mode, thumbnails, preview_pane/window, search_window,
                progress_window, operation_ui, properties_dialog, bookmarks_dialog, dialogs,
                dnd, theme, icons, about
    app/main.cpp
  tests/
    unit/       Catch2: one file per Java unit test class (FormatsTest → formats_test.cpp …)
    bdd/        steps/*.cpp (one per feature area), driver/ (the test hooks), world.cpp, runner
    fixtures/   image fixture builders (port of RawFixtures, PSD/Netpbm builders, png_claiming)
    data/       copied from src/test/resources (OpenJPEG files)
  packaging/    linux/ (install.sh, .desktop, AppImage/deb via CPack), windows/ (icon .rc, manifest, WiX)
.github/workflows/cpp.yml
```

Dependency direction: `ui → platform, img, ops, core`; `ops → platform interfaces, core`;
`img → core`; nothing depends on `ui`. Platform services are interfaces with a real and a fake
implementation (the fakes live in `tests/` but are linked by the driver).

### Java → C++ map

| Java | C++ | Notes |
| --- | --- | --- |
| `util.NaturalOrder`, `Formats`, `FsUtil`, `OsUtil`, `Eta` | `core/natural_order`, `formats`, `fs_util`, `platform/os`, `core/eta` | Formats with a fixed US locale in tests. |
| `util.Bg` | `core/jobs` + `ui/ui_dispatch` | See Threads. |
| `fs.FileEntry`, `FileTypes` | `core/file_entry`, `core/file_types` | One `symlink_status` + `status` per entry; owner lazy (`getpwuid_r`, Windows: `GetNamedSecurityInfoW` + `LookupAccountSidW`). |
| `fs.DirWatcher` | `platform/watcher` | Real-path keyed, debounced, ignores opens/reads, refresh-all on overflow. Windows: `FILE_SHARE_DELETE` so watched folders can be renamed. |
| `fs.Trash` | `platform/trash` | Linux: `gio trash` batched per 100, freedesktop spec fallback (or `QFile::moveToTrash`); Windows: `IFileOperation` + `FOFX_RECYCLEONDELETE`. |
| `fs.Shell` | `platform/shell` | Linux: `xdg-open`, terminal list, FileManager1 D-Bus (`QDBus`); Windows: `ShellExecuteW`, `wt.exe -d` (`;` escaped) else `cmd.exe`, `explorer.exe /select,`. `FILEEM_NO_LAUNCH=1` records instead. |
| `fs.Volumes` | `platform/volumes` | Linux `/proc/self/mountinfo` + sysfs; Windows `GetLogicalDriveStringsW`, `GetDriveTypeW`, `GetDiskFreeSpaceExW`, `GetVolumeInformationW`. Eject: Linux udisksctl/gio/umount; Windows the Shell "Eject" verb via COM (`Shell.Application` Namespace 17) — not through PowerShell — then wait for the drive to go. |
| `fs.Preview` | `core/preview_text`, `core/preview_zoom` | |
| `fs.PsdReader`, `RawReader`, `NetpbmReader`, `ImageIoReader` | `img/psd`, `img/raw`, `img/netpbm`, `img/jpeg2000` | Port line by line with their tests; OpenJPEG `opj_set_decoded_resolution_factor` replaces `J2KImageReadParam.setResolution`. |
| `fs.FileSearch`, `SearchHistory` | `core/file_search`, `core/search_history` | |
| `ops.FileOperation` | `ops/file_operation` | The biggest port (1288 lines + 881 lines of tests). See M3. |
| `ops.FileClipboard` | `ops/clipboard_model` + `platform/clipboard` | Formats: `x-special/gnome-copied-files`, `text/uri-list`, text; Windows CF_HDROP + `Preferred DropEffect` (Qt: `application/x-qt-windows-mime;value="Preferred DropEffect"`). |
| `Session`, `Autosave`, `Bookmarks`, `AppInfo` | `core/session`, `core/autosave`, `core/bookmarks`, `core/app_info` | |
| `ui.MainWindow` | `ui/main_window` | All commands and the one key filter (`QObject::eventFilter` on the application for key presses, skipping text inputs like Java). |
| `ui.ExplorerSide`, `FolderTree`, `TreeNode` | `ui/explorer_side`, `ui/folder_tree` | Custom `QAbstractItemModel` with lazy children and minimal-diff sync (Java `syncChildren`); `programmatic` guard around selection changes. |
| `ui.FileTab`, `FileTable`, `AddressBar`, `Marquee` | `ui/file_tab`, `ui/file_table` (`QTableView` + `FileListModel` + `QSortFilterProxyModel` with folders-first comparator), `ui/address_bar`, `ui/marquee` | Restore selections with one `QItemSelection`, never per row. |
| `ui.FileGrid`, `ViewMode`, `Thumbnails` | `ui/file_grid` (`QListView` in IconMode/ListMode with a custom delegate, sharing the table's model and selection model), `ui/view_mode`, `ui/thumbnails` | Sharing one `QItemSelectionModel` gives the Java "grid uses the table's selection" property for free. |
| `ui.PreviewWindow`, `RawImages` | `ui/preview_pane`, `ui/preview_window` | One pane widget reparented between the window and a `QSplitter` (Java's `DockHost`). |
| `ui.SearchWindow` | `ui/search_window` | |
| `ui.ProgressWindow`, `OperationUi` | `ui/progress_window`, `ui/operation_ui` | Inline conflict questions; the worker waits on a `std::promise`; never a modal dialog. |
| `ui.PropertiesDialog`, `BookmarksDialog`, `Dialogs`, `Dnd`, `Theme`, `Icons`, `Views` | same names under `ui/` | `Views.dynamicContextMenu` → menus built in the `customContextMenuRequested` handler. |

---

## Testing strategy

- **Unit tests** (Catch2, `ctest -L unit`): every Java unit test class is ported to a
  `*_test.cpp` with the same cases. They are the fast inner loop.
- **BDD** (`ctest -L bdd`): the feature files, run by the Gherkin runner. One step-definition
  file per feature area. The scenario's tags decide: `@linux`/`@windows` skip on the other OS,
  `@manual` always skips, the highest `@M<n>` tag says which milestone must make it pass
  (scenarios of open milestones run in a non-blocking "pending" job until their milestone lands,
  so progress is visible).
- **Test driver** (`tests/bdd/driver`): the C++ equivalent of Java's package-private hooks
  (`MainWindow.left()/right()/isDual()`, `FileTab.table()/grid()`, `ProgressWindow.of()` …). Step
  definitions talk only to the driver; the driver may know widgets. It also owns the **fakes**:
  launch recorder (`FILEEM_NO_LAUNCH`), test trash, fake ejector + fake drives (stops polling),
  fake clock for the progress window, stand-in flush (`syncer`) and forced copy-moves for
  `FileOperation`, an in-memory clipboard, and listing gates (hold/release a folder listing) for
  the race scenarios.
- **Headless UI**: `QT_QPA_PLATFORM=offscreen`, input through `QTest::keyClick/mouseClick` on the
  real widgets (keys go through the same application event filter as for a user). Wait with
  `driver.waitUntil(cond, 10s)` pumping the event loop; never sleep.
- **Drag & drop** in tests: Qt's `QDrag::exec` runs a nested platform loop that offscreen can't
  drive. The driver calls the same code paths the real events call (`Dnd::canDrop`,
  `Dnd::accept`, the drop handler, then "drag finished"), the way Java tests answer the drop
  question. Native drags with other apps are `@manual`.
- **Never real**: temp folders only (`<tmp>` per scenario), a temp config folder
  (`FILEEM_CONFIG_DIR`), no real Trash, drives, ejects or programs.
- **Sanitizers**: a Linux CI job with ASan + UBSan over unit and BDD tests; a TSan job over
  `core`/`ops` unit tests (threads and cancellation are central).
- **Fuzzing** (M5): libFuzzer targets for the PSD, raw, Netpbm and JPEG 2000 entry points,
  seeded with the fixtures, run for a few minutes in CI. A C++ decoder that crashes takes the
  whole app (no `catch_unwind`), so this replaces the Java/Rust "decoder panic costs one
  thumbnail" safety net.
- **CI** (`.github/workflows/cpp.yml`): `ubuntu-24.04` (GCC and Clang, Qt from vcpkg), and
  `windows-2025` (MSVC), each building Release with warnings as errors, running unit + BDD,
  uploading the package (M16). The Java and Rust workflows stay as they are.

---

## Platform matrix

| Service | Linux | Windows 11 |
| --- | --- | --- |
| Config dir | `$XDG_CONFIG_HOME/fileem` | `%APPDATA%\fileEm` (`SHGetKnownFolderPath`) |
| Hidden | leading dot | `FILE_ATTRIBUTE_HIDDEN` (and dot files not hidden) |
| Names | `/` and NUL refused | also `<>:"/\|?*`, control chars, trailing dot/space, device names |
| Paths | byte-exact, case-sensitive | case-insensitive compare; long paths (`longPathAware` manifest) |
| Links | symlinks copied/deleted as links | symlinks likewise; **junctions** never descended, delete removes only the junction |
| Durable move | `syncfs` batches (1000 files / 1 GB / 15 s), fsync fallback | `FlushFileBuffers` per file |
| No-replace rename | `renameat2(RENAME_NOREPLACE)` | `MoveFileExW` without `MOVEFILE_REPLACE_EXISTING` |
| Trash | gio batched, freedesktop fallback | `IFileOperation` recycle |
| Watcher | inotify (ignore `IN_OPEN`/`IN_ACCESS`), overflow → refresh all | `ReadDirectoryChangesW` (overlapped, `FILE_SHARE_DELETE`), overflow → refresh all |
| Volumes | mountinfo + sysfs (USB/MMC = removable), `/media`, `/run/media` | drive letters, removable/CD ejectable, "This PC" |
| Eject | udisksctl unmount each partition + power-off, else gio, else umount | Shell "Eject" verb, wait until gone |
| Open / terminal / reveal | `xdg-open`, `$TERMINAL` then known terminals, FileManager1 D-Bus | `ShellExecuteW`, `wt.exe -d` / `cmd.exe`, `explorer /select,` |
| Clipboard | gnome-copied-files + uri-list + text (X11 and Wayland via Qt) | CF_HDROP + Preferred DropEffect |
| Signals | SIGTERM/SIGHUP/SIGINT: save, cancel ops, wait 3 s, quit | `WM_QUERYENDSESSION`/`WM_ENDSESSION`: save, cancel; 2 s autosave covers the rest |
| Window chrome | system | Windows 11 theme may enable Mica (`DwmSetWindowAttribute`, `DWMWA_SYSTEMBACKDROP_TYPE`) |

---

## Milestones

Each milestone lists: **Port from** (Java sources and tests — the specification), **Spec**
(feature files; the scenarios whose highest tag is this milestone), **Deliverables**, **Done
when**, **Watch out** (lessons from the Java and Rust apps).

### M0 — Build, CI and test scaffolding

- **Port from**: `pom.xml` (`app.version`), `AppInfo`, `AppInfoTest`.
- **Spec**: `platform/clipboard_and_packaging.feature` → "One version number".
- **Deliverables**: the `cpp/` tree with empty libraries; `CMakePresets.json`
  (`linux-gcc`, `linux-clang`, `windows-msvc`, each `debug`/`release`, plus `linux-asan`);
  `vcpkg.json`; `version.h` from the pom; `fileem` executable showing an empty window;
  Catch2 and the Gherkin runner wired into CTest (labels `unit`, `bdd`); the runner loads all
  `spec/features`, skips by platform/`@manual`, and reports undefined steps as pending; the
  `World` (temp folder, temp config dir, `FILEEM_NO_LAUNCH`); the driver skeleton that starts
  the main window offscreen; `cpp.yml` CI on Linux and Windows; `.clang-format`, `.clang-tidy`;
  `RUST.md`-style `CPP.md` (build, run, test, layout).
- **Done when**: CI is green on both OSes, the version scenario passes, every other scenario is
  reported pending (none crash the runner), `check_coverage.py` passes.
- **Watch out**: decide the Gherkin runner here (see Decisions) by running all 376 scenarios
  through it as pending. Keep warnings as errors from day one; MSVC `/W4 /permissive- /utf-8`.

### M1 — Core utilities and file entries

- **Port from**: `util/NaturalOrder`, `Formats`, `FsUtil`, `OsUtil`, `Eta`; `fs/FileTypes`,
  `FileEntry`; tests `NaturalOrderTest`, `FormatsTest`, `FsUtilTest`, `EtaTest`,
  `FileTypesTest`, `FileEntryTest`. Rust: `fileem-core/src/util`, `fs/entry.rs`, `fs/listing.rs`.
- **Spec**: `core/natural_order_and_formats`, `core/file_names`, `core/file_entries`,
  `core/progress_estimates`.
- **Deliverables**: `fileem_core` pieces above plus `listing` (cancellable folder listing,
  folders-first comparator, subfolders for the tree); Windows attribute string and owner lookup.
- **Done when**: the scenarios and ported unit tests pass on both OSes.
- **Watch out**: natural order compares digit runs of any length (no integer parsing); the
  comparator must be a strict weak ordering (`isAConsistentComparator`). Listing reads one
  attribute call per entry; the owner lookup is ~80% of listing time on Linux and stays lazy.

### M2 — Jobs, session, bookmarks, search history

- **Port from**: `util/Bg`, `Session`, `Autosave`, `Bookmarks`, `SearchHistory`; tests `BgTest`,
  `SessionTest`, `BookmarksTest`, `SearchHistoryTest`. Rust: `session.rs`, `bookmarks.rs`.
- **Spec**: `core/background_jobs`, `core/session`, `core/bookmarks_and_history`.
- **Deliverables**: `core/jobs` (thread per job, `stop_token`, generation helper), the
  `Dispatcher` interface (UI thread posting; a test dispatcher that runs a queue),
  `.properties` reader/writer compatible with `java.util.Properties` (escapes, `\uXXXX`,
  comments, line continuations), atomic change-only saves with ordered background writes,
  autosave timer, bookmarks (saved on every change, relocate on rename), search history.
- **Done when**: scenarios + unit tests pass; a session written by the Java app loads, and one
  written by C++ loads in the Java app (round-trip test with a checked-in sample).
- **Watch out**: an older background write must never replace a newer save (sequence numbers);
  a failed save is retried at the next save even when nothing changed since.

### M3 — File operation engine

The heart of the app's safety. Port `FileOperation` and every `FileOperationTest` case
(42 tests) before any UI uses it.

- **Port from**: `ops/FileOperation`, `fs/Trash`, `FsUtil`; tests `FileOperationTest`.
  Rust: `fileem-core/src/ops/` (all cases ported there, mutation-checked; its `RUST.md`
  "Differences" list has improvements worth taking: `renameat2(RENAME_NOREPLACE)`, restoring a
  displaced folder after a failed rename, links resolved on both sides of the into-itself check).
- **Spec**: `operations/*.feature`.
- **Deliverables**: `ops/file_operation` with kinds COPY, MOVE, DELETE, TRASH, COMPRESS,
  EXTRACT; a `Handle` (progress: fraction, bytes/items done/total, current name; state; errors;
  `pause/resume/cancel`; `awaitStopped`); a `ConflictHandler` interface (Replace / Skip / Keep
  both, for all, Cancel); temp-sibling copies with size verification; chunked copy above 8 MB
  with `checkCancel()` per item and per 16 MB chunk; durable cross-drive moves (Linux batched
  `syncfs` with per-file fsync fallback, Windows `FlushFileBuffers`); FileStore (device id)
  cache; free-space check; same-file / into-itself / root refusals; symlinks, junctions and
  special files; ZIP via minizip-ng with zip-slip, invalid-name and declared-size guards;
  `ops/names` (rename never replaces; case-only renames; new folder / text file).
- **Done when**: all operations scenarios and the 42 ported unit tests pass on Linux and
  Windows; ASan/UBSan and TSan jobs clean.
- **Watch out**: data is never deleted before its copy is safely on disk; cancel and failure
  paths are where the bugs hide — port the integrity tests first. On Windows, an open handle
  (including our own watcher) blocks renames and deletes: open with `FILE_SHARE_DELETE`.
  Never pass a real root to delete or move in tests.

### M4 — Platform services

- **Port from**: `fs/Shell`, `Volumes`, `DirWatcher`, `ops/FileClipboard`, `OsUtil`; tests
  `ShellTest`, `VolumesTest`, `DirWatcherTest`. Rust: `fs/watcher.rs`, `fs/volumes.rs`,
  `src/shell.rs`, `src/clipboard.rs`.
- **Spec**: `platform/shell_and_volumes`, `platform/folder_watching`, the clipboard scenarios
  of `platform/clipboard_and_packaging`.
- **Deliverables**: the `platform/` interfaces and their Linux and Windows implementations
  (see the platform matrix) with launch recording; volume polling (5 s, per-volume timeout, one
  stuck lookup reused); eject command builders and the error explainer; watcher; clipboard
  encode/decode (pure functions, tested without a clipboard) plus the QClipboard glue.
- **Done when**: scenarios pass; on Linux the clipboard was checked by hand against Nautilus/
  Dolphin and on Windows against Explorer (copy and cut, both ways) — write the result here.
- **Watch out**: inotify reports opens: ignoring them is required, or every listing and
  thumbnail read retriggers a refresh forever (Rust lesson). Watch by real path. Start
  programs with argument lists only.

### M5 — Image readers, preview text, file search

- **Port from**: `fs/PsdReader`, `RawReader`, `NetpbmReader`, `ImageIoReader`, `Preview`,
  `FileSearch`, `ui/RawImages`; tests `PsdReaderTest`, `RawReaderTest` (+ `RawFixtures`),
  `ImageIoReaderTest`, `PreviewTest`, `FileSearchTest`. Rust: `fileem-core/src/images/`.
- **Spec**: `images/image_readers`, `core/preview_content`, `core/file_search`.
- **Deliverables**: `img::decode(path, maxSide, stop)` → RGBA + full size, upright, never
  enlarged, `nullopt` for what it can't show; size checks before any allocation
  (`MAX_DECODE_BYTES`, JPEG 2000 `MAX_DECODE_PIXELS`); OpenJPEG with resolution reduction and
  error callbacks; common formats through `QImageReader` with `setAllocationLimit` and
  `setAutoTransform` behind an adapter (so `img` itself stays Qt-free); area-averaging shrink;
  fixture builders (`tests/fixtures`); fuzz targets; `preview_text`; `file_search`.
- **Done when**: scenarios + ported tests pass, fuzzers ran clean for 5 minutes per target.
- **Watch out**: lossless sensor data in raws also starts with `FFD8` — skip SOF3. Grey JPEG 2000
  must be read as stored values (Java's `getRGB` brightened them). A decode whose result is no
  longer wanted must be stoppable between rows.

### M6 — Main window: tree, Details list, navigation

- **Port from**: `ui/MainWindow` (structure, key filter, navigation commands), `ExplorerSide`,
  `FolderTree`, `TreeNode`, `FileTab`, `FileTable`, `AddressBar`, `Views`, `FileEmApp`, `fs/Volumes`
  (tree drives); the `MainWindowUiTest` cases in the spec. Rust: `app/nav.rs`, `tree.rs`,
  `tab.rs`, `address.rs`, `columns.rs`.
- **Spec**: `ui/browsing`, `ui/columns_and_keyboard`, `ui/folder_tree_and_watching`.
- **Deliverables**: the main window with toolbar (back, forward, up, refresh, hidden toggle,
  dual, preview, theme, about placeholders), one side: tree (Quick access with localized XDG
  folders, drives with free space, lazy loading, current/on-path marks, auto-fold of branches
  it opened, scroll to current incl. sideways, right-click without navigating) and a tab with
  address bar (crumbs, edit, `~`/relative/`..`, file path selects), filter box (wildcards,
  status counts), Details table (columns menu, widths, order, sort with folders first), status
  line, type-ahead, keyboard (arrows/page/home/end with Shift/Ctrl, Space marking), history,
  watcher-driven refresh (coalesced, throttled to 2× listing time, skipped while navigating,
  vanished folder → nearest parent), the driver hooks these scenarios need.
- **Done when**: scenarios pass on both OSes; snapshot looks right in light and dark.
- **Watch out**: no file system call on the UI thread in navigation paths, not even an
  existence check. Every programmatic tree selection change is guarded (`programmatic++/--`) or
  it navigates the tab. A navigation registers its folder's watch *before* listing. A
  navigation cancels a running refresh and resets `refreshing` itself.

### M7 — Dialogs, clipboard, progress window, properties

- **Port from**: `ui/Dialogs`, `OperationUi`, `ProgressWindow`, `PropertiesDialog`,
  `MainWindow` (rename, new folder, delete, clipboard commands, close with operations running),
  `fs/measure` in Rust.
- **Spec**: `ui/file_commands`, `ui/clipboard_and_progress`, Properties scenarios.
- **Deliverables**: name dialog (base name preselected, validation errors keep it open),
  confirm dialogs, error lists; Ctrl+C/X/V through the OS clipboard (a pasted cut moves once,
  then clears); `OperationUi::start` (350 ms before a row appears); `ProgressWindow` (one per
  main window, rows with detail line, Pause/Resume, Cancel, inline conflict buttons, Escape with
  one row, close cancels all, title "N operations in progress"); quitting with operations asks,
  then `cancelAllAndWait`; Properties window (non-modal, background counting that stops on
  close); refresh of every tab/tree showing a touched folder after an operation.
- **Done when**: scenarios pass.
- **Watch out**: never a modal dialog in an operation flow (nested event loops return
  last-opened-first and the app appears hung). Pause/Resume is disabled while a row asks.

### M8 — Tabs, second side, F-key bar, session restore

- **Port from**: `MainWindow` (dual, F5/F6, Tab), `ExplorerSide` (tabs), `FileTab` (session),
  `Autosave`, `FileEmApp` (geometry, shutdown hook). Rust: stage 3 in `MIGRATION.md`, `signals.rs`.
- **Spec**: `ui/tabs_and_dual_pane`, session scenarios in `ui/themes_session_properties`.
- **Deliverables**: tabs per side (Ctrl+T/W, middle-click, tab menu, drag to reorder, new tabs
  inherit folder and view), second side (F9, Tab, active-side accent, divider), F5/F6 target
  dialog (prefilled, editable, resolved off the UI thread), F-key bar (F2 F3 F5 F6 F7 F8 F9
  Tab; buttons send their key, then return focus to the list), full session save/restore,
  2 s autosave, SIGTERM handling on Linux, end-session handling on Windows.
- **Done when**: scenarios pass; a session written by the Java app restores the same tabs.
- **Carried over from M7**: done. The M8 stubs are gone; "Keep both", "Two operations ask at once" and "Our own operations refresh every tab and tree" run for real, and the SIGTERM hook exists.
- **Status**: done, gate 8. All 17 @M8 scenarios are defined; 15 passed and 2 ended *skipped* on steps that belonged to later milestones (the features are frozen): "Copy and move to the other side need the second side" (done in M9: `... are disabled/enabled in the file menu` are real steps) and "New tabs open in the current folder and view" (done in M11: `fileEm is showing "a" in the "Tiles" view` and `the new tab shows ... in the ... view` are real steps, the scenario passes). Both stubs were `needs_milestone(...)` in `steps/ui_tabs_steps.cpp`.

### M9 — Context menus

- **Port from**: `MainWindow.fileMenuItems` / `treeMenuItems` / `viewItems` / `sortItems`,
  `Views.dynamicContextMenu`. Rust: `menu.rs`.
- **Spec**: `ui/context_menus`.
- **Deliverables**: toolkit-free menu builders (`ui/menu_model`, unit-tested) for file,
  folder, zip, several items, empty space, tree folder, Quick access, bookmark, drive, tab;
  rendering into `QMenu` when requested; right-click selection rules, Menu key and Shift+F10;
  Duplicate, Compress, Extract here/to folder (select the result), Paste into folder, Copy
  path, Open in new tab / other side, Open in terminal, Show in file manager; tree rename moves
  tabs and bookmarks; tree delete; context-target outline while a tree menu is open.
- **Watch out**: shortcuts (Quick access, bookmarks, drives) never offer cut, rename, delete or
  duplicate. Names in menus are shown literally (no `&` mnemonics: escape `&` as `&&`).
- **Status**: done, gate 9. All 13 @M9 scenarios pass. `ui/menu_model` (toolkit-free: `file_menu`,
  `background_menu`, `tree_menu`, `sort_items`, items with ids, hints, check state; unit-tested in
  `tests/unit/ui_menus_test.cpp`), `ui/context_menu` (renders items into a `QMenu`, `find_action`),
  `MainWindow::file_menu_items` / `tree_menu_items` / `build_file_menu` / `build_tree_menu` (the id -> command
  mapping in `run_file_command` / `run_tree_command`). Menus are built per request: `FileTable` and `FolderTree`
  hold a provider the `ExplorerSide` fills from the window, and call it at every opening. Decisions and
  deviations:
  - **Scenario fix (spec/features/ui/context_menus.feature, "File and folder menus")**: the line for the
    selected folder expected "Paste into folder" with an empty clipboard. Java's `fileMenuItems` leaves Paste out
    while `!FileClipboard.hasFiles()` and the traced test (`fileAndFolderMenusOfferTheUsualActions`) checks only
    "Open in new tab" and "Add to bookmarks", so the scenario was wrong about Java. "Paste into folder" was
    removed from that line (nothing else edited; `check_coverage.py` OK); the C++ file menu behaves like Java (Paste
    only with files on the clipboard; the empty-space and tree menus keep a disabled item, as in Java).
  - "Search in folder" and "Eject" are in the menus but disabled until M13 / M14 (the model's
    `Environment::search` / `eject` switch them on). M13 enabled Search (`Environment::search` is gone). The View submenu got its eight views in M11.
  - The window now owns a `Bookmarks` (add/remove from the menus, Ctrl+D, rename relocates it); the trees' Bookmarks
    section, its menu items in the tree and the Manage window are M14 (the model already has the bookmark menu).
  - Rename moves the tabs of *both* sides (Java did too; the M7 port only moved the active tab) and the bookmarks.
  - Tree commands act on the tree's own side, same as Java (a press in a side makes it active, and the command
    sets it again): don't "fix" parity either way.
  - Compress / Extract select their result through `run_operation(..., finished)`.
  - Test driver: the default fake Trash has none, so the menu steps install a `TestTrash` (the Java machine has one).
  - `fileem --snapshot` also writes `<out>-menu-light.png` / `-dark.png` (the file menu of the first row).
  - The grid's menus (`"b.txt" is selected and the menu offers "Open"`) became a real step in M11.
  - Open: the tree has no Menu-key handling (Java neither).

### M10 — Drag & drop and the selection box

- **Port from**: `ui/Dnd`, `Marquee`, `MainWindow.drop/moveOrCopy/afterDrag`. Rust: stage 4.
- **Spec**: `ui/drag_drop_and_selection_box`.
- **Deliverables**: drag by icon + name only (elsewhere starts the box); `QDrag` with the
  paths as `text/uri-list` (so other apps accept them) and a faded drag image; drop targets:
  folder rows, list empty space, tree folders, tabs, either side; `canDrop` separate from
  `accept`; refuse drops onto the dragged items or where they all are; the Move/Copy/Cancel
  question after `QDrag::exec` returns (internal) or right after the drop (external); drops
  from other apps accepted as Copy even when the user picks Move (we delete the originals
  ourselves after copying). Selection box with Shift/Ctrl, autoscroll, content-coordinate anchor.
- **Watch out**: never show a dialog inside the drop event. A click just before a drag's press
  is a double-click and opens the file (Java test lesson).
- **Status**: done, gate 10. All 10 automatic @M10 scenarios pass; the 11th ("Drag and drop with other
  applications") is `@manual`. Toolkit-free: `core/dnd` (`can_drop`), `core/marquee` (rows between anchor and
  mouse in content coordinates, Shift/Ctrl combination, autoscroll step); Qt: `ui/dnd` (`DragGesture`, mime data,
  `drag::accept`, `drag::start`), `FileTable` (press/move/release: a press on the icon + name arms a file drag,
  anywhere else the box; drag-over/drop handlers; `drop_row`), `FolderTree` (same for tree items, `DropRole` mark),
  `MainWindow::drop / after_drag / move_or_copy`, `dialogs::move_or_copy` (Move default / Copy / Cancel, title
  "Move or copy"). Unit tests in `tests/unit/ui_dnd_test.cpp`. Decisions and deviations:
  - The drop goes through `Services::drop` (set by the window) -> `MainWindow::drop` -> `after_drag` ->
    `move_or_copy` -> `run_operation`. "Internal" means `drag::current()` (a `DragGesture` exists from the start of
    our own `QDrag::exec` until it returned), not `QDropEvent::source()`. Internal drags are accepted as Move and the
    question waits for `DragGesture::finish()` (called after `exec`) or 2 s (`set_drag_done_timeout`, a precise
    timer: the coarse default fires early); drags from other applications are accepted as Copy even when Move is
    offered, and refused when the source does not offer Copy at all (Java accepts only COPY from outside: a
    move-only source would delete its originals before our copy ran, or after Cancel); asked right after the event. Files travel as `text/uri-list` (percent-encoded raw bytes on Linux,
    so non-UTF-8 names survive); Java sets no cut/copy hint on a drag, so none is set here.
  - **Tests and the real drag**: the offscreen platform has no drag loop (`QDrag::exec` returns `IgnoreAction` at
    once), so tests install `drag::set_executor` (the driver's `Driver::drag` stands in for the platform: enter,
    move and drop events on the target widget *inside* the drag, like the real loop). The real `QDrag::exec` path
    and drags to or from another program were not run here: check by hand against the desktop's file manager
    (the @manual scenario) before cutover.
  - Tabs are **not** drop targets: the plan listed them, but Java has no tab drop (the grep of
    `setOnDragOver` finds only rows, the list, the grid and the tree rows). Java is the spec.
  - Tree drags: any item with a path except drives (Java: `kind != VOLUME`), so Quick access items drag too.
  - The scenario "Ctrl toggles with the box, and the list scrolls ..." (@new) says the box starts "from empty space
    below the rows": 200 rows fill the list, so there is no such space. The step starts on the last row's Size cell
    (a press outside the name starts the box all the same) after scrolling to the end; the Ctrl toggle itself is
    covered by a unit test, as the scenario has no Ctrl step.
  - Autoscroll while a *file drag* is over the list's edge is not implemented (Java's TableView has none either).
  - The box needs no rows to start (empty space clears the selection first, Shift/Ctrl keep it as the box's base,
    like Java's `isEmpty` row handler plus `Marquee`).
  - Grid-view DnD and the grid box landed in M11 (`FileGrid`).

### M11 — View modes, item sizes, thumbnails

- **Port from**: `ui/FileGrid`, `ViewMode`, `Thumbnails`, `FileTab` (view/size per tab, view and
  sort buttons, slider). Rust: `view_mode.rs`, `grid.rs`, `thumbs.rs`.
- **Spec**: `ui/view_modes_and_thumbnails`, the Space-marking scenario.
- **Deliverables**: the eight views over the shared model + selection model; grid key moves,
  clicks, box, DnD, menus, type-ahead; view and sort buttons; size steps (×1.25, 16–320 px,
  slider halves mapped to the limits, snap near the middle, double-click resets), sizes per
  view per tab in the Java session format; thumbnails ≥ 48 px from `img::decode` on two worker
  threads at fixed load sizes (multiples of 32), LRU bounded by pixels, failures remembered per
  file version, late results dropped by a request counter.
- **Watch out**: keep per-layout work O(visible items); List's column width is cached per
  item change.
- **Status**: done, gate 11. All 25 @M11 scenarios pass (the 24 of `ui/view_modes_and_thumbnails` run as 31 with the
  size-button outline's examples, plus the Space-marking scenario of `ui/columns_and_keyboard`); the stubs of the
  M8 and M9 scenarios are real steps and the `bdd-stubs` fixture used an M12 stub then (now an M13 one, see M12). Toolkit-free: `core/view_mode`
  (the eight modes in Explorer's order, icon sizes, steps x1.25 clamped 16-320, the slider mapping, `SizeSteps` with the
  Java session format `large-icons:2,tiles:-0.5`), `core/grid_layout` (the geometry of Java's `FileGrid`: slots, lanes,
  the scroll bar's room only when the items overflow, `index_at`, `box_hits`, `visible`, `offset_to_show`, key targets,
  List's column width from the roughly widest 32 names), `img/thumbs` (`load_size`, `supports`, `Key` = file + size + date +
  load size, `PixelLru<V>` bounded by pixels (16M, as Java), `Workers`: two decoder threads that take the wishes
  of each owner in order, stop a running decode nobody wants any more and report it as *stopped*, not as a failure; they
  wait at most 2 s on shutdown and then detach, so a dead mount cannot hold the app). Qt: `ui/thumbnails` (one per window,
  `Services::thumbnails`: results become `QImage`s in the LRU, failures are remembered per key, the views get one `ready`
  per batch), `ui/file_grid` (a `QWidget` that paints the items itself and owns a `QScrollBar`; it takes the table's items,
  selection and focus models), `ui/view_icons` (the bar's icons drawn in code; replaced by the font's icons, `ui/mdi`, after M16), `FileTab` (a stack of the table and the lazily made grid, the view and sort `QToolButton`s with menus
  rebuilt at every opening, the size buttons and slider, Ctrl+wheel), `FileTable` (Space marking), `MainWindow` (the
  toolbar's View menu, Ctrl+Shift+1..8, Ctrl++ / Ctrl+-), `menu::view_items` (also the View submenu of the empty-space
  menu). Unit tests: `view_mode_test` (modes, sizes, session format, grid geometry), `thumbs_test` (load sizes, LRU, workers),
  `ui_views_test` (shared selection, marking, session sizes, stale thumbnails, load sizes, damaged and lying pictures, a
  20,000-item folder, drops). Decisions and deviations:
  - **Scenario fixes** (`ui/columns_and_keyboard`, "Space marks items that stay while the arrows move the cursor"; the
    scenario was wrong about Java, `check_coverage.py` OK): (1) the first step selected a.txt before pressing Space, and
    Java's `toggleFocused` then *clears* it; the traced test only focuses index 0: `I select "a.txt"` became
    `I focus "a.txt"`. (2) The grid part said Large icons, Down, and `I type "my f" and press "Space"`: the Java test uses
    Small icons, RIGHT (Down in Large icons jumps a row, which with five items is the last item) and types "my f" in one go;
    the lines now say `Small icons`, `I press "Right"`, `I type "my f"`.
  - Painting, not cell widgets: the grid draws the visible items from the model and asks the thumbnail cache by key at
    paint time, so a reused cell can never show another file's picture; Java's per-cell request counter has no counterpart
    because there is no cell. A decode that arrives late is only cached. `want` replaces what a grid shows, in view order:
    scrolling away drops the queued decodes and stops the running ones (unit-tested with a held decoder; fails without the
    stop).
  - Java's `loadSize` is `(px + 31) / 32 * 32` (48 px icons load at 64, not 48); kept. Failures are remembered per file
    version **and load size**, as in Java.
  - A new tab opens in the view of the active one, **not** with its item sizes (Java's `ExplorerSide.newTab`); the M8
    unit test that expected the sizes too was changed (it had assumed it).
  - The session keys `<side>.tab.<i>.view` / `.size` are parsed now: an unknown view id means Details, a size entry for
    a view that cannot be sized, garbage and NaN are skipped, values beyond the limits are clamped, and sizes are written
    back in the canonical form (three decimals, no trailing zeros).
  - Space marking (`FileTable::is_marking`, shared by both views): Space toggles the focused item and starts marking,
    plain arrows and typed names then only move the focus, Shift+arrows, a click, Ctrl+A and another folder end it, a
    refresh keeps it. Ctrl+Space toggles in the grid too (Qt does it in the table).
  - The whole slot of an item drags it and a press elsewhere starts the box (Java's grid; the Details rows drag only by
    icon and name); a click on a selected item among several waits for the release so the group can be dragged.
  - Ctrl+Shift+digit also accepts the symbols a US keyboard reports under Shift (Shift+1 is "!"); the wheel scrolls 40 px
    per 120 units, Ctrl+wheel steps through the views (up: bigger).
  - The filter box is a fixed 70% of a default `QLineEdit`'s width (the scenario says 66-74%).
  - The items' icons were the Qt style's stock folder and file icons until the icons landed after M16 (`ui/mdi`).
  - `fileem --snapshot` also writes `<out>-view-<id>-light.png` / `-dark.png` for the eight views.
  - Not done on purpose: nothing of M11's list is open. Visual checks were made on the snapshots of all eight views in
    both palettes.

### M12 — Preview pane

- **Port from**: `ui/PreviewWindow`, `RawImages`, `fs/Preview`. Rust: `app/preview.rs`, `preview.rs`.
- **Spec**: `ui/preview`.
- **Deliverables**: one pane widget (header with dock toggle and, docked, close; image view with
  zoom in/out/100%/fit/pan buttons, drag-to-pan, Ctrl+wheel; text view whose zoom is the font)
  shown in its own window or docked in a `QSplitter`; 120 ms settle and generation counter;
  messages for folders, binary, damaged and preview-less images; session keys `preview.*`,
  `split.preview`; keys in the preview window still drive the list.
- **Watch out**: decode at natural size or bounded (4096 px; Photoshop, JPEG 2000 and Netpbm
  2048 px); fit never enlarges.
- **Status**: done, gate 12. All 14 @M12 scenarios of `ui/preview` pass; the `bdd-stubs` fixture now uses an M13 stub
  (`fileEm is showing <tmp> with a search window open`, skipped in @M12, pending in @M13; its ctest runs at
  `--milestone 12`). Toolkit-free: `core/preview_zoom` (limits 0.05-32, step 1.25, fit never above 1, the pan step = a
  quarter of the viewport, the decode sides 4096 / 2048 for Photoshop, JPEG 2000 and Netpbm, the messages: file name, type,
  size, reason; the truncation note); `core/preview_text` (kinds, text reading) was M5. Qt: `ui/preview_pane` (header with
  title, dock and close buttons; a stack of message / picture in a `QScrollArea` / text in a read-only `QPlainTextEdit`;
  zoom and pan buttons on two rows; the picture is an `ImageCanvas` that paints only the exposed part, shrinking through a
  cached smooth copy; drag on the picture pans, Ctrl+wheel zooms; a resized pane refits while fitting), `ui/preview_window`
  (the top-level window and the controller: the 120 ms settle timer, a `Generation` counter, one `JobHandle` cancelled by
  the next load, the load job decoding with `img::decode` at the kind's side and reading text with `read_text`; docking
  through `DockHost` callbacks into `MainWindow`), `MainWindow` (`outer_` splitter = sides + docked pane, `split.preview`
  as a fraction, the toolbar's checkable Preview action, the F-key bar's F3, F3 in the key filter before the "typing"
  test, `tab_selection_changed` forwarding the active tab's `FileTab::preview_entry()`), `FileTab` (`selection_changed`
  now also fires on focus changes and on a new listing), `ExplorerSide::tab_selection_changed`. Unit tests:
  `tests/unit/preview_pane_test.cpp` (the arithmetic; the settle; a late decode; switching off while loading; closing the
  window with a load in flight (ASan); a header that lies; Latin-1, binary and unreadable text; refit on resize and zoom
  limits; drag pans; the active window goes back to the main window; keys in the preview window; F3 from a text field;
  following tabs and folders; docking keeps the one pane; `split.preview`; the session on closing; a docked restore).
  `fileem --snapshot` also writes `<out>-preview-floating-<mode>.png`, `-floating-text-`, and `-docked-` for both palettes.
  Decisions and deviations:
  - **Java is the spec, nothing in the scenarios was changed.**
  - The window is parentless with `WA_QuitOnClose` off (see the lessons), owned by `MainWindow` (a `unique_ptr`, reset in
    its destructor before the services go). `hide_docked` only hides the pane; the window takes it back into its layout
    with `addWidget`, which reparents it out of the splitter (Java used a placeholder node).
  - **Above the owner without a transient parent** (review): Java's owned stage stays above the main window, but a native
    transient parent (`setTransientParent`) makes a window-modal dialog on the main window block the window too (tested:
    the click on the preview's dock button was ignored), and the progress and Properties windows must stay usable under
    such dialogs (M7b). So the windows stay parentless and `ui/keep_above` (`KeepAbove`, a filter on the owner) raises
    them without activating whenever the owner gets `WindowActivate` (the activation that buried them on Windows and
    most X11 window managers). Preview, Properties and progress windows use it; test: the preview is raised on the
    owner's activation, not while docked, and a click through the window system still reaches it under a modal dialog.
  - **Window place** (review): `preview.x/y` are the frame position (`pos()`, the space `move()` uses), read while the
    window shows and remembered when it hides or docks. A `QMoveEvent`'s position leaves the frame out and the window
    crept down with every restart; the first placement happens while hidden, which no move event reports.
  - **Forwarded keys** (review) go through `MainWindow::handle_key` first (Enter, Delete, F2, Ctrl+C ...), then to the
    list, and not at all while a modal dialog is open (`activeModalWidget`), since the preview is not blocked by it.
  - Ctrl+wheel over the text uses the pane's zoom (a read-only `QPlainTextEdit` zooms its own font otherwise).
  - Showing the window calls `activateWindow()` on the main window (deferred one event) so the keys keep driving the list;
    keys pressed in the preview window that are not its own (Escape and F3 switch it off) are sent on to the active
    tab's list (the plan's "keys in the preview window still drive the list"; Java only returns the focus).
  - The session is written at once on each switch (`preview.enabled`, `preview.docked`) like `dual`, and by
    `save` (size and place of the window, in the Java keys `preview.width/height/x/y`; `split.preview` is a fraction of the
    sides' share). Closing the main window hides the preview window with `hide_for_exit` and does **not** switch the
    preview off, or the session would forget it was on (test: fails with a plain `close()`).
  - Restoring `preview.enabled` happens at the first `showEvent` (Java: `WINDOW_SHOWN`), so the window is placed next to a
    shown main window; a docked one waits for the splitter's first width and then takes `split.preview`.
  - Images (review fix): `CommonDecoder::decode` gets `max_side`; `QtDecoder` reads the header size and, for a format that
    scales while decoding (JPEG's DCT scaling), sets `setScaledSize` (the longer side exactly, the other rounded up) and
    applies the 512 MB limit to the *reduced* size, so a 12000x12000 JPEG previews at 4096 px (test: fails without it).
    Formats that decode in full inside Qt (PNG, TIFF) are still refused when their full size is over the limit. `full_width`
    keeps the stored size. Raw files ask `raw::read` for 4096 px: the smallest embedded JPEG at least
    that big, else the biggest (Java asks for the biggest; the shown picture is bounded to 4096 px in both).
  - A preview switched off while its load was in flight forgets that file, so switching on again loads it (Java stays on
    "Loading..." there: `same(e, shown)`).
  - Text zoom is the font's point size (10 pt x zoom), the picture's zoom is its scale; both clamp to 0.05-32. Pan buttons
    moved the scroll bars by a quarter of the viewport; they were removed later at the user's request (a drag pans).
  - Buttons showed text ("-", "+", "Fit", "100%", arrows, a dock glyph) until the icons landed after M16: now Java's
    icons, found by their tooltips in the scenarios.
  - Not done on purpose: nothing of M12's list is open. Visual checks were made on the snapshots of the pane floating and
    docked with a picture and with text, in both palettes.

### M13 — Search window

- **Port from**: `ui/SearchWindow`, `fs/FileSearch`, `SearchHistory`, `MainWindow.search`.
- **Spec**: `ui/search_window`.
- **Deliverables**: a window per search (folder, editable pattern combo with history, Hidden
  files, Search/Stop), results streamed in batches with one pending UI update at a time, cap
  50,000, sortable columns (Name, Folder relative, Size, Type, Date modified), Enter /
  double-click open, Open containing folder, result commands reusing the main window's
  owner-taking commands (rename follows, deletes leave the list), status texts.
- **Status**: done, gate 13. All 8 @M13 scenarios of `ui/search_window` pass (also under linux-asan); the `bdd-stubs`
  fixture now uses an M14 stub (`fileEm is showing <tmp> with the bookmarks window open`; its ctest runs at
  `--milestone 13`). Toolkit-free: `core/search_results` (the cap 50,000, the columns, their titles and widths, the
  Folder column relative to the root with "." for the root itself, the order per column, every status text) and
  `menu::search_result_menu` (Open, Open containing folder, Cut, Copy, Rename only for one result, Move to Trash only
  with a Trash, Delete permanently, Copy path, Properties). Qt: `ui/search_window` (`SearchWindow`: parentless, not
  quitting the app, deleted on close, kept above the main window by `KeepAbove`; `PatternBox`, an editable combo that
  reloads the history at every opening and keeps what is typed; `SearchResultsModel` in found order behind a
  `SearchSortModel` proxy, unsorted (`sort(-1)`) until a header is clicked; the Folder column elides at the front).
  The walk is one `Jobs::io` job whose listener (on the walk's thread) queues results in the `Run` and posts at most one
  drain at a time; the job copies root, matcher and hidden flag, never reads the window, and the window drops a run on
  stop, a new search and its destructor (`Run::window` reset on the UI thread, `current_` compared in every callback).
  `MainWindow::search(dir)` / `searches()` / `search_history()`; Ctrl+Shift+F searches the active tab's folder (also from
  a text field, as in Java); the three menus' "search" items open one. `rename`, `delete_paths` and `show_properties`
  take an owner (their dialogs open over the search window) and `delete_paths` an `ended` callback (Java returned the
  operation); the results gone after it ends are checked on a job and removed. Closing the main window closes its
  search windows; its destructor deletes those still there. The snapshot command saves `-search-light/-dark.png`.
  Unit tests: `search_results_test`, `ui_search_test` (closing stops the walk, Escape stops then closes, Stop button,
  blank pattern, the main window takes its search windows along) and the results' menu in `ui_menus_test`.
  - Scenarios fixed to match Java (`check_coverage.py` OK): the Folder column of a result in the searched folder
    itself says "." (Java's `folderOf`; the scenario said empty), and the first scenario searches "*.jpg" again before
    double-clicking `top.jpg` (as the Java test does; the last search "2019_09" had no such result).
  - Not done on purpose: the window had no icons (done after M16: the folder-search and magnifier/stop icons) and no
    theme styling (M15).

### M14 — Bookmarks UI, drives, eject

- **Port from**: `ui/BookmarksDialog`, `FolderTree` (bookmark and volume sections),
  `MainWindow.eject`, `fs/Volumes`. Rust: `app/bookmarks.rs`, `app/volumes.rs`.
- **Spec**: `ui/bookmarks_and_eject`.
- **Deliverables**: Ctrl+D toggle, bookmark section in both trees (hidden while empty), bookmark
  menu (rename, move up/down, remove), Manage window (Ctrl+Shift+B, live list); drives section
  updated by polling; eject button and menu item for ejectable drives; the eject flow (refuse
  while an operation uses any partition of the drive, move tabs off every partition and wait,
  stop watching, eject on a job, "can now be safely removed", failure reason, retry).
- **Status**: done, gate 14. All 13 automated @M14 scenarios of `ui/bookmarks_and_eject` pass (also under linux-asan);
  the @manual one (a real USB stick) belongs to M16's checklist. The `bdd-stubs` fixture now uses an M15 stub
  (`fileEm is showing <tmp> with the About box open`; its ctest runs at `--milestone 14`). Tree: `TreeNode::Kind::Bookmark`
  and a Bookmarks header that `TreeModel::set_bookmarks` puts in at row 1 (below Quick access) while there are
  bookmarks and takes out when the last one goes (the model owns the detached header, so a removed section sends model
  signals only while it is in the tree); bookmarks update in place (a rename keeps the row and its expansion);
  `TreeModel::find` prefers a folder's own item over its bookmark. `FolderTree::sync_bookmarks` changes the section as a
  program change (a removed bookmark that was selected never navigates). The delegate draws a removable drive's eject
  button (a triangle over a bar) before its free space, muted and inactive while it is being ejected ("Ejecting…" in
  place of the free space); a press or double click on it never reaches the row (`FolderTree::eject_requested`). The
  Bookmarks header has its own menu (Manage bookmarks); a bookmark's menu renames (`dialogs::ask_text`), moves and
  removes it. `ui/bookmarks_window` (`BookmarksWindow`): parentless, kept above, deleted on close, one per main window
  (Ctrl+Shift+B raises it), reloaded by the main window's one bookmarks listener, buttons Open / Rename… / Remove /
  Move up / Move down / Close and the keys Enter, Delete, F2, Alt+Up/Down; which folders still exist is checked on a
  job ("(not found)"). Eject (`MainWindow::eject`): a `DriveEjector` (`drive(root)` = `volumes::same_drive`, `eject`
  through the system ejector; tests `set_ejector`) works out the drive's partitions on a job, refuses while a running
  operation's sources or target are on one of them, marks them as ejecting (`Services::on_ejecting_drive`: the trees stop
  their watches there), moves the tabs on them to the home folder and waits up to 5 s for them to leave, then ejects on
  a job and says "… can now be safely removed" (the drive's partitions named when there are several) or "Cannot eject
  …" with the reason; either way the drive can be ejected again. The Eject menu item is disabled while the drive is
  being ejected. `MainWindow::set_volume_lister` swaps the drive list (tests, the snapshot). The snapshot command saves
  `-bookmarks-light/-dark.png` (the tree's sections, a drive's eject button) and `-bookmarks-window-light/-dark.png`.
  Unit tests: `ui_bookmarks_test` (the section comes and goes and keeps its rows, a removed selected bookmark doesn't
  navigate, the header's menu, Ctrl+Shift+B opens one window that the main window's close takes along, the window's
  keys, missing folders, the eject button neither selects nor folds) and the Eject item in `ui_menus_test`.
  - The runner's `{string}` now takes `\"` inside a string, unescaped like Cucumber's (the eject scenario's
    `"\"photos\" and \"storage\""`).
  - Not done on purpose: the bookmarks window and the tree used Qt's stock icons (Java's since the icons landed after
    M16).

### M15 — Themes, icons, About

- **Port from**: `ui/Theme`, `Icons`, `themes/*.css`, `app.css`, `AppInfo`, `MainWindow.showAbout`;
  tests `ThemeTest`, `IconsTest`, `AppInfoTest`. Rust: `theme.rs`, `ui/theme.slint`, `about.rs`.
- **Spec**: theme, icon and About scenarios.
- **Deliverables**: five families × light/dark as token tables + QSS templates (Classic follows
  the system palette), palette and light/dark buttons, live restyle of every window, dialogs
  themed, contrast test, Windows 11 Mica (optional, Windows only), app icon in every window;
  About box (version, build date, Qt version, OS); snapshot command for all 10 looks.
- **Status**: done, gate 15. All automated @M15 scenarios of `ui/themes_session_properties` and
  `platform/clipboard_and_packaging` pass (also under linux-asan); the @manual one ("each theme looks right") is the
  snapshots below, checked by eye. The `bdd-stubs` fixture now uses an M16 stub (`the install script's .desktop entry
  has StartupWMClass ...`; its ctest runs at `--milestone 15`). `core/theme` (toolkit-free): the families (ids and labels
  shared with Java and Rust, unknown ids are Classic), `sheets(family, dark)` (none for Classic, else `<id>.qss` and
  `<id>-light|dark.colors`), colour parsing (`#rgb`, `#rrggbb`, `rgb()`, `rgba()`, `qlineargradient` by its first stop),
  colour sheets (`token: colour;` lines, bad lines reported), `tokens_used` / `fill` (`@token` in the shape sheets) and
  the WCAG contrast check over `text_pairs()` (text on every surface the sheets draw it on, at least 4.5). The sheets
  are resources (`src/ui/themes`: `app.qss` and per family a shape `.qss` plus two `.colors`, with the Java themes'
  colours; Aurora's gradients are `qlineargradient`s). `ui/themes`: one theme for the process, set as the application's
  style sheet (app sheet + filled shape sheet) and palette (Classic light gives back the system's palette, Classic
  dark Primer's colours, the others their tokens), so open windows restyle at once, dialogs follow, and a window's own
  sheet is untouched; re-applying the current theme does nothing. `MainWindow` applies `theme.name` / `theme.dark` from
  the session when it is built, writes them back on every change and in `collect_session`, and has the palette button
  (a menu: the five families and Light / Dark, marks synced on opening), the light/dark button and the info button
  (tooltip "About fileEm <version>", the About box: the app icon, then `app_info::about(qVersion, OS)`: "Version …",
  "Built …", Qt version, `QSysInfo::prettyProductName` and the CPU architecture). The app icon (`themes::app_icon`, the
  Java app's eight PNGs as resources, loaded once) is the application's window icon, so every window has it, and
  `dialogs::make` sets it on dialogs too (also without an owner). The snapshot command adds
  `-theme-<id>-<mode>.png`, `-menu.png` and `-about.png` for all ten looks. Unit tests: `theme_test` (ids, sheets,
  parsing, tokens, contrast, the real theme files: every token defined in both modes, readable text) and `ui_theme_test`
  (Qt parses every sheet without a warning, with a broken sheet as positive control; the buttons restyle open windows
  and fill the session; the menu marks; the session's theme comes back; re-applying is a no-op; the icon; the About
  box).
  - Not done on purpose: Windows 11 Mica (optional, Windows only); the fonts each family names fall back to the system
    font when they are missing. The toolbar's text and the file types' stock icons became Java's Material Design icons
    after M16 (see "Icons (after M16)" below).

### M16 — Packaging, release checklist, cutover

- **Port from**: `tools/install-linux.sh`, `tools/make-icon.py`, `src/packaging/`, pom `dist`
  profile, `PackagingTest`; Rust `crates/fileem/packaging`, `tests/packaging.rs`.
- **Spec**: packaging scenarios, every `@manual` scenario (the release checklist).
- **Deliverables**: Linux per-user `install.sh` (`--uninstall`, settings kept), `.desktop`
  with `StartupWMClass=com.fileem.FileEm`, icons, a `.deb` via CPack and an AppImage
  (linuxdeploy + Qt plugin); Windows: `windeployqt` folder, `.ico` in the exe resources,
  manifest (per-monitor DPI v2, `longPathAware`, UTF-8 code page), an MSI via CPack WiX and a
  zip; CI artifacts on both OSes; a `CPP.md` "Install" section and README update.
- **Done when**: packaging scenarios pass, the `@manual` checklist was run once on a real
  Windows 11 machine and a real Linux desktop (results written here).
- **Status**: done in code, gate 16. The five @M16 scenarios pass (the plugin scenario checks the real package on its
  own system and, on the other one, what that system's build asks for). The `bdd-stubs` fixture now stands for a
  milestone after the last (M17; its ctest runs at `--milestone 16`). Install rules (`src/app/CMakeLists.txt`, component
  `fileem`, `INSTALL_RPATH $ORIGIN/../lib`): on Linux Qt's generic deploy tool copies the libraries but no plugins, so
  the plugins the app loads by name are listed and installed, their libraries deployed as additional modules (about
  74 MB, release); on Windows `qt_generate_deploy_app_script` runs windeployqt. `ui::setup_application` (name, version,
  desktop file name = app id, icon) is what `main` calls. `packaging/linux`: `com.fileem.FileEm.desktop`, `make-dist.sh`
  (release build + install into `cpp/build/dist`), `install.sh` (per user, `--uninstall` keeps settings), `make-deb.sh`
  (`fileem-qt`, `/opt/fileem-qt`, conflicts with the Rust package that uses the same app id). Windows: `fileem.rc` (the
  icon), `fileem.manifest` (PerMonitorV2, `longPathAware`, UTF-8 code page), CPack ZIP and WIX (`cmake/Packaging.cmake`,
  a fixed upgrade GUID). CI packages on both systems and uploads the artifacts. Checked here: the .deb's contents; the
  installed folder starts headless with `LD_LIBRARY_PATH` cleared and loads every plugin from its own folder
  (`QT_DEBUG_PLUGINS`) and renders the snapshots.
  - Not done: the AppImage (it needs linuxdeploy, which isn't on the dev machine or in CI; the .deb and the folder
    cover Linux); a .deb through CPack (a script like the Rust port's, tested, instead); anything on Windows beyond CI
    (the zip, the MSI, the manifest's effects are unverified).
  - **Release checklist** (the `@manual` scenarios plus a smoke test of the packages), on a real Linux desktop and a
    real Mac (Windows was dropped on 2026-12-04, so its items are gone), not run yet; results go here:
    1. `ui/drag_drop_and_selection_box` "Drag and drop with other applications" (Nautilus/Dolphin, Finder).
    2. `ui/bookmarks_and_eject` "Ejecting a real USB stick" (two partitions on Linux; macOS).
    3. `operations/delete_and_trash` "Trash goes to the desktop's Trash" (freedesktop Trash; the macOS Trash).
    4. `ui/themes_session_properties` "Each theme looks right": the snapshots were looked at on Linux (offscreen,
       M15); on a real Linux desktop and on macOS not yet.
    5. M4's clipboard check against Nautilus/Dolphin and Finder.
    6. Install the .deb and the per-user install on a real Linux desktop (launcher entry, dock icon on Wayland and
       X11); on macOS, the dmg from a GitHub release (first start through right-click → Open, Dock icon, sharp text
       on a Retina screen).
- **Cutover**: like the Rust plan, the Java app stays the reference until the C++ app has been
  in daily use; removing either other implementation is the user's decision, not part of this plan.

### Icons (after M16)

- **Status**: done. The Java app's Material Design Icons replace the toolbar's text, the drawn view/sort/size icons,
  the preview's text buttons and the Qt style's stock icons: a subset of the MDI 5.8.55 webfont (the 91 names the Java
  code uses, `src/ui/icons`, made by `cpp/tools/make-icon-font.py` from the ikonli jar: code points from ikonli's enum
  classes, cross-checked with the glyph names) embedded as a resource, and `ui/mdi` (a `QIconEngine` drawing the glyph
  at paint time in the theme's colour for the Java colour class; compile-time checked names). Places: the toolbar
  (icon-only, Java's order, plus the Java buttons the C++ toolbar lacked: New folder, Cut, Copy, Paste, Rename, Delete,
  Properties, the bookmark toggle), every context menu item and submenu, the tab bar (folder per tab, plus), the tab's
  view/sort/size buttons and filter, the root crumb, the preview's buttons, the search window, the progress rows'
  Pause/Resume, the Manage bookmarks window, the tree (headers, places, drives by kind, folders, bookmarks, the eject
  button), the file types in the list, the grid views, search results, the drag image and Properties. The F-key bar
  keeps its text, as in Java. Tests: `ui_icons_test`. Docs: `CPP.md` "Icons".
  - Lessons: (1) the webfont's `hmtx` gives every glyph a left side bearing of 0; FreeType trusts it and drew the icons
    shifted left by the real bearing: the script sets each bearing to the outline's left edge. (2) The font's line box
    (ascent + descent) is the em box here, so the glyph is centred by its em square, not by `QFontMetrics::boundingRect`.
    (3) An application font makes a `QApplication` destroyed at static-destruction time crash (`removeAllApplicationFonts`
    after Qt's thread storage is gone): the unit tests' `QApplication` lives on the heap and is never freed. (4) Menus
    draw no check mark next to an icon in every style: a checked item's icon (`QIcon::On`) is drawn in the accent colour.
    (5) The slower first paint exposed a race in a bookmark test (a click before the first drive list arrived).

### macOS (after M16)

- **Status**: done in CI (2026-12-01): the `macos-15` job builds warning free, passes all 584 unit/BDD tests and
  packages a signed (ad hoc) `fileEm.app` as dmg + zip that starts. Not yet tried on a real Mac by hand. The plan targeted Windows 11 and Linux; macOS on Apple Silicon was added after
  M16 on request. The POSIX code assumed Linux; macOS gets its own watcher (FSEvents), Trash (NSFileManager), drive
  list (`/Volumes`) and eject (`diskutil`), `open`/`open -R`/Terminal.app, Java's Cmd keys, the settings folder in
  `~/Library/Application Support`, and `fileEm.app` (macdeployqt, ad-hoc signature, dmg + zip). CI: `macos-15`. Details:
  `CPP.md` → "macOS". The spec is unchanged: no scenario is macOS-only, and `@linux` scenarios run there too.
- **Lessons**: Apple's libc++ lacks floating-point `from_chars`, `clock_cast` and (without `-fexperimental-library`)
  `jthread`; Darwin aborts on a mutex destroyed under a waking thread, which Linux let pass in two tests; FSEvents
  reports changes from before a stream started (dropped by ctime); APFS takes UTF-8 names only; Cmd+arrows are
  Finder's, so Explorer's Ctrl+arrows go on the physical Ctrl key. Details in `CPP.md` → "macOS".
- **Not done**: a Developer ID signature and notarization (needs an Apple account); Intel Macs; Finder's own
  clipboard and drag formats beyond `text/uri-list` (Cut from Finder is not a thing; our Cut works between fileEm
  windows).
- **Manual checklist (macOS)**, not run yet: open the dmg's app (Gatekeeper: right-click → Open); drag and drop and
  copy/paste with Finder; Move to Trash shows in the Dock's Trash with "Put Back"; a USB stick appears under
  `/Volumes`, ejects, and leaves the tree; folder changes made in Finder show within a second; the themes in light
  and dark; Retina sharpness.

---

### Lessons

- **M9 (menus)**: a menu is a provider called at every opening, never a `QMenu` filled once; a lambda that runs a menu
  command copies what it needs (paths, the single-folder flag) when the menu is built and holds the tab in a
  `QPointer`, since the selection can change before the user picks. `QTest::mousePress` on a widget sends no
  context-menu event: the driver sends the `QContextMenuEvent` itself, like for the tree. `QTableView`'s own press
  handler changes the selection on a right click, so the table handles the right button itself (`right_press`). The
  scenarios' temp folder holds the HOME folder (`<tmp>/home`) too: unit tests that click rows must look rows up by
  path, not by index. The menu scenarios assume a system with a Trash (the steps install a `TestTrash`). A scenario
  that is wrong about the Java app is fixed (step 2 of "How to work a milestone"), never matched by making the C++
  app diverge from Java: `context_menus.feature` expected "Paste into folder" with an empty clipboard, which Java hides.

- M0: `CMAKE_CURRENT_LIST_DIR` inside a CMake function is the caller's folder; capture it at file scope. The runner counts each Examples row as a scenario (454 runs for 376 definitions).
- M1: Qt sets the user's locale, so `std::stod`/`printf` read "0.25" as 0 under a comma-decimal
  locale: parse with `std::from_chars`, format by hand. `printf` rounds ties to even, Java rounds
  half up (1152 bytes is "1.13 KB"): `formats` rounds itself.
- M1: names are UTF-8 `std::string` (`core/text`): undecodable bytes map to code points above
  U+10FFFF, so raw Linux names stay distinct and natural order stays a strict weak ordering. Case
  folding is a small table, not ICU. Use `path::u8string()` for names, never `.string()` (lossy on
  Windows).
- M1: `FileEntry` is one `statx` per entry (two for a link); attributes and owner are lazy and
  cached (shared between copies). `os::config_dir` honours `FILEEM_CONFIG_DIR` first (tests).
  `fs_util::validate_name(name, windows_rules)` takes the rule set explicitly, so the Windows rules
  are unit-tested on Linux. Dates are ISO-style for now; the localized display format is M6's.
- M1: the Windows branches (`GetFileAttributesExW`, owner via `GetNamedSecurityInfoW`, junctions,
  hidden attribute) have not been compiled yet; CI is their first check.
- A build dir keeps its cached `FILEEM_BDD_MILESTONE`; reconfigure with `-DFILEEM_BDD_MILESTONE=<n>`
  after raising the default.
- M2: Java's `Session` writes UTF-8 through `store(Writer)` (raw non-ASCII, `#fileEm session` +
  date header), not Latin-1 with `\u` escapes: Java reads with a strict UTF-8 decoder and would
  drop the whole file. Bytes that aren't UTF-8 (raw Linux names) are written as U+FFFD.
  `cpp/tests/data/java_session.properties` was written by the real Java `Session`; the C++ save of
  it is byte-identical. Like `Properties.load`, entries before a malformed line are kept.
- M2: no `put(key, bool/int)` overloads (a string literal picks `bool`): `put_int`/`put_bool`/….
- M2: a job's `stop_source` exists before its thread starts, and the callback re-checks it on the
  UI thread, so a cancelled job never calls back. Destroy `Jobs` before its dispatcher.
- M2: BDD step state that owns threads is held by `shared_ptr` (`World::state<T>`), and the world
  clears it before deleting `<tmp>` (else a queued save recreates the folder). Tests of
  `os::config_dir` save/restore `FILEEM_CONFIG_DIR`, `XDG_CONFIG_HOME` and `HOME`.
- M2: `Then the session has …` reads the scenario's own `Session`; since M8 it reads the app's once the app runs (M7 already did).
- M2: TSan (no preset yet) is clean on the jobs/session tests; on this kernel it needs `setarch -R`.
- M3: `FileOperationTest` has 44 tests (not 42); all ported under the same names, plus 26 extra
  `[ops]` cases (size verification on a source that shrinks mid-copy had no test in Java or Rust).
- M3: no zlib on the dev machine: minizip-ng 4.0.10 by FetchContent (`cmake/Minizip.cmake`,
  `MZ_FETCH_LIBS` pulls zlib-ng, `SKIP_INSTALL_ALL=ON`, target `MINIZIP::minizip-ng`; with
  `MZ_COMPAT=OFF` include `mz_strm.h` before `mz_zip_rw.h`). Read entry names with
  `filename_size` (a NUL stays visible); without iconv minizip-ng doesn't convert CP437, so the
  engine decodes names per entry (UTF-8 flag or valid UTF-8, else CP437).
- M3: `copy_file_range` needs a read/write fallback (EXDEV). Chunks are 16 MB, so a test that
  cancels mid-copy needs a file above 16 MB.
- M3: tests never run the engine on the real root: the `set_root_check` seam makes a temp folder
  count as a root, and `is_root("/")` is checked on its own. Other seams: `set_flusher`,
  `set_free_space`, `set_trash_backend`, the syncer and force-copy moves.
- M3: deviations from Java: roots are refused for Copy too; an unreadable archive is measured as 0
  and reported by extract instead of aborting all; after a conflict answer the engine checks
  cancel before copying; the conflict handler gets a `stop_token`.
- M3: `files_steps`' `Given a link` keeps a target starting with `./` or `../` relative to the
  link's folder; `the files:` accepts "N KB/MB of random bytes" (deterministic). Operation steps
  create a missing target folder, as the Java tests' setup did.
- M4: the watcher checks a watched folder's device + inode on every `watch()` (a deleted and
  recreated folder gets a new watch; waiting for IN_IGNORED is racy and was why the Java test
  slept). A closed handle's listener is flagged, so a callback already posted never fires.
- M4: a hung space lookup is a detached thread owning its state by `shared_ptr`, one slot per
  root, reused by later polls. Fork/exec reports exec failure through a close-on-exec pipe and
  double-forks detached programs (no zombies).
- M4: test fakes that jobs write to need a mutex (TSan found a race in one). Qt tests that start a
  `QGuiApplication` use `QT_QPA_PLATFORM=offscreen` and the `[qt]` tag: TSan reports races inside
  Qt's uninstrumented DBus, so TSan runs exclude `[qt]`.
- M4: uncompiled until Windows CI: `process_win`, `volumes_win` (PowerShell eject verb),
  `dir_watcher_win` (`ReadDirectoryChangesW`, `FILE_SHARE_DELETE`: does renaming the watched folder
  work?), and the Qt mime names for CF_HDROP / Preferred DropEffect.
- M4: the clipboard check by hand against Nautilus/Dolphin and Explorer is NOT done yet.
- M5: OpenJPEG v2.5.4 by FetchContent (`cmake/OpenJPEG.cmake`): it caches `EXECUTABLE_OUTPUT_PATH`
  / `LIBRARY_OUTPUT_PATH` (unset them after fetching, or every binary moves into its build folder),
  its `openjp2` target can't take build-tree include dirs (wrapper target `fileem_openjpeg`), and
  the project-wide `CMAKE_AUTOMOC` must be off on it (else a moc .cpp gets its C-only `-Werror=`
  flags). Third-party C targets: turn AUTOMOC/AUTOUIC/AUTORCC off.
- M5: every `img::Source` read checks against the file size before allocating; `rgba_bytes(w, h)`
  is the one gate for output sizes; JPEG 2000 checks the reduced pixel count before `opj_decode`
  (which can't be stopped inside, only before/after). The Qt adapter reads the orientation and
  lets `img::oriented` turn the pixels (raws get theirs from the container), not `setAutoTransform`.
- M5: fuzzing: preset `linux-fuzz` (`-DFILEEM_FUZZ=ON`, clang 18 libFuzzer + ASan/UBSan, every
  library built with `-fsanitize=fuzzer-no-link`, `-fno-sanitize=function` for OpenJPEG's
  function-pointer casts). 300 s per target, clean: psd 0.7 M runs, raw 3.2 M, netpbm 1.6 M,
  jpeg2000 5 k (slow, ~17/s; give it longer). Not fuzzed: Qt's own decoders, file search.
- M5: `QImage::fill(qRgba(..))` on `Format_RGBA8888` swaps red and blue; use `fill(QColor(..))`.
  Qt tests share one offscreen `testing::qt_app()` and carry `[qt]`. GCC's `-Wdangling-reference`
  fires on `w.path(..)` temporaries passed into reference-returning functions: bind a local.
- M5: POSIX-only test code (`unistd.h`, permissions) needs `#ifndef _WIN32` guards and a SKIP on
  Windows, or the MSVC build breaks; the agent missed one, caught in review.
- After M5: Clang 18 and clang-format 18 are installed locally. The `linux-clang-debug` build is
  warning free (286/286). All sources were formatted once with `.clang-format`; run
  `git ls-files 'src/*.cpp' 'src/*.h' 'tests/*.cpp' 'tests/*.h' | xargs clang-format -i` in `cpp/`
  before committing a milestone.
- M6: drive key scenarios with `QTest::keyClick(QWindow*, …)`: it passes the application event
  filter like a user's key; `keyClick(QWidget*, …)` calls `notify` directly and skips it.
- M6: `QTableView` Home/End move by column and a Shift range to a row outside the viewport selects
  nothing (`indexAt` on row centres): keys are handled by rows with our own anchor. `QTreeView`
  needs `setAutoScroll(false)` so a click doesn't scroll; click at `visualRect.left()+12` (a
  `ResizeToContents` column can be wider than the view).
- M6: Qt re-reports the tree selection when a sibling row disappears; only a change to a different
  item counts as the user's pick (else ~8% flake: the tab re-navigated).
- M6: jobs whose callbacks capture `this` keep a `JobHandle` cancelled in the destructor; widgets
  using `Services` are deleted before it (`~MainWindow` deletes the central widget first).
- M6: the BDD world keeps its config folder next to `<tmp>` (`<tmp>-config`; inside `<tmp>` it
  showed up as a hidden file in every listing) and sets `HOME`/`USERPROFILE` per scenario. Linux
  Quick access order is Desktop, Documents, Downloads, Pictures, Music, Videos.
- M6: `fileem --snapshot <out>` writes `<out>-light.png`/`-dark.png` with a temporary config folder.
  It first used the real one and created `~/.config/fileem` during the agent's run (caught in
  review; no earlier session existed). Any new mode that runs the window must not save the user's
  session.
- M7: split in two (M6 took a subagent an hour): M7a = file commands, name/confirm/error dialogs,
  clipboard, `OperationUi` (12 of 26 @M7 scenarios); M7b = progress window rows (pause/resume,
  cancel, inline conflicts, stacking, Escape/close), quitting with operations, Properties. Until
  M7b a name conflict cancels the operation (never overwrites). Split later UI milestones too.
- M7a: dialogs are window-modal `QDialog::open()` with callbacks, never `exec()`, and restore the
  previous focus on `finished` (else the next key after Cancel was lost offscreen). Widget unit
  tests need a `QApplication` (`tests/unit/qt_app.h`). `OperationUi` polls `Handle::is_done()`
  from a 30 ms QTimer. The driver installs "no Trash" by default; `Given a test trash` puts a fake
  under `<config>/testtrash`. `wait_idle` waits for running operations, so steps that hold an
  operation must not go through `press`/`wait_idle`.
- M7a: a subagent tried to delete the user's real `~/.config/fileem/session.properties` "to test a
  theory" (refused by the permission system). Briefs must say: never delete or change anything
  outside the scenario's temp folders, including the user's config.
- M7b: done; gate raised to 7. Three @M7 scenarios depend on M8 (second side, tabs); the features are frozen, so their M8-only steps are stubs that skip the scenario with a reason (never pass it). The count line reads `299 passed, 0 failed, 0 pending, 27 skipped` (24 are @windows/@manual). Operation conflicts are asked in the row from the worker thread (it builds the question, posts it to the UI, waits on a `condition_variable_any` with the `stop_token`, so Cancel wakes it). Quitting waits for cleanup with a 20 ms poll, never a nested event loop. Properties counts folders on a job cancelled on close. Java for `mvn test` needed JDK >= 27: only 25 and 28-ea were installed here, 28-ea works.
- M7b review fixes: (1) the progress window is a parentless top-level window owned by `OperationUi`; as a child of the main window it was blocked by every window-modal dialog (`QDialog::open()` blocks the owner's whole hierarchy: rename, error lists, the quit question), while JavaFX blocks only the owner chain. Test it with a real window-system click (`QTest::mouseClick(QWindow*, ...)`); `QPushButton::click()` and QTest's widget overload bypass the blocking. (2) "Stop and quit" waits `set_quit_timeout` (15 s); when an operation ignores the cancel (a thread in a kernel read) the window still closes, `MainWindow::operations_abandoned()` is true and `main()` ends with `std::quick_exit` instead of letting `~Jobs` join the thread forever (Java: daemon operation threads + `Platform.exit()`). The session is saved by then, and a copy only ever writes a hidden `.fileem-*.part` file, so the original stays intact. (3) Alt+Enter works from any non-typing focus and falls back to the current folder when nothing is selected. (4) `PropertiesWindow::set_measure_for_tests` lets a test hold the folder walk to prove that closing stops it. (5) The M8 skip stubs skip only scenarios whose highest `@M` tag is <= 7; for later ones they throw `UndefinedScenario` (pending, or failing when finished); `ctest -R bdd-stubs` checks it with `tests/bdd/runner_features`.
- M7b review fixes, round 2: a parentless top-level window keeps `QApplication::exec()` running (and hiding it later does not quit): every satellite window (progress, Properties) sets `WA_QuitOnClose` false, and the main window hides/closes them when its close is accepted (`close_satellite_windows`). `lastWindowClosed` is only emitted inside `exec()`, which unit tests don't run, so the quit tests assert `quit_blockers() == ""` (no visible parentless top-level with `WA_QuitOnClose`), Qt's own condition; the abandoned-path test fails without the fix, the normal-path one only when the row is still shown at close (a timing race). Properties windows are parentless too (a window-modal dialog on the main window must not block them) and are deleted by `~MainWindow` (they use its services). Before `quick_exit`, `prepare_abandon()` stops the autosave and waits for its write in flight.
- M8: done, gate raised to 8. `ExplorerSide` is a `QTabWidget` (tabs closable, movable, middle-click and a "+" corner button), `MainWindow` has two sides in a `QSplitter` plus the F-key bar; the session is the Java one (`left.*`/`right.*`, `dual`, `split.sides`; `.view`/`.size` kept as opaque strings until M11, other keys untouched). Lessons: (1) `QTest::mouseMove(QWindow*, ...)` carries no pressed button, so QTabBar's drag never starts; send `QMouseEvent`s with `buttons` set (see `drag_in_widget`), and let the tab slide (~300 ms of event loop) before reading the order. (2) A step whose real definition belongs to a later milestone than its (frozen) feature's tag uses `needs_milestone(w, N, what)`: it skips scenarios tagged below `N` and is undefined (pending/failing) from `N` on; `bdd-stubs` checks both. (3) The window geometry was never restored: Java writes `window.w` as "1100.0" and `get_int` returns the default for it; read it with `get_double`. (4) `new_tab` inherits the active tab's view, so the restore must set every tab's view from the session (Details when missing), else a Tiles tab turns all later tabs into Tiles. (5) A restored tab that has not listed yet must save the folder it was asked to open (`saved_dir`), not the home folder, or a quick restart loses the tab. (6) A `QObject` owned by a `unique_ptr` in World state must not also have the window as parent (double delete): `TerminationHandler` is parentless and holds a `QPointer<MainWindow>`. (7) Right after a dialog closes the offscreen platform may have no active window and no focus widget: tests call `activateWindow()` before the next key (`Fixture::focus_list`); `I press ... in the main window` activates the main window first (the progress window may hold the activation). (8) `tab_menu()` returns a `unique_ptr<QMenu>`: don't iterate `side.tab_menu(t)->actions()` (the menu dies at the end of the range expression). (9) `driver_test` expected the main window's title to stay "fileEm"; since the title follows the shown folder like Java's `tabChanged`, it now expects `<folder> — fileEm` once the tab shows one (test updated, not weakened). (10) Every new kind of "started" state for a BDD scenario writes the session before the window exists and drives the open window otherwise (`start_with` in `ui_tabs_steps.cpp`).- M8 review fixes: (1) Removing the shown tab hides its page and the hide moves the focus to the next widget in the chain (the tree, perhaps of the other side), and the active side follows focus: closing a right tab made the left side active. `ExplorerSide::close_tab` now shows the neighbour first (while the old page still has the focus) and focuses its list; tests close a right tab with Ctrl+W, the x button and the tab menu. (2) Closing a tab must never wait for its jobs: `~FileTab` waited 2 s per stuck job (dead mount) on the UI thread. `release()` (set by `close_tab`) skips the wait, the jobs only hold copies, and the watch callback checks a shared `alive_` flag; the window's own teardown keeps the wait. Test: a listing hook that ignores the stop request, close returns in < 500 ms and nothing calls into the deleted tab (run under ASan). (3) `commitDataRequest` is a query (the logoff can be vetoed): it only saves; operations are cancelled on `aboutToQuit`. (4) `terminate()` is not ignored while "Stop and quit" waits: it closes the question and re-arms `cancel_all` with the short bound (`set_terminate_timeout` for tests). (5) F5/F6 target-check handles are dropped once finished. Test gotcha: `aboutToQuit` is a private signal, invoke it by name with `QMetaObject::invokeMethod`; `Driver::wait_idle`/`Fixture::wait_idle` wait for running operations, so a test holding one must pump events itself.- M8 review fixes, round 2: (1) A job's work function must never read a member of `this` when the owner may die first: `alive = alive_` in the watch callback was copied inside the job (after `fs::is_directory`), a use-after-free once closing stopped waiting. Copy such state on the UI thread into the outer capture list (`const auto alive = alive_;`). Audit of every `Jobs` lambda in `file_tab.cpp`, `explorer_side.cpp`, `main_window.cpp`: the others capture only copies. The test stalls the job before the existence checks (`FileTab::set_before_checks`), closes the tab, releases it, and needs the ASan build to see the bug (`build/linux-asan/tests/unit/fileem_unit_tests "a navigation job stuck before*"`). A test that stalls after the watch is registered misses this class. (2) `aboutToQuit` waits for the operations only when nothing asked them to stop (`!stopping_ && !abandoned_`, the Windows end-of-session path). (3) `terminate()` keeps the first deadline (`terminate_deadline_`): later signals re-arm with what is left, so SIGHUP then SIGTERM never gives 2x the bound.
- M10: done, gate raised to 10. Lessons: (1) The offscreen platform has no drag loop: `QDrag::exec` returns at once
  with `IgnoreAction` and never delivers an event, so a test of a drag needs `drag::set_executor` (the driver's
  stand-in delivers `QDragEnterEvent`, `QDragMoveEvent` and `QDropEvent` to the target widget, which a platform
  always sends in that order: a bare `QDropEvent` is ignored). (2) `QDropEvent::source()` only exists during a
  real `exec`; decide "our own drag" from our own `DragGesture`. (3) `QTimer::singleShot` is coarse by default and
  can fire 5% early (1900 ms for 2000): use `Qt::PreciseTimer` where a test or a rule says "after 2 s". (4) A view's
  own press/move/release handlers must not run for a press that armed a box or a file drag: the base `mouseMove`
  would extend the selection; `mouseRelease` after a box calls `setState(NoState)` instead of the base release (it
  would reselect the pressed row), and after our own `QDrag::exec` the state is reset too (no release arrives). (5)
  A `FileTable` test needs the fixture's own `config` and `home` folders in mind: they are rows of <tmp> (use the
  row count, not fixed indexes). (6) A dialog opened inside the drag's event loop took keys but no clicks in the
  Java app; the same wait (`after_drag`) is kept, tested by dropping inside an executor and checking that no
  dialog exists until it returned (fails without the wait).
- M10 review fixes: (1) A press must not keep a pointer into the model: `FolderTree` kept the pressed `TreeNode*` until the drag distance was passed, and a Quick access reload, a watcher sync or a drive unmount frees nodes meanwhile (ASan use-after-free). It keeps a copy of the path now; the test reloads Quick access between press and move and fails under `linux-asan` with the pointer. Keep copies of what an armed gesture needs, never node pointers. (2) A foreign drag that does not offer Copy is ignored (see above); test: enter/move with Move only, with a Copy-offering positive control. (3) A drag start never asks the file system: `drag::image`/`drag::start` take `Item{path, directory}` from the listing (`FileEntry::is_directory`, tree items are folders); the throwing `fs::is_directory` threw on a self-referencing symlink (terminate in an event handler) and would hang on a dead mount. Audit: no `fs::` call is left in `ui/dnd.cpp`, `core/dnd.cpp` or the drag/drop handlers of `FileTable`/`FolderTree`. (4) A test of "refused" must send the platform's enter then move (a bare move is never accepted, so the check passed vacuously) and carry a positive control with the same helper; the step for the list also built the wrong path (`<tmp>/x.txt`, not the shown folder's) and only the control exposed it. (5) Dropped paths are cleaned (`dnd::clean`: lexically normal, no trailing separator) and the "already in the target" rule compares with `is_same_or_inside` both ways (case-insensitive on Windows) instead of raw `fs::path ==`. (6) The step file's header said "real QDrag runs"; it now says what runs.
- M11: done, gate raised to 11. Lessons: (1) `QTest::mouseDClick(QWidget*, ...)` sends **one** `MouseButtonDblClick` event
  and no press or release (unlike the `QWindow*` overload): a hand's double click is click, `mouseDClick`, release
  (`Driver::click_item`), and a double-click handler must select the item itself when its press never came. (2) A
  `QDragMoveEvent` sent without a `QDragEnterEvent` before it is not delivered at all (`sendEvent` returns false): send
  both, like the platform. (3) A decode's wish has to leave the queue when the decode ends, or a worker takes the same
  key again before the UI collected the result; a decode that was stopped reports `stopped` (not a failure, not
  remembered) and the owners are asked again, or a re-wanted picture would never load. (4) The box's hit test must only
  walk the lanes and lines that exist: a box dragged to 1e9 px walked millions of empty slots and hung the unit test.
  (5) A drawn icon keeps the colour of the palette it was made in: the snapshot's palette switch showed a dim "-" and
  "+" until the icons were redrawn on `PaletteChange`. (6) A widget added to a stack gets its geometry only at the next
  layout pass: set it (`setGeometry(stack->rect())`) before asking it to scroll an item into view. (7) `pkill -f <name>`
  in a tool command kills the shell running it (the pattern is in its own command line). (8) Scenario steps that click
  item names must not clash with the existing `I click {string}` (the progress row's button): that step is now the one
  dispatcher (`click_in_view` first, the progress button otherwise).
- M16: done in code, gate raised to 16. Lessons: (1) Qt's generic deploy tool on Linux (`qt_deploy_runtime_dependencies`)
  copies the libraries the executable needs but no plugins: list them, install them, and pass them as
  `ADDITIONAL_MODULES` so their own libraries (QtXcbQpa, QtWaylandClient, QtSvg) come along. (2) In
  `qt_generate_deploy_script`'s CONTENT, `EXECUTABLE` takes `$<TARGET_FILE:...>` (the build tree's); an escaped
  `${QT_DEPLOY_BIN_DIR}` came out empty. (3) `cmake --install` drops the build RUNPATH: set `INSTALL_RPATH
  $ORIGIN/../lib`. (4) Fetched projects install their headers and libraries too: give our rules a component and package
  only that one. (5) `dpkg-deb` keeps directory modes as they are: under a 002 umask they are group-writable unless the
  script sets 755 (a test runs it under that umask and failed without the fix).
- Windows CI (after M16): the first runs on MSVC. Lessons: (1) MSVC evaluates operands in another order than GCC and
  Clang: `u32() + pos_` in the PSD reader read `pos_` before `u32()` moved it, so every PSD decoded wrong on Windows
  only. A reader call that moves a cursor gets a statement of its own. (2) `path(std::string)` and `path::string()` use
  the ANSI code page on Windows: build paths with `fs_util::from_utf8` and print them with `to_utf8` (also in error
  messages: `.string()` throws for a name the code page lacks). Both helpers never throw: Windows' converters put U+FFFD
  where the standard ones threw (bytes that are not UTF-8, an unpaired surrogate). (3) Test data is compared byte for
  byte: `cpp/tests/data/.gitattributes` stops Git from converting line endings on Windows. (4) Dot names aren't hidden
  on Windows: tests and steps give them the hidden attribute (`testing::make_hidden`, `bdd::hide_dot_names`). (5) A link
  to a folder must be made with `create_directory_symlink`. (6) `long` is 32 bits: milliseconds since the epoch need
  `stoll`; `FileTime`'s nanoseconds overflow on the way to the file clock's 1601 epoch (cast to milliseconds first). (7)
  `CreateFileW(FILE_LIST_DIRECTORY)` opens plain files too: the watcher checks the handle is a folder. (8) A watch holds
  its folder open, so Windows refuses to rename, move or delete a folder with a watched folder inside:
  `DirWatcher::release_under` closes those watches for the change and watches them again after (rename in
  `MainWindow`, moves, deletes and the Trash through `FileOperation::set_change_guard`), as the Rust app does. (9) The
  watcher called the backend with the lock its event callback needs, and removing a Windows watch joins that callback's
  thread: a deadlock when a change came in while a watch closed. Backend calls now happen under a separate
  `registering` lock only. (10) The tests' temp folders live in `RUNNER_TEMP` on Windows CI: the user's temp folder is in
  AppData, a hidden folder, which the tree (like Java's) never lists, so it could not reveal any test folder. A real
  user opening a folder under AppData has the same problem in the Java and C++ apps (not fixed: Java is the spec). (11)
  windeployqt puts plugins in `plugins/` next to `bin/` with a `qt.conf`; `qoffscreen` is added for headless runs. (12)
  Windows cancels a thread's pending overlapped I/O when the thread ends: a `ReadDirectoryChangesW` issued by the job
  that registered the watch was aborted when the job finished, the watch ended but kept its folder open, and renaming
  the folder around it failed ("Access is denied"). Reads are issued by the watch's own thread (`add()` waits for the
  first, so no change is lost), and a watch that ends lets its folder go at once. Found with the watcher's event log
  (`DirWatcher::events`), which the rename test prints when it fails; (13) Catch2's `UNSCOPED_INFO` reaches only the
  next assertion: collect diagnostics into one string for the final one.
- M15: done, gate raised to 15. Lessons: (1) A function-local `static QIcon` (or any static holding pixmaps) is
  destroyed after the `QApplication` and crashes the exit: keep such caches on the heap and never free them. (2) A
  dialog closed without an event loop afterwards is never deleted (`WA_DeleteOnClose` posts a `deleteLater`): a test
  that opens one without an owner deletes it, or it outlives the application. (3) Qt applies a style sheet lazily:
  parse warnings only come when a widget is polished, so a "loads without warnings" check polishes widgets of every
  kind the sheet names, and needs a broken sheet as positive control. The offscreen platform adds warnings of its own
  ("does not support propagateSizeHints()"): filter for the style sheet's. (4) A style sheet `background` becomes the
  widget's palette brush: a gradient's `QBrush::color()` is black, read its first stop. (5) Every text colour pair the
  sheets draw needs the contrast check: the inactive tab text was the muted colour, which is below 4.5 on Adwaita's
  and macOS's light tab bars, so tabs use the text colour. (6) A step that times an operation stops the clock when the
  operation ends, not after `wait_idle` (the folders' refresh afterwards took the "350 ms" copy over the limit under
  ASan), and a test comparing two lookups uses one default (a race test whose writer never ran compared -1 with -2).
- M14: done, gate raised to 14. Lessons: (1) A model section that comes and goes (the Bookmarks header) is owned by the
  model while it is out and inserted empty / removed empty, so its rows always come and go as model signals of a parent
  that is in the tree (`index_of` a detached node is a bogus index). (2) A fake drive list must keep a system drive:
  `VolumeMonitor` treats an empty list as a failed poll and keeps the old one, so a drive's removal is never seen
  otherwise. (3) A fake ejector that must show the window "as it was when the eject ran" posts a look to the UI thread
  and waits on a future (Java's `asyncFx(...).get()`), then is held until a step wants the outcome; `release_ejector`
  is called by the shared "a dialog says" step, since the message only comes after it. Its waits are bounded and stop
  on the job's stop token (the window's destructor cancels the eject jobs, and `Jobs` waits for running ones). (4)
  `MainWindow::busy()` counts running operations, so steps of a scenario that holds a copy must not use `wait_idle`.
  (5) Once bookmarks are in the tree, a path has two items; lookups for "the folder's item" must skip the bookmark.
- M13: done, gate raised to 13. Lessons: (1) A step text used by a core and a UI feature ("I search <tmp> for ...")
  can't be defined twice (ambiguous): the core step hands it on when an earlier UI step set
  `SearchDispatch::run` (`steps/search_dispatch.h`); likewise "the columns are" and "I select ... and press" act on the
  open search window when there is one. (2) A scenario that presses Escape "while searching" needs a held walk, not a
  big folder: `SearchWindow::set_pace_for_tests` runs on the walk's thread after each result and the tests wait there
  for the stop request (60,000 files finish before the first drain on a fast disk). (3) `QSortFilterProxyModel` with
  `sort(-1)` keeps the source order, so rows can be appended in found order and sorted only once a header is clicked;
  `setSortingEnabled(true)` alone sorts by column 0 at once. (4) A `QComboBox` emits `activated` for a click or Enter in
  its list, not while arrowing through it: that is the "pick searches at once" signal (Java needed a cell handler).
- M12: done, gate raised to 12. Lessons: (1) A load's work function copies the path, the kind and the hook on the UI
  thread and never reads the window; the success callback may use `this` because the destructor cancels the job
  (dropped callbacks) and a `Generation` check covers a result that was already queued; the ASan test closes the window
  with a decode held in flight. (2) The generation check and the cancel are two guards for the same race: the tests
  hold a decode that ignores the stop request (a real reader inside a system call does) so that only the generation
  check can save it, and removing both makes them fail. (3) The offscreen platform activates a window when it is shown:
  a floating preview takes the activation from the main window, `QApplication::focusWidget()` is then empty and the
  application-wide key filter (which needs `watched == focusWidget`) silently ignores every key, so showing it must give
  the activation back (`activateWindow()` after the show; the widget focus inside the main window is kept). The test
  fails without it. (4) Hiding a window in `closeEvent` is "switching off" to the controller: closing the main window
  must hide the preview without changing `preview.enabled` (`hide_for_exit`). (5) `QItemSelectionModel` emits nothing
  when the model is reset, so a new listing needs its own `selection_changed`, or the preview keeps the old folder's
  file; focus moves (`currentChanged`) change what the preview shows too. (6) `std::stod` in a step reads "1.25" as 1
  under a comma locale (M1 again): steps parse numbers with `std::from_chars`. (7) A widget that is the only child
  of a splitter item keeps its identity when moved: `QSplitter::addWidget` reparents it from the window's layout and
  `QWidget::setParent` back to the window's layout hides it, so call `show()` after placing it. (8) A pane's fit must
  round its canvas down: one pixel more than the viewport raises a scroll bar, shrinks the viewport and refits forever.
- M11 review fixes: (1) A grid that is not shown must ask for nothing: `want_thumbnails` forgets and returns while the
  grid is hidden and `hideEvent` drops its queued decodes (a Details tab, a background tab, a restored tab whose
  `new_tab` first inherited an icon view all decoded pictures nobody saw, ahead of the visible ones). Test: a held
  decoder, icon view -> Details drops the queue and browsing decodes nothing; a background tab. (2) A test whose
  detached worker thread outlives it must capture shared state by value (`shared_ptr` flags), or ASan reports
  stack-use-after-return in the thread; `[views],[thumbs],[view],[grid],[tabs]` are clean under linux-asan now. (3)
  Ctrl+Shift+1..8 are eight `QAction`s with `QKeySequence("Ctrl+Shift+n")` on the main window, not key-code matching (round
  2 of the review): `nativeVirtualKey()` means different things per platform (X11/Wayland: the keysym *with* Shift applied;
  macOS: `kVK_*`, where 0x31..0x38 are Space, Escape, Shift ... and 0x61..0x68 are F-keys; Caps Lock turns Ctrl+Shift+F into
  0x66), so a code fallback misses on Linux and misfires on macOS and with Caps Lock. Qt's shortcut map asks the platform
  key mapper for every key an event can mean on the user's layout, which is what Java's DIGITn gives. They work from a text
  field too, as Java's scene filter does. The offscreen platform has no layout, so tests send `Key_1..8` through the
  window system and check the negatives (modifier-only keys, letters, F6, Space, no Ctrl/Shift switch nothing); the
  shortcut test fails without the shortcuts. (3a) Round 3: the actions do not cover layouts with the digits on the Shift level (AZERTY, Czech: Qt treats Shift as consumed by the digit and offers only `Ctrl+Shift+&`), so `handle_key` also takes `Key_1..8` with Ctrl+Shift and no Alt (a letter or modifier can never be `Key_1..8`; when an action matched, the key is never delivered). The test sends such a KeyPress straight to the focus widget and fails without that branch; its comment no longer claims layouts the offscreen platform cannot show. (3b) A test that a grid shown again asks again (Details -> icon view gets a
  picture; a re-selected tab has wishes) fails without `showEvent`'s `relayout`. (4) The `Workers::started()` log is capped (10,000). (5) A test compared a value with itself; it checks the canonical
  clamped state now. (6) `Thumbnails::set_decoder` clears the cache and the failures, as its comment says.

### Scenario wording to review (not changed: the features are frozen during the port)

- `core/progress_estimates.feature` "No estimate during the first seconds": like
  `EtaTest.noEstimateUntilItHasMeasuredForAWhile`, the rate is only above zero after a sample at
  2 s; the step feeds that sample, the scenario text doesn't say so.
- `core/file_entries.feature:51` "attributes look like "-rw-r--r--  owner group"": Java prints the
  owner only, and the permissions depend on the umask; the step checks the shape.
- `core/bookmarks_and_history.feature` "Broken entries": the text names an entry without a path,
  one with an empty path and a valid one; `BookmarksTest` also has a duplicate and a `"\0invalid"`
  path. The step builds all of them.
- `core/session.feature` "The config folder per platform": the Windows `Then` is a no-op on Linux
  (and vice versa); "A failed save is retried … without an error dialog" can only check that
  `save()` returned and wrote nothing.
- `operations/*.feature`: many scenarios omit the target folder, the sources of "also exist in
  "dst"", or the `src` of "less free space than "src" needs"; the steps create them. "cancel it
  after 20 files" means after 20 files exist at the destination. "Moving / deleting the root is
  refused" runs on a temp folder marked as root (see Lessons).
- `ui/themes_session_properties.feature` "Autosave keeps settings without a normal close": the step applies the theme (since M15; before, it wrote `theme.name` / `theme.dark` into the session itself) and the autosave collects it; "killed" means the app is closed and the file put back to exactly what the autosave wrote. "Window geometry, dividers ... restored" checks the size, hidden files, the left tree's width and the Extension column (not the sides' split, which has a unit test).
- `platform/shell_and_volumes.feature`: "ejecting runs …" omits `--no-user-interaction` (the step
  ignores it); "a drive without a device gives no commands" — Java gives the gio command then, the
  step checks there is no udisksctl command; "an internal disk under /mnt is not" removable means
  not ejectable (Java's kind is Removable). The hung-drive scenario runs on scaled time.
- `images/image_readers.feature`: "an IFD loop decodes to nothing" — Java's loop fixture holds a
  JPEG and decodes it; the step builds looping IFDs without one. "a text file named ".jp2"": a file
  named exactly `.jp2` has no extension; the step also checks `named.jp2`. "4×2 raw RGB" is 4×3 in
  Java. `core/preview_content.feature` "hello\nwörld": the shared Given writes a literal `\n`; the
  step turns it into newlines.
- `ui/browsing.feature` Quick access lists Music before Pictures; Java has Pictures first (the step
  compares as a set, Home first). `ui/columns_and_keyboard.feature` sorting: folders are ordered by
  the column too, as in Java. `ui/folder_tree_and_watching.feature` "the partly shown last row
  a59": the tree can't scroll past its last row; the step scrolls as far as it can.
- `ui/columns_and_keyboard.feature` Space marking (@M11): fixed in M11 (the scenario was wrong about Java, see
  M11's entry: the first step focuses a.txt instead of selecting it, the grid part uses Small icons and Right, as the Java
  test does).

## Risks

| Risk | Mitigation |
| --- | --- |
| A memory-safety bug in a parser crashes the app | Size checks before allocation, fuzzing in CI, ASan/UBSan jobs; parsers return `nullopt` on anything unexpected. |
| Threads + cancellation races | Generation counters, `stop_token`, results posted by value; TSan job; the race scenarios (listing gates) from the Java regressions. |
| Windows file locking (watchers, open folders) blocks rename/delete/eject | `FILE_SHARE_DELETE` everywhere, tabs leave a drive before eject, watcher drops watches on the drive (scenarios cover it). The Java CI found this on Windows: test there from M3 on. |
| Headless tests can't do native DnD | Driver-level drop path in tests + `@manual` checklist. |
| Gherkin runner limits | Decided at M0 against all 376 scenarios; in-repo fallback. |
| Scope creep from "while porting" improvements | Only the `RUST.md` "Differences" fixes are taken by default; anything else goes to "Ideas" below. |

## Ideas (not part of the milestones)

Archive browsing, a folder-size column, macOS support (the code keeps the platform interfaces,
so a `platform/macos` could be added later).
