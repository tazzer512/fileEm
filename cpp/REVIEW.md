# C++ app review (2026-11-30): bugs, security, memory, performance

Six reviewers each read one area of `cpp/src` (28k lines) against the Java app and the rules in `AGENTS.md`;
the most serious findings were checked again against the code before this plan. 36 findings; IDs name the area
(CORE, IMG, OPS, PLAT, UIA = main window / tabs / tree, UIB = views / preview / search / other windows).
Status per finding is at the end: each fix lands with a regression test that fails without it, where a test on
Linux can reach it (Windows-only fixes are covered by Windows CI or, where no test can reach the OS behaviour,
say so).

Since 2026-12-04 the C++ app has no Windows build: the Windows-only findings below (and their fixes and tests) refer
to code that was removed then. They are kept as the record of the review.

## Critical and high

| ID | Class | Where | Problem | Fix |
|---|---|---|---|---|
| OPS-1 | data loss | `ops/trash.cpp` (Windows) | Trash on a drive without a Recycle Bin (USB stick, network share, item too big for the bin) deletes permanently: `FOF_NOCONFIRMATION` answers the shell's "delete permanently?" with yes, and the app reports success. | Progress sink: `PreDeleteItem` cancels when the item would not be recycled; report "Trash is not available on this drive"; check the drive type first too. |
| IMG-1 | crash | `img/jpeg2000.cpp` | A one-component JPEG 2000 whose component is marked alpha (`cdef`) leaves no colour component: `colors[0]` on an empty vector kills the app on the thumbnail thread. | Alpha only when there is more than one component (Java); refuse an image without colour components. |
| IMG-2 | memory / DoS | `img/jpeg2000.cpp` | The pixel cap ignores the components and OpenJPEG's palette expansion: a few-KB `.jp2` with a 255-column palette allocates ~16 GB. | Read the palette's column count from the `pclr` box first; budget pixels × channels × 4 bytes against `MAX_DECODE_BYTES`. |
| UIA-1 | bug | `ui/folder_tree.cpp`, `ui/tree_model.cpp` | When a reload removes the selected tree row (the tab's folder was trashed), Qt moves the selection to a sibling and the tab navigates there; Java goes to the parent. | Treat selection changes during row removal as programmatic. |
| CORE-1 | hang | `core/jobs.cpp` | `~Jobs` joins every I/O job: one stuck on a dead mount keeps the process alive forever after the window closed. | Bounded wait for I/O jobs at exit, then detach them (they hold only shared state). |
| PLAT-2 | use after free | `ui/file_tab.cpp`, `ui/tree_model.cpp`, `platform/dir_watcher` | Jobs call the watcher through a raw pointer; at exit the watcher is destroyed before `~Jobs` waits for a job still in a slow stat, which then calls into it. | A weak registrar (like `releaser()`): jobs get an inactive handle once the watcher is gone. |

## Medium

| ID | Class | Where | Problem | Fix |
|---|---|---|---|---|
| OPS-2 / PLAT-4 | data loss | `ops/durable.cpp`, `ops/fs_ops.cpp` (Windows) | A read-only file moved across drives: the `.part` copy is already read-only, `flush_file` can't open it for writing and silently skips the flush, then the source is deleted. | Flush on the copy's own write handle before setting attributes; a failed flush is an error. |
| OPS-3 | security (TOCTOU) | `ops/file_operation.cpp`, `ops/fs_ops.cpp` | Delete walks by path: a folder swapped for a symlink between the check and the listing makes it delete the link target's contents (CVE-2022-21658 pattern); a file swapped for a FIFO blocks the copy. | POSIX: walk on descriptors (`openat(O_NOFOLLOW|O_DIRECTORY)`, `fstatat`, `unlinkat`); open copy sources `O_NONBLOCK` and check `fstat`. |
| OPS-4 | security | `ops/archives.cpp`, `ops/file_operation.cpp` | zip64 sizes summed without overflow check: entries adding up to 2^64 wrap to 0, skipping the free-space check and the size bound. | Saturating sums; refuse a declared total above the free space. |
| UIA-2 | UI freeze | `ui/main_window.cpp` | New folder / file and Rename stat, create, rename and (Windows) retry up to 1 s on the UI thread. | Name lookup, checks and the change run in I/O jobs; dialogs and errors from the callbacks. |
| UIA-3 | UI freeze | `ui/tree_model.cpp` | `~TreeNode` waits up to 2 s per job on the UI thread when a branch is removed. | Cancel without waiting. |
| UIA-4 | performance | `ui/tree_model.cpp` | `sync_children` is O(N·M) with a row insert per child: seconds for a folder with 20k subfolders. | Set lookup, contiguous inserts in one range. |
| UIB-1 | bug | `ui/search_window.cpp` | Search results show `Tom && Jerry.txt` (mnemonic escaping in a view). | Plain text in the model and the root label. |
| UIB-3 | UI freeze | `ui/properties_window.cpp` | Properties stats every path, reads link targets and owners on the UI thread. | Use the listed entries; the rest in the existing I/O job. |
| UIB-4 | bug | `ui/file_grid.cpp`, `ui/file_table.cpp` | A refresh during a press or box selection keeps row indexes from before it: the release selects another file. | Drop pressed/deferred/band state on a model reset; rebase the band by path. |
| PLAT-3 | UI freeze | `platform/dir_watcher.cpp` | The registration lock is held across stat / `inotify_add_watch` / `CreateFileW`; closing a watch on the UI thread waits for it. | File-system calls outside the lock; `unregister` never blocks on a registration. |
| CORE-3 | performance | `core/search_results.cpp` | Sorting 50k results by Folder recomputes the folder (`fs::absolute`, allocations) twice per comparison on the UI thread. | Compute the folder once per result. |
| PLAT-8 | bug | `platform/dir_watcher_win.cpp` | An overflowed change buffer (`ERROR_NOTIFY_ENUM_DIR`) is taken as "folder gone": the watch ends. | Report it as dropped events and read again. |

## Low

| ID | Class | Where | Problem / fix |
|---|---|---|---|
| UIB-2, UIA-5 | security | tooltips, status line, search root label, bookmarks | File names reach rich-text-capable text (`<img src=…>` renders, loads local images). Escape tooltips, `Qt::PlainText` on labels. Open errors go to the tab they came from. |
| UIA-6 | bug | `ui/dnd.cpp` | `file://otherhost/path` accepted as the local `/path`. Accept only an empty host or `localhost`. |
| CORE-2 | UB | `core/file_entry.cpp` | Times outside 1677–2262 overflow (a zero FILETIME shows year ~2192). Clamp; zero FILETIME = no time. |
| CORE-4 | UI thread | `core/bookmarks.cpp` | Each bookmark change saves synchronously on the UI thread. Save in the background. |
| OPS-5 | bug | `ops/file_operation.cpp` | `\\server\share` is not refused as a root. Recognise UNC and volume roots. |
| OPS-6 | bug | `core/fs_util.cpp`, `ops/file_operation.cpp` | Every reparse point counts as a junction (OneDrive folders refused); a junction delete swallows errors. Check the tag; report errors. |
| OPS-7 | performance | `ops/fs_ops.cpp` (Windows) | Copies go through a 1 MB read/write loop; `CopyFile2` gets server-side copies on SMB. |
| PLAT-5 | bug | `platform/shell.cpp` (Windows) | Reveal's `explorer /select,` breaks on spaces and commas. Build Explorer's own line: `/select,"<path>"`. |
| PLAT-6 | leak | `platform/dir_watcher_win.cpp` | Watches that ended (folder deleted) keep their thread and handles until the same path is watched again. Reap them. |
| PLAT-7 | bug | `platform/dir_watcher_win.cpp` | No identity on Windows: a watch follows its renamed folder and is handed out for the new one at the old name. Volume serial + file index. |
| IMG-3 | memory | `img/psd.cpp` | A PSB RLE row length up to 2 GB is allocated. Clamp to the PackBits maximum. |
| IMG-4 | memory | `img/psd.cpp` | The whole RLE table is kept; only sampled rows are needed. |
| IMG-5 | performance | `img/netpbm.cpp` | Skipped binary rows are read; seek past them. |
| UIB-5 | performance | `ui/thumbnails.cpp` | Thumbnails cached non-premultiplied (slow path on every paint). Premultiply once. |
| UIB-6 | UI / threads | `ui/bookmarks_window.cpp` | Each reload starts another stat job; a dead mount piles them up. One check at a time. |
| UIB-7 | memory | `ui/preview_window.cpp`, `ui/thumbnails.h` | The test log of loads and the failed-decode set grow forever. Record loads only for tests; bound the set. |

## Fix plan

Five batches by area, so the work doesn't collide. Each lands as its own commits with regression tests, then the
whole suite (GCC debug, Clang, ASan for the memory fixes) and Windows CI:

1. **ops** (OPS-1…7): Recycle Bin refusal, durable flush, descriptor walk, saturating sizes, roots, reparse tags,
   CopyFile2.
2. **img** (IMG-1…5): JPEG 2000 alpha and budget, PSD row clamp and table, Netpbm seek, crafted-file tests.
3. **platform** (PLAT-2, 3, 5–8): weak registrar, lock-free file-system calls, Windows watch identity / reaping /
   overflow, reveal command line.
4. **core + views** (CORE-1…4, UIB-1…7): bounded exit, time clamps, folder cache, background bookmark save, plain
   text, Properties off the UI thread, press/band state, thumbnails, bookmark checks, bounded logs.
5. **main window, tabs, tree** (UIA-1…6): tree removal, create/rename in jobs, tree node destruction and sync,
   rich text, drop hosts.

## Status

Filled in as the batches land.

- OPS-1: fixed (C++ trash: refuse instead of deleting what the Recycle Bin can't take), no test: Windows-only COM code
- OPS-2 / PLAT-4: fixed (C++ ops: flush on the copy's handle, descriptor delete walk, saturating sizes), no test: the read-only reopen failure only exists on Windows; covered by the existing move tests on Linux
- OPS-3: fixed (same commit), tests deleteNeverFollowsAFolderSwappedForALinkDuringTheWalk, aCopySourceSwappedForAFifoFailsInsteadOfBlocking
- OPS-4: fixed (same commit), tests declaredSizesThatAddUpPastTwoToThe64DoNotSlipPastTheFreeSpaceCheck, saturatingAddStopsAtTheLargestValue
- OPS-5: fixed (C++ ops on Windows: share and volume roots, junctions by reparse tag), test windowsShareAndVolumeRootsAreRoots
- OPS-6: fixed (same commit), no test: Windows-only reparse tags
- OPS-7: not fixed: CopyFile2 opens and closes the destination itself, so the durable flush on the copy's own write handle (OPS-2) would need a reopen, which fails for read-only copies; with no Windows build here, a rewrite of the copy path can't be tested and the 1 MB loop keeps every guarantee
- IMG-1: fixed (C++ img: JPEG 2000 alpha-only images and palette budget), test "a JPEG 2000 whose only component is marked alpha decodes as grey instead of crashing"
- IMG-2: fixed (same commit; budget is pixels x (components + palette columns) x 4, both are held during OpenJPEG's expansion), test "a JPEG 2000 palette is budgeted before decoding: a tiny file can't make it allocate gigabytes"
- IMG-3: fixed (C++ img: PSD RLE row lengths clamped and table streamed, Netpbm seeks), test "a PSB RLE row longer than PackBits can make is damage, not a buffer to allocate"
- IMG-4: fixed (same commit), test "a tall RLE document keeps only its sampled rows of the length table" (largest single read)
- IMG-5: fixed (same commit), test "Netpbm rows a reduced decode skips are seeked past, not read" (bytes read)
- PLAT-2: fixed (C++ watcher: weak registrar for jobs, file-system calls outside the lock), tests "a navigation job that reaches its watch after the watcher is gone registers nothing" (segfaults without the fix), aRegistrarOutlivesItsWatcher, aRegistrationUnderWayWhenTheWatcherIsDestroyedEndsSafely (ASan)
- PLAT-3: fixed (same commit; the Windows backend's own lock in C++ watcher on Windows: identity, reaping, overflow), tests closingAWatchNeverWaitsForARegistrationStuckInTheFileSystem, aRegistrationWhoseOsWatchWasClosedMeanwhileWatchesAgain; release() (Windows) still waits for registrations below the released folder, by design
- PLAT-5: fixed (C++ shell on Windows: Explorer's own command line for reveal), test explorerGetsTheRevealedPathQuotedAfterSelect; the CreateProcessW launch is Windows-only (Windows CI)
- PLAT-6: fixed (C++ watcher on Windows: identity, reaping, overflow, no lock across CreateFileW), no test: Windows-only, checked by Windows CI building it and running the watcher tests
- PLAT-7: fixed (same commit: volume serial + file index), no new test: Windows-only; aFolderDeletedAndCreatedAgainIsWatchedAgain now goes through it on Windows CI
- PLAT-8: fixed (same commit: ERROR_NOTIFY_ENUM_DIR reported as dropped events), no test: Windows-only, overflow can't be forced reliably
- CORE-1: fixed (C++ core: bounded wait for I/O jobs at exit; operations still joined, job-side posts through the jobs' guarded dispatcher), test "destroying Jobs leaves an I/O job stuck in the kernel behind after a bounded wait" (ASan)
- CORE-2: fixed (C++ core: file times clamped, a zero FILETIME is no time), test "file times outside what nanoseconds hold are clamped, a zero FILETIME is no time"
- CORE-3: fixed (C++ search: Folder text computed once per result), test "sorting results by Folder computes each folder once, not per comparison"
- CORE-4: fixed (C++ core: bookmark changes saved in the background), test "a bookmark change is saved in the background, the newest list last"
- UIB-1: fixed (C++ views: names shown as plain text in search, bookmarks and preview; also the pattern history list), test "search results, tooltips, the root label and the history show names as they are"
- UIB-2: fixed (same commit; plain_tooltip() for the search results, Manage bookmarks and preview title, PlainText root label; the tree, tab and status line parts are UIA-5), tests "the Manage window's tooltips show a bookmarked path as it is", "the preview title's tooltip shows the file name as it is"
- UIB-3: fixed (C++ Properties: nothing read on the UI thread; listed entries from the tab and search, the rest in the window's job), test "the Properties window reads entries, link targets and owners off the UI thread"
- UIB-4: fixed (C++ views: a refresh during a press or box keeps no stale rows; box base kept by path), tests "a refresh during a press in the grid: the release selects no other file", "a refresh during a box selection keeps the files it started from, not their row numbers"
- UIB-5: fixed (C++ views: premultiplied thumbnails, bounded failure list, preview log for tests only), test "thumbnails are kept premultiplied, and the files without a picture are a bounded list"
- UIB-6: fixed (C++ bookmarks window: one check for missing folders at a time), test "the Manage window runs one check for missing folders at a time"
- UIB-7: fixed (same commit as UIB-5; failed-decode set capped at 20000, preview load log only while tests turn it on), tests "thumbnails are kept premultiplied, and the files without a picture are a bounded list", "the preview keeps no log of its loads unless a test asks for one"
- UIA-1: fixed (C++ tree: a removed selected row moves no tab to its neighbour), test "when the tab's folder is removed, the tree's reload leaves the tab at the parent, not a sibling"; also C++ tree: revealing the selected folder stops an earlier reveal (a stale first reveal selected home over a clicked bookmark under load; "removing the selected bookmark doesn't navigate the tab" failed 11/12 when run 12 at once)
- UIA-2: fixed (C++ main window: New folder, New file and Rename work in jobs), test "New folder and Rename look up, check and change names in jobs, not on the UI thread"; the Windows release_under now runs in the job through the watcher's releaser() (Windows CI)
- UIA-3: fixed (C++ tree: branches leave without waiting, children sync in linear time), test "removing a branch whose folder is still loading does not wait for the job" (ASan)
- UIA-4: fixed (same commit), tests "the tree syncs children in order, in runs of rows, keeping the nodes that stay", "a folder with 20000 subfolders syncs in one insert and a reload stays fast"
- UIA-5: fixed (C++ tabs and tree: names shown as plain text, open errors in their own tab), tests "a name that looks like markup shows as it is in the tab's tooltip and the status line", "the tree's tooltip shows a folder name that looks like markup as it is", "an error opening a file shows in the tab it was opened from, not the one active by then"
- UIA-6: fixed (C++ drag and drop: a file URL on another host is not a local path), test "a file URL on another host is not taken for the local path"
