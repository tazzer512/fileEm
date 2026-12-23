# fileEm

A file explorer for Linux and macOS (Apple Silicon) in C++20 and Qt 6: an Explorer-style folder tree and detail view,
with an optional second side for Norton Commander / Directory Opus style copy and move.

## Install

GitHub has macOS packages only: a [release](../../releases), or the `fileem-qt-macOS` artifact of a *C++* workflow run
(`gh run download <run id> -R tazzer512/fileEm`). On Linux, build it from a checkout (CI builds and tests Linux but
doesn't package it).

- **macOS**: open the dmg and drag fileEm to Applications. The app is signed ad hoc, not notarized: the first time,
  right-click it and choose *Open* (or run `xattr -dr com.apple.quarantine /Applications/fileEm.app`).
- **Linux**: from a checkout, with Qt 6.8 (with Qt Multimedia and Qt Pdf), CMake and Ninja: per user (no root), or a
  .deb to install with `sudo apt install ./cpp/build/fileem-qt_<version>_<arch>.deb`:

```sh
cpp/packaging/linux/make-dist.sh && cpp/packaging/linux/install.sh   # again to update
cpp/packaging/linux/install.sh --uninstall                          # settings are kept
cpp/packaging/linux/make-deb.sh                                     # a .deb, after make-dist.sh
```

## Build, run, test

From `cpp/` (details, presets and the layout are in [CPP.md](CPP.md)):

```sh
cmake --preset linux-gcc-debug                 # macOS: macos-clang-debug
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug                 # unit tests + the Gherkin scenarios in spec/features, headless
build/linux-gcc-debug/src/app/fileem [FOLDER]
```

## Features

- **Folder tree**: Quick access (Home, Desktop, Documents, … including localized XDG folders on Linux)
  and all volumes/mounts with free space. Removable drives show up automatically (polled every 5 s).
  The tree follows the folder you're in: that folder is boxed and its path is bold, and branches
  the tree opened for earlier folders fold up again (ones you opened yourself stay open). Opening a
  folder in the file list (also the same one again) scrolls the tree to it, sideways too for deep folders.
- **Safely remove drives**: USB sticks, SD cards and external disks get an eject button next to
  their name in the tree (also *Eject* in their right-click menu). The whole drive is ejected, with
  all its partitions. fileEm first moves tabs off it, refuses while a copy or move still uses it,
  then unmounts it (writing out everything cached) and powers it off, and tells you when it can be
  unplugged. Linux uses `udisksctl` (or
  `gio`, else `umount`), macOS `diskutil eject`.
- **Bookmarks**: Ctrl+D (or the bookmark button) bookmarks the current folder; bookmarks appear
  in their own tree section on both sides. Right-click a bookmark to rename, reorder or remove it,
  or use *Manage bookmarks* (Ctrl+Shift+B). Bookmarks are saved immediately.
- **Recent files**: the tree's first section lists the files you opened, from fileEm and (on Linux) from the desktop's
  own list. Picking one previews it; Enter or a double-click opens it.
- **File list**: Name, Size, Type, Date modified by default; Date created, Date accessed, Extension and
  Attributes/permissions can be turned on from the `⋮` header menu. Click headers to sort (folders stay
  on top, natural "file2 < file10" order). Column widths, order, visibility and sort are remembered. In a narrower
  window the columns shrink to fit, the Name column first, and grow back to their widths when there is room again.
- **Search** (*Search in folder…* in the right-click menu of a folder, the tree or empty space in
  the list, or Ctrl+Shift+F): finds files and folders by name in that folder and every folder below
  it. Wildcards: `*` (any text) and `?` (one character), e.g. `*.jpg`, `IMG_????.*`. Separate several
  with spaces (or `;`): `*.jpg *.png` finds either; `!` in front excludes, so `a*.* !*.mp3` finds
  names starting with "a" except mp3s (only `!` terms: everything else). Quotes keep spaces in a
  term (`"my file*"`). Text without wildcards matches anywhere in the name; case is ignored.
  The field's list (the arrow, or Alt+Down) offers your last 15 search patterns, newest first;
  click one to search it again. They're remembered across restarts.
  Results stream in while it searches (Stop or Escape halts it), with Name, Folder, Size, Type and
  Date modified columns (click a header to sort). Double-click or Enter opens a
  result (folders open in the active tab), and *Open containing folder* shows it selected in its
  folder. Results can be handled right there, with the right-click menu or the usual keys: Rename
  (F2), Move to Trash (Del), Delete permanently (Shift+Del), Cut / Copy (Ctrl+X / Ctrl+C, then paste
  in any folder), Copy path, Properties (Alt+Enter). The list keeps up: renamed results show their
  new name (also what was found inside a renamed folder), deleted ones disappear. Hidden files are included when the box is ticked (it starts as the list's setting);
  links are listed but not followed, and unreadable folders are skipped and counted.
- **Preview** (F3 or the eye button in the toolbar): shows the selected file in a separate,
  resizable window, or **docked** as a pane on the right of the main window (the dock button in its
  header switches; drag the divider to size it). Images (also Photoshop files and camera raw photos)
  with zoom in / out, fit, 100% and pan buttons (or drag, Ctrl+wheel to zoom), text documents (the
  whole file up to 64 MB, its start first and the rest read after it; zoom changes the font), and details for folders and other files. It loads in the
  background, so browsing stays instant; quick selection changes only load the last one. Closing it
  (or F3 / Escape) switches it off; whether it's on, docked, its size and position are remembered.
  It also plays videos (a paused frame saves as a picture) and music (MP3, FLAC, Ogg, WAV and more, Amiga and PC tracker modules: ProTracker MOD, OctaMED, XM, S3M, IT and more, and Commodore 64 SID tunes with their songs; with its tags and a visualiser: its button goes through bars, a wave for every channel, coloured levels, an Amiga-style demo scene and off, and a click in it changes the colours. A SID tune goes on to its next song and then to the next tune in the folder, unless its repeat button is on), shows PDFs, Word, PowerPoint, Excel, Pages and Numbers files, compiled Java classes as Java source, the folders and files in archives (ZIP, 7z, RAR, tar) as a tree to browse, with the selected file inside previewed below it (text or a picture), boxes to tick, and buttons and a right-click menu that extract the ticked or selected files and folders here or to a folder you name (ZIP, 7z, RAR), certificates decoded (common name, expiry, serial, fingerprints), Outlook messages and 3MF, STL and OBJ models (a 3D view
  you can turn). A button at the bottom shows a text file as something else (plain text, raw bytes, Markdown, a log,
  JSON …), ASP.NET pages and UTF-16 text included, and a file without a preview offers to show it as text or raw. Moving GIF and WebP pictures play, and a folder shows how much is in it and its largest files. It turns pictures and saves them turned (JPEGs without re-encoding), and has word wrap and a find bar
  for text and an information popup with a picture's or video's details. Log files are coloured by level, and a
  level box (All, Fatal, Error, Warning, Info, Debug, Trace) shows only the lines at that level.
  JSON, XML, YAML and .properties files are checked as you look and while you edit (the first problem, with its line
  and column), and the format button shows them formatted, formats and saves them, or formats the text being edited,
  in the file's own indentation and without changing what the file means. While a file is edited, its text has a red
  border, and Tab and Shift+Tab indent and unindent the line or the selected lines in the file's own indentation.
- **Camera raw photos** (Canon CR2/CR3, Nikon NEF, Sony ARW, DNG, Fujifilm RAF, Olympus ORF,
  Panasonic RW2, Pentax PEF and more) show the JPEG the camera embedded in the file, turned upright,
  in the preview and as thumbnails. Raws without an embedded preview (e.g. merged HDR DNGs) show their
  details only.
- **JPEG 2000** (`.jp2`, `.j2k`, `.j2c`, `.jpc`, `.jpf`, `.jpx`; also 16-bit grey scans) in the
  preview and as thumbnails. Big images decode one of the smaller resolutions the format stores, so
  a thumbnail of a 24-megapixel file takes a fraction of a second.
- **PPM / PGM / PBM / PNM** (Netpbm: colour, grey and black-and-white, text or binary, 8 or 16 bits)
  in the preview and as thumbnails.
- **View and Sort by buttons** in every tab, between the address bar and the filter box: the view
  button shows the tab's current view and switches it; the sort button shows the direction and
  picks the column (Name, Size, Type, Date modified, Date created, Extension) and the order.
- **View modes** like Windows Explorer, per tab, from the View button in the toolbar or the tab, the
  right-click menu on empty space, Ctrl+Shift+1…8 or Ctrl+mouse wheel: Extra large / Large / Medium /
  Small icons, List, Details, Tiles and Content. The big icon views show thumbnails of images (PNG,
  JPEG, GIF, BMP, WebP, TIFF, ICO, TGA, SVG), Photoshop files (PSD/PSB, read without loading the whole document), camera raws, JPEG 2000 and PPM/PGM/PBM. Selection, sorting, keyboard navigation, the selection box and drag & drop work in
  every view. New tabs open in the view you're using; each tab's view is remembered.
  In the icon views and Tiles, the **size slider** at the bottom right sizes the items freely (the
  middle is the view's default size, double-click it to go back); the **− / +** buttons beside it
  (or Ctrl+− / Ctrl++) step 25% at a time. Each view keeps its own size per tab.
- **Tabs** on each side, **dual pane** (F9), breadcrumb address bar (click or Ctrl+L to type a path),
  live filter box with `*` / `?` wildcards, type-ahead find, auto-refresh when folder contents change.
- **Operations** (copy, move, delete to Trash, permanent delete, compress to ZIP, extract ZIP, 7z and RAR, also RAR
  sets split into parts) each run on their
  own thread, all at the same time: starting one never stops or slows down the others. They share
  one progress window, stacked, each with its own **Pause/Resume** and **Cancel**. Each row shows the
  percentage, amount done, speed and **time left** (measured over the last 10 seconds, so it follows
  changes in speed; no guess while paused or waiting for an answer). Pausing stops at
  the next file or 16 MB chunk. Name conflicts are asked right in the operation's progress row
  (Replace / Skip / Keep both, optionally for all), so the rest of the app and other operations keep
  working while a question waits. Quitting while operations run asks first, then stops them cleanly (no half-written files).
- **Responsive**: folders are listed in background jobs, so a slow or hanging network folder never
  blocks the window or other folders, and leaving a big folder before it finished loading stops
  reading it.
- **Safe file operations**: copies are written to a temp file, size-checked, then renamed into
  place, so a failed or cancelled copy never damages an existing file. Moves between drives write
  the copies to disk in batches before deleting the originals (fast even for thousands of small
  files on a USB stick). Links are never followed, special files are
  skipped, and free space is checked up front.
- **Right-click menus** on files, folders, empty space and the tree: open (in a tab, the other
  side, a terminal or the OS file manager), cut/copy/paste (into a folder), copy/move to the other
  side, duplicate, compress to ZIP / extract here / extract to folder, new folder / text file, rename, trash, delete,
  bookmark, sort by, show hidden files, copy path, properties, and *Run command…*: a command line (remembered) run
  in the folder with the selected files as its arguments, in the background or in a terminal. Quick access folders, bookmarks and
  drives in the tree can't be cut, renamed or deleted from there.
- **Drag & drop** between sides, tabs, the tree and other applications. A drop **moves** the files,
  after asking: *Move* (default), *Copy* to keep the originals, or *Cancel*. Moves only delete an
  original after its copy succeeded, also for files dropped from other applications. Files are
  dragged by their icon or name.
- **Selection box**: drag from empty space, or from a row outside its name, to draw a dotted box that
  selects every row it touches (Shift adds to the selection, Ctrl/Cmd toggles; the list scrolls when
  dragging past its edge).
- **Clipboard** uses the OS clipboard, so files can be copied/pasted to and from Finder, Nautilus or
  Dolphin.
- **Properties** dialog with background folder-size calculation.
- **Themes**, each with a light and a dark mode, picked from the palette button in the toolbar:
  **Classic**, **Windows 11** (Fluent: mica, rounded
  corners, accent underlines), **macOS** (Finder: striped rows, solid blue selection, segmented
  tabs; on Linux also the red/yellow/green title-bar buttons under Wayland, and the toolbar's icons from the
  WhiteSur icon theme when it is installed), **Adwaita** (GNOME Files) and **Aurora**, fileEm's own northern-lights theme with gradient
  edge lights, pill controls and keycap F-keys. Fonts fall back to the system font when the
  theme's font (Segoe UI Variable, SF Pro, Cantarell, Inter) isn't installed.
- **Tools** (the wrench-and-screwdriver button in the toolbar): **Base64 encode / decode** opens a small window to
  encode text to Base64 (standard or URL-safe) or decode Base64 back to text (or hex for binary data), with Copy.
- **About** (the *i* button at the right end of the toolbar): the version, build date, and the Qt and OS it runs on.
  The version is `cpp/VERSION` (also the packages').
- Session restore (window, tabs and their folders, dual mode, hidden files, columns, theme and
  light/dark mode, bookmarks). Saved automatically while the app runs, so it survives a crash or logout.

## Keyboard

| Key | Action |
| --- | --- |
| Enter / double-click | Open folder or file (default app) |
| Backspace, Alt+Up | Up one folder |
| Alt+Left / Alt+Right | Back / Forward |
| Tab / Shift+Tab | Move the focus round the folder tree, the files and the second side's files (not while typing in a field or editing in the preview) |
| F2 | Rename |
| F3 | Preview on / off (window or docked) |
| F5 / F6 | Copy / Move selection to the other side (target is editable; only with the dual pane on) |
| F7, Ctrl+Shift+N | New folder |
| Del, F8 | Move to Trash |
| Shift+Del | Delete permanently |
| Ctrl+C / Ctrl+X / Ctrl+V | Copy / Cut / Paste |
| Ctrl+A | Select all |
| Alt+Enter | Properties |
| Ctrl+T / Ctrl+W | New tab / Close tab |
| Ctrl+L | Edit address |
| Ctrl+F | Filter |
| Ctrl+Shift+F | Search this folder and all folders below it |
| Ctrl+H (Cmd+Shift+. on macOS) | Show hidden files |
| Ctrl+R | Refresh |
| Ctrl+D | Bookmark / un-bookmark the current folder |
| Ctrl+Shift+B | Manage bookmarks |
| F9 | Toggle dual pane |
| Ctrl+Shift+1…8, Ctrl+wheel | View: Extra large, Large, Medium, Small icons, List, Details, Tiles, Content |
| Ctrl++ / Ctrl+− | Bigger / smaller items (icon views and Tiles) |
| Arrows, Home/End, PgUp/PgDn | Move in the list or grid (Shift extends, Ctrl moves without selecting) |
| Space, Ctrl+Space | Mark or unmark the focused item, keeping the others. While items are marked, arrow keys and typed names only move the cursor, so Space adds the next one; a click, Shift+arrows, Ctrl+A or another folder end it. A space continues a typed name when a name goes on with one ("my f" → "my file.txt") |

On macOS, Ctrl is Cmd; Cmd+Backspace deletes and Cmd+Up/Down go up/open.

## Settings location

- Linux: `$XDG_CONFIG_HOME/fileem/session.properties` (default `~/.config/fileem`)
- macOS: `~/Library/Application Support/fileEm/session.properties`

If the window ever stops responding for more than 3 seconds, fileEm writes where it was stuck to `hangs.log` in that same
folder. The file stays on your computer; it helps when you report the problem.
