# fileEm in Rust (branch `rust`)

A port of the JavaFX app to Rust with a [Slint](https://slint.dev) UI, for a smaller memory
footprint and a single native executable. The Java app stays in `src/` as the complete version
and the reference until the Rust one has caught up; both build from this tree. This file is the
build/test/layout reference; the migration plan and status are in `MIGRATION.md`.

## Why, in numbers

Same machine (Linux, Wayland), resident memory of a running app showing a folder:

| | Memory (RSS) | Shipped as |
|---|---|---|
| Java (jpackage) | ~360 MB | 84 MB folder with a bundled runtime |
| Rust, OpenGL renderer (default) | ~105 MB | one 23 MB executable (8 MB .deb) |
| Rust, software renderer (`SLINT_BACKEND=winit-software`) | ~32 MB | same executable |

Most of the OpenGL figure is the GPU driver. OpenGL stays the default: the software renderer
draws a full 1080p window in about 50 ms and a 4K one in about 190 ms (MIGRATION.md, stage 9),
too slow for smooth scrolling on big screens. Slint switches to it by itself where OpenGL is
missing; `SLINT_BACKEND=winit-software` picks it to save memory.

## Build, run, test

- Rust stable via [rustup](https://rustup.rs) (`~/.cargo/bin` on the PATH). Linux also needs
  `libfontconfig1-dev` and `pkg-config` to build (not to run).
- `cargo run -p fileem [FOLDER]`: starts the app (debug build).
- `cargo build --release -p fileem`: the executable is `target/release/fileem`.
- `cargo test --workspace`: core tests, UI logic tests and the headless UI test (about 80 s).
  `FILEEM_UI_ONLY=<part of a name> cargo test -p fileem --test ui` runs only the matching UI
  scenarios while working on them; run them all before committing.
- `cargo clippy --workspace --all-targets`: must stay warning free.
- Visual checks without a display: `cargo test -p fileem --test snapshots -- --ignored` renders
  the main window (also in the grid views), the preview, a search window, bookmarks (tree + Manage window), drives, a dialog, a right-click menu, the progress window and a Properties window headless to `target/snapshots/*.ppm`
  (convert with Pillow to look at them), and prints how long the software renderer takes for
  the whole window at four screen sizes (`--release` for real numbers). Extend it when adding
  windows or dialogs.
- Visual checks of the real app (Wayland has no desktop screenshots): `FILEEM_SNAPSHOT=out.ppm cargo run -p fileem
  FOLDER` renders the window after the folder loaded, writes it as PPM and quits. Don't type while
  it runs: the window takes keyboard focus as it opens and your keys reach it.

## rtk

Where [rtk](https://github.com/rtk-ai/rtk) is installed (`command -v rtk`), agents run cargo
through it: `rtk cargo build|test|clippy ...` keeps failures, warnings and the summary and drops
the compile noise (the exit code is kept). Read what a filter left out with `rtk recall <id>` (the
id is in the footer) or rerun with `rtk bypass <cmd>`. Where rtk is missing, run the plain commands
above. Never make the build, packaging scripts or CI depend on rtk. All rtk rules:
`AGENTS.md` → "Shell commands: use rtk wherever possible".

## Packages

All from the release build (`cargo build --release -p fileem`), written to `target/dist/`;
CI (`.github/workflows/rust.yml`) builds them on every push.

- Linux, per user: `crates/fileem/packaging/linux/install.sh` (`--uninstall`): the executable in
  `~/.local/share/fileem-rust`, icons and the launcher entry `com.fileem.FileEm.desktop`. Next to
  the Java app's install, not over it.
- Linux, system wide: `crates/fileem/packaging/linux/make-deb.sh` → `fileem_<version>_<arch>.deb`.
- macOS: `crates/fileem/packaging/macos/make-app.sh` → `fileEm.app` (unsigned); with `--dmg`
  (on macOS: needs `hdiutil`) also `fileEm-<version>.dmg`, the app next to a link to
  /Applications: one file to copy to a Mac.
- Windows: `target/release/fileem.exe` is the app (icon and version info built in, no console).
- The app id `com.fileem.FileEm` (`about::APP_ID`) names the launcher entry, the icons and the
  macOS bundle id; the windows carry it (Wayland app id, X11 class), so docks show the icon.
  Icons are `crates/fileem/icons/` (from `tools/make-icon.py`).

The test rules of `AGENTS.md` apply here too: every feature gets tests, every bug fix a
regression test, file operations need integrity tests, and nothing touches real user folders,
the real Trash or launches programs (`FILEEM_NO_LAUNCH` records opens in `shell::launched()`).

## Layout

```
Cargo.toml                 workspace (release: LTO, stripped, panics unwind: a decoder
                           that panics on a damaged file costs one thumbnail)
crates/fileem-core/        no UI: everything that touches the file system
  src/util/                natural_order, formats, fs_util, os, eta       (Java util)
  src/fs/                  entry (FileEntry), file_types, listing, places,
                           trash, watcher, measure (folder sizes),
                           preview (kinds, text reading), search (name patterns, the walk),
                           volumes (drives, free space, eject)
                                                                          (Java fs)
  src/ops/                 file_operation (+ tests.rs: port of FileOperationTest), names
                           (rename / create, never replacing)
  src/session.rs           session.properties shared with the Java app (Java Session)
  src/search_history.rs    the last 15 search patterns (Java SearchHistory)
  src/bookmarks.rs         ordered, named folder bookmarks, saved on every change (Java Bookmarks)
  src/images/              image decoding for thumbnails/preview: mod (formats, decode, shrink,
                           EXIF orientation), psd, raw, jpeg2000 (hayro-jpeg2000), netpbm;
                           fixtures (test files; also for the UI tests via feature `fixtures`)
                           (Java PsdReader, RawReader, ImageIoReader, NetpbmReader, RawImages)
  testdata/jpeg2000/       JPEG 2000 test files (made with OpenJPEG; same as the Java tests')
crates/fileem/             the app
  ui/app.slint             main window: toolbar, one or two sides, menu, dialogs (layout only)
  ui/side.slint            one side: tree, tab bar, address + view/sort buttons + filter,
                           columns, list or grid, status with item size
  ui/grid.slint            one item of the grid views (draws only)
  ui/preview.slint         the preview pane (docked) and its own window (draws, pans)
  ui/search.slint          a search window: pattern, history list, results, status
  ui/bookmarks.slint       the Manage bookmarks window
  ui/dialog.slint          the question drawn over a window (main, search and bookmarks windows)
  ui/icons.slint           shared icons, the tool button and the F-key bar's buttons
  ui/theme.slint           the Theme global every window draws with (colors, radii, font)
  src/app.rs               controller: state, session, wiring, models (Java MainWindow)
  src/app/nav.rs           listings per tab, watching, trees, tabs, sides (Java ExplorerSide/FileTab)
  src/app/commands.rs      operations, clipboard, dialogs, menus, properties
  src/app/keys.rs          the keyboard handler (Java MainWindow.onKey)
  src/app/dnd.rs           selection box, drag & drop inside the window, Move/Copy question
                           (Java Marquee, Dnd, MainWindow.drop)
  src/app/views.rs         view modes, item sizes, grid geometry, keys, thumbnails (Java FileTab views)
  src/app/preview.rs       the preview: loading, settle delay, docking, session (Java PreviewWindow)
  src/preview.rs           the preview's zoom and fit, toolkit-free (Java PreviewWindow zoom)
  src/app/search.rs        search windows: the search thread, batches, result commands (Java SearchWindow)
  src/search.rs            a search's results: order, selection, follow renames, status texts
  src/app/volumes.rs       drive polling, the trees' drives, eject (Java Volumes polling,
                           FolderTree.syncVolumes, MainWindow.eject)
  src/app/bookmarks.rs     bookmarks: toggling, menus, the trees' section, the Manage window
                           (Java MainWindow bookmarks, FolderTree.syncBookmarks, BookmarksDialog)
  src/app/theme.rs         puts the theme on every window, theme menu, light/dark, About box
  src/theme.rs             the five theme families in light and dark (toolkit-free; Java Theme
                           and its stylesheets)
  icons/                   the app icon: PNGs 16–512 px, ico, icns (tools/make-icon.py)
  packaging/linux/         launcher entry, install.sh (per user), make-deb.sh
  packaging/macos/         make-app.sh (fileEm.app, --dmg)
  src/about.rs             the About text: version, build date, Rust/Slint, system (Java AppInfo);
                           build.rs fills in the date and versions
  src/view_mode.rs         the eight views, sizes and steps, session format (Java ViewMode)
  src/grid.rs              grid layout: slots, lanes, hit tests, box hits, key moves, the names
                           List measures for its column width (Java FileGrid)
  src/thumbs.rs            thumbnail threads and LRU cache over fileem_core::images, stopping
                           decodes no longer wanted (Java Thumbnails)
  src/tab.rs, tree.rs      tab (rows, filter, selection) and tree state, toolkit-free, unit-tested
  src/columns.rs           details columns: visible, widths, session (Java FileTable)
  src/address.rs           breadcrumbs and typed paths (Java AddressBar)
  src/bg.rs                background jobs with results on the UI thread (Java Bg)
  src/progress.rs          progress rows: detail line, estimate, conflict question (toolkit-free)
  src/ops_ui.rs            runs operations with a progress window row (Java OperationUi)
  ui/progress.slint        the progress window
  src/menu.rs              right-click menus per request (toolkit-free; Java fileMenuItems/treeMenuItems)
  src/properties.rs        what the Properties window shows (toolkit-free) + ui/properties.slint
  src/clipboard.rs         files and text on the OS clipboard (Java FileClipboard)
  src/shell.rs             open, terminal, show in file manager (Java Shell)
  src/signals.rs           SIGTERM/SIGHUP/SIGINT: save and stop operations first (Java shutdown hook)
  tests/ui.rs              end-to-end UI test on Slint's headless testing backend (software
                           renderer, so snapshots work)
  tests/signals.rs         signal delivery, in a process of its own (no test harness)
  tests/packaging.rs       app id, icons and the packaging scripts (run into temp folders)
```

Notes for the UI test: Slint's testing backend can be initialized once per process, so
`tests/ui.rs` has one `#[test]` that runs each scenario with its own window and folder. Elements
are found by accessible label (debug builds compile the UI with element info for that, see
`build.rs`). The window needs a size, or the list views create no rows. Wait with
`wait_until(..)`, which pumps the event loop; never sleep. The window's state is read through
`Fixture::view()` (the active side's `SideView`) and `app::tabs`, `app::active_side`,
`app::is_dual`; items inside an open menu are clicked with `Fixture::pick` (it adds the popup's
offset). Mouse drags: `Fixture::drag_to(from, to, modifiers)` (waits 120 ms after the press, as
a list holds presses back 100 ms) + `release`, or `drag_drop`; `on_name` / `on_size` give a
row's name (drags files) or Size cell (starts a box). The tree scrolls to the current folder:
`scroll_tree_to_top` before clicking rows above it, after waiting for the reveal. Grid items
are list items too: `list_row(name)` finds them; `set_view`, `view`, `icon_px`, `grid_names`
and `open_folder` help the view scenarios (`app::view_of`, `app::grid`, `app::tab_views`).
`menu_item` takes the last match (the popup comes after a column header of the same name).

## Differences from the Java version (on purpose)

- Linux batch flushes call `syncfs(2)` directly instead of starting `sync -f`.
- Renames that must not replace use `renameat2(RENAME_NOREPLACE)` (macOS: `renamex_np`), so
  "check, then rename" has no race.
- A failed same-drive rename onto a displaced folder restores the folder (Java left it under its
  temp name).
- Zip names: the `zip` crate decodes CP437 / UTF-8 itself.
- Folder-into-itself checks resolve links in both paths (Java resolved only the target's).
- The tree shows a hidden folder while you are in it.
- A session without `<side>.tabs` reads the consecutive `<side>.tab.N` keys.
- Thumbnails of JPEGs (and the other common formats) are turned upright per EXIF, like raws.
- JPEG 2000 is decoded with the pure-Rust `hayro-jpeg2000` (Java: jai-imageio); it wants the
  codestream as one slice, so files over 256 MB are memory-mapped instead of read.

## Port status

Done, next stages, decisions and lessons learned: see `MIGRATION.md`.
